/*
 * Copyright (c) 2026 LG Electronics Inc.
 *
 * SPDX-License-Identifier: MIT
 */

using System;
using System.Buffers;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using UnityEngine;

namespace Lge.Vhacd
{
	/// <summary>
	/// Content-addressed on-disk cache of decomposition results.
	/// Thread-safe, and safe to share between processes: files are written to a temporary name and moved into place,
	/// corrupted files are deleted and treated as misses. All IO failures are swallowed (best effort).
	/// </summary>
	/// <remarks>
	/// Layout: &lt;directory&gt;/&lt;first 2 hex of key&gt;/&lt;key&gt;.bin
	/// File: "LVHC", uint32 formatVersion (1), uint32 hullCount, then per hull
	/// uint32 vertexCount, uint32 indexCount, double volume, float[vertexCount*3], int[indexCount] (little endian).
	/// </remarks>
	public sealed class VhacdCache
	{
		private const uint FormatVersion = 1;
		private const string KeyTag = "lge-vhacd";
		private const string Extension = ".bin";
		private const int HeaderSize = 12;
		private const int HullHeaderSize = 16;
		private static readonly byte[] Magic = { (byte)'L', (byte)'V', (byte)'H', (byte)'C' };
		private static readonly TimeSpan StaleTempAge = TimeSpan.FromHours(1);

		private static int _ioWarned;

		private readonly string _directory;
		private readonly long _maxBytes;
		private int _trimRunning;

		public string Directory => _directory;
		public long MaxBytes => _maxBytes;

		public VhacdCache(string directory, long maxBytes = 1L << 30)
		{
			if (string.IsNullOrEmpty(directory))
			{
				throw new ArgumentException("Cache directory must not be empty.", nameof(directory));
			}

			_directory = directory;
			_maxBytes = maxBytes;
		}

		/// <summary>SHA-256 (lowercase hex) over the cache tag, format/ABI/library versions, parameters and mesh data.</summary>
		public static string ComputeKey(Vector3[] vertices, int[] triangles, in VhacdParameters p)
		{
			if (vertices == null)
			{
				throw new ArgumentNullException(nameof(vertices));
			}

			if (triangles == null)
			{
				throw new ArgumentNullException(nameof(triangles));
			}

			using (var sha = SHA256.Create())
			{
				var tag = Encoding.UTF8.GetBytes(KeyTag);
				var library = Encoding.UTF8.GetBytes(Vhacd.LibraryVersionString);

				var header = new byte[tag.Length + 4 + 4 + library.Length + VhacdParameters.KeyByteCount + 8 + 8];
				var offset = 0;
				Buffer.BlockCopy(tag, 0, header, offset, tag.Length);
				offset += tag.Length;
				BitConverter.GetBytes(FormatVersion).CopyTo(header, offset);
				offset += 4;
				BitConverter.GetBytes(Vhacd.ExpectedAbiVersion).CopyTo(header, offset);
				offset += 4;
				Buffer.BlockCopy(library, 0, header, offset, library.Length);
				offset += library.Length;
				p.WriteKeyBytes(header, offset);
				offset += VhacdParameters.KeyByteCount;
				BitConverter.GetBytes((long)vertices.Length).CopyTo(header, offset);
				offset += 8;
				BitConverter.GetBytes((long)triangles.Length).CopyTo(header, offset);

				sha.TransformBlock(header, 0, header.Length, null, 0);
				HashSpan(sha, MemoryMarshal.AsBytes(vertices.AsSpan()));
				HashSpan(sha, MemoryMarshal.AsBytes(triangles.AsSpan()));
				sha.TransformFinalBlock(Array.Empty<byte>(), 0, 0);

				return ToHex(sha.Hash);
			}
		}

		private static void HashSpan(HashAlgorithm hash, ReadOnlySpan<byte> data)
		{
			const int ChunkSize = 64 * 1024;
			var buffer = ArrayPool<byte>.Shared.Rent(ChunkSize);
			try
			{
				while (!data.IsEmpty)
				{
					var n = Math.Min(ChunkSize, data.Length);
					data.Slice(0, n).CopyTo(buffer);
					hash.TransformBlock(buffer, 0, n, null, 0);
					data = data.Slice(n);
				}
			}
			finally
			{
				ArrayPool<byte>.Shared.Return(buffer);
			}
		}

		private static string ToHex(byte[] bytes)
		{
			const string Digits = "0123456789abcdef";
			var chars = new char[bytes.Length * 2];
			for (var i = 0; i < bytes.Length; i++)
			{
				chars[i * 2] = Digits[bytes[i] >> 4];
				chars[i * 2 + 1] = Digits[bytes[i] & 0xF];
			}
			return new string(chars);
		}

		private static bool IsValidKey(string key)
		{
			if (key == null || key.Length != 64)
			{
				return false;
			}

			foreach (var c in key)
			{
				if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
				{
					return false;
				}
			}
			return true;
		}

		private string GetPath(string key)
		{
			return Path.Combine(_directory, key.Substring(0, 2), key + Extension);
		}

		/// <summary>Looks up a result. A corrupted entry is deleted and reported as a miss. A hit refreshes the entry's LRU timestamp.</summary>
		public bool TryLoad(string key, out HullData[] hulls)
		{
			hulls = null;
			if (!IsValidKey(key))
			{
				return false;
			}

			var path = GetPath(key);
			byte[] data;
			try
			{
				if (!File.Exists(path))
				{
					return false;
				}

				data = File.ReadAllBytes(path);
			}
			catch (Exception e)
			{
				WarnIo("read", e);
				return false;
			}

			if (!TryParse(data, out hulls))
			{
				hulls = null;
				try
				{
					File.Delete(path);
				}
				catch (Exception e)
				{
					WarnIo("delete corrupted entry", e);
				}
				return false;
			}

			try
			{
				File.SetLastWriteTimeUtc(path, DateTime.UtcNow);
			}
			catch (Exception)
			{
				// LRU touch is best effort.
			}

			return true;
		}

		/// <summary>Stores a result (best effort). Null/empty results are not stored.</summary>
		public void Store(string key, HullData[] hulls)
		{
			if (!IsValidKey(key) || hulls == null || hulls.Length == 0)
			{
				return;
			}

			string tmp = null;
			try
			{
				var path = GetPath(key);
				if (File.Exists(path))
				{
					return;
				}

				System.IO.Directory.CreateDirectory(Path.GetDirectoryName(path));
				var payload = Serialize(hulls);
				if (payload == null)
				{
					return;
				}

				tmp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
				File.WriteAllBytes(tmp, payload);

				try
				{
					File.Move(tmp, path);
					tmp = null;
				}
				catch (IOException)
				{
					// Another task/process stored the same entry first; its content is identical.
					if (!File.Exists(path))
					{
						throw;
					}
				}
			}
			catch (Exception e)
			{
				WarnIo("write", e);
			}
			finally
			{
				if (tmp != null)
				{
					try
					{
						File.Delete(tmp);
					}
					catch (Exception)
					{
					}
				}
			}
		}

		/// <summary>Removes stale temp files and, if the cache exceeds its size limit, the least recently used entries down to 90% of the limit.</summary>
		public void TrimInBackground()
		{
			if (Interlocked.CompareExchange(ref _trimRunning, 1, 0) != 0)
			{
				return;
			}

			Task.Run(() =>
			{
				try
				{
					Trim();
				}
				catch (Exception e)
				{
					WarnIo("trim", e);
				}
				finally
				{
					Volatile.Write(ref _trimRunning, 0);
				}
			});
		}

		internal void Trim()
		{
			var root = new DirectoryInfo(_directory);
			if (!root.Exists)
			{
				return;
			}

			var staleBefore = DateTime.UtcNow - StaleTempAge;
			var entries = new List<FileInfo>();
			long total = 0;

			foreach (var file in root.EnumerateFiles("*", SearchOption.AllDirectories))
			{
				try
				{
					if (file.Name.EndsWith(".tmp", StringComparison.Ordinal))
					{
						if (file.LastWriteTimeUtc < staleBefore)
						{
							file.Delete();
						}
					}
					else if (file.Name.EndsWith(Extension, StringComparison.Ordinal))
					{
						entries.Add(file);
						total += file.Length;
					}
				}
				catch (Exception)
				{
					// Entry vanished or is in use by another process.
				}
			}

			if (_maxBytes <= 0 || total <= _maxBytes)
			{
				return;
			}

			var target = (long)(_maxBytes * 0.9);
			entries.Sort((a, b) => a.LastWriteTimeUtc.CompareTo(b.LastWriteTimeUtc));
			foreach (var file in entries)
			{
				if (total <= target)
				{
					break;
				}

				try
				{
					var length = file.Length;
					file.Delete();
					total -= length;
				}
				catch (Exception)
				{
				}
			}
		}

		private static byte[] Serialize(HullData[] hulls)
		{
			using (var stream = new MemoryStream())
			using (var writer = new BinaryWriter(stream))
			{
				writer.Write(Magic);
				writer.Write(FormatVersion);
				writer.Write((uint)hulls.Length);

				foreach (var hull in hulls)
				{
					if (hull == null || hull.Vertices == null || hull.Triangles == null)
					{
						return null;
					}

					writer.Write((uint)hull.Vertices.Length);
					writer.Write((uint)hull.Triangles.Length);
					writer.Write(hull.Volume);
					writer.Write(MemoryMarshal.AsBytes(hull.Vertices.AsSpan()).ToArray());
					writer.Write(MemoryMarshal.AsBytes(hull.Triangles.AsSpan()).ToArray());
				}

				writer.Flush();
				return stream.ToArray();
			}
		}

		private static bool TryParse(byte[] data, out HullData[] hulls)
		{
			hulls = null;
			if (data == null || data.Length < HeaderSize)
			{
				return false;
			}

			for (var i = 0; i < Magic.Length; i++)
			{
				if (data[i] != Magic[i])
				{
					return false;
				}
			}

			if (BitConverter.ToUInt32(data, 4) != FormatVersion)
			{
				return false;
			}

			var hullCount = BitConverter.ToUInt32(data, 8);
			var offset = (long)HeaderSize;
			var length = (long)data.Length;

			if (hullCount == 0 || hullCount > (length - offset) / HullHeaderSize)
			{
				return false;
			}

			var result = new HullData[hullCount];
			for (var h = 0; h < result.Length; h++)
			{
				if (length - offset < HullHeaderSize)
				{
					return false;
				}

				var vertexCount = BitConverter.ToUInt32(data, (int)offset);
				var indexCount = BitConverter.ToUInt32(data, (int)offset + 4);
				var volume = BitConverter.ToDouble(data, (int)offset + 8);
				offset += HullHeaderSize;

				var vertexBytes = (long)vertexCount * 12;
				var indexBytes = (long)indexCount * 4;
				if (vertexCount == 0 || indexCount == 0 || indexCount % 3 != 0 ||
					vertexBytes + indexBytes > length - offset)
				{
					return false;
				}

				var vertices = new Vector3[vertexCount];
				new ReadOnlySpan<byte>(data, (int)offset, (int)vertexBytes).CopyTo(MemoryMarshal.AsBytes(vertices.AsSpan()));
				offset += vertexBytes;

				var indices = new int[indexCount];
				new ReadOnlySpan<byte>(data, (int)offset, (int)indexBytes).CopyTo(MemoryMarshal.AsBytes(indices.AsSpan()));
				offset += indexBytes;

				foreach (var index in indices)
				{
					if (index < 0 || (uint)index >= vertexCount)
					{
						return false;
					}
				}

				result[h] = new HullData { Vertices = vertices, Triangles = indices, Volume = volume };
			}

			if (offset != length)
			{
				return false;
			}

			hulls = result;
			return true;
		}

		private static void WarnIo(string operation, Exception e)
		{
			if (Interlocked.Exchange(ref _ioWarned, 1) == 0)
			{
				Debug.LogWarning($"[Lge.Vhacd] Cache {operation} failed (further cache errors are not reported): {e.GetType().Name}: {e.Message}");
			}
		}
	}
}
