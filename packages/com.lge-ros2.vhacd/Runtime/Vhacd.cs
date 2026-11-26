/*
 * Copyright (c) 2026 LG Electronics Inc.
 *
 * SPDX-License-Identifier: MIT
 */

using System;
using System.Collections.Generic;
using System.Threading;
using UnityEngine;

namespace Lge.Vhacd
{
	/// <summary>One convex hull produced by <see cref="Vhacd.Decompose"/>. Same coordinate system as the input mesh.</summary>
	public sealed class HullData
	{
		public Vector3[] Vertices;
		public int[] Triangles;
		public double Volume;
	}

	/// <summary>
	/// V-HACD 4.1 convex decomposition. Thread-safe and free of UnityEngine.Mesh / main-thread-only APIs,
	/// so it can be called from Task.Run. Every call owns its own native handle.
	/// </summary>
	public static class Vhacd
	{
		/// <summary>Version of the bundled V-HACD source.</summary>
		public const string LibraryVersionString = "4.1.0";

		/// <summary>Native ABI version this managed code was written against.</summary>
		internal const uint ExpectedAbiVersion = 1;

		public static string LibraryVersion => LibraryVersionString;

		private static uint _abiVersion; // 0 until a successful query
		private static int _abiMismatchWarned;
		private static int _libraryMissingWarned;

		/// <summary>ABI version reported by the native library, or 0 if the library could not be loaded.</summary>
		public static uint AbiVersion
		{
			get
			{
				var cached = Volatile.Read(ref _abiVersion);
				if (cached != 0)
				{
					return cached;
				}

				try
				{
					var version = VhacdNative.lge_vhacd_abi_version();
					Volatile.Write(ref _abiVersion, version);
					if (version != ExpectedAbiVersion && Interlocked.Exchange(ref _abiMismatchWarned, 1) == 0)
					{
						Debug.LogWarning($"[Lge.Vhacd] Native ABI version {version} does not match expected {ExpectedAbiVersion}. Decomposition is disabled; reinstall the package and native library.");
					}
					return version;
				}
				catch (Exception e) when (e is DllNotFoundException || e is EntryPointNotFoundException || e is BadImageFormatException)
				{
					if (Interlocked.Exchange(ref _libraryMissingWarned, 1) == 0)
					{
						Debug.LogWarning($"[Lge.Vhacd] Native library 'lge_vhacd' could not be loaded: {e.Message}");
					}
					return 0;
				}
			}
		}

		/// <summary>
		/// Decomposes a triangle mesh into approximate convex hulls.
		/// Never throws: on invalid input, cancellation, native errors or a missing native library an empty array is returned
		/// (a warning is logged for errors). An empty result must not be cached.
		/// </summary>
		public static HullData[] Decompose(Vector3[] vertices, int[] triangles, in VhacdParameters p, CancellationToken ct = default)
		{
			var empty = Array.Empty<HullData>();
			var parameters = p;

			try
			{
				if (!ValidateInput(vertices, triangles))
				{
					return empty;
				}

				if (ct.IsCancellationRequested)
				{
					return empty;
				}

				if (!VhacdParameters.IsLayoutValid)
				{
					return empty;
				}

				var abi = AbiVersion;
				if (abi != ExpectedAbiVersion)
				{
					return empty;
				}

				var handle = VhacdNative.lge_vhacd_create();
				if (handle == IntPtr.Zero)
				{
					Debug.LogWarning("[Lge.Vhacd] lge_vhacd_create failed.");
					return empty;
				}

				var sync = new object();
				var destroyed = false;
				var registration = default(CancellationTokenRegistration);

				try
				{
					if (ct.CanBeCanceled)
					{
						registration = ct.Register(() =>
						{
							lock (sync)
							{
								if (!destroyed)
								{
									VhacdNative.lge_vhacd_cancel(handle);
								}
							}
						});
					}

					var result = Compute(handle, vertices, triangles, ref parameters);

					if (ct.IsCancellationRequested)
					{
						return empty;
					}

					if (result < 0)
					{
						Debug.LogWarning($"[Lge.Vhacd] lge_vhacd_compute failed (code {result}, {vertices.Length} vertices, {triangles.Length / 3} triangles).");
						return empty;
					}

					return ReadHulls(handle);
				}
				finally
				{
					// Waits for a running cancel callback, so the handle is never cancelled after destroy.
					registration.Dispose();
					lock (sync)
					{
						destroyed = true;
						VhacdNative.lge_vhacd_destroy(handle);
					}
				}
			}
			catch (Exception e) when (e is DllNotFoundException || e is EntryPointNotFoundException || e is BadImageFormatException)
			{
				if (Interlocked.Exchange(ref _libraryMissingWarned, 1) == 0)
				{
					Debug.LogWarning($"[Lge.Vhacd] Native library 'lge_vhacd' could not be loaded: {e.Message}");
				}
				return empty;
			}
			catch (Exception e)
			{
				Debug.LogWarning($"[Lge.Vhacd] Decompose failed: {e.GetType().Name}: {e.Message}");
				return empty;
			}
		}

		private static bool ValidateInput(Vector3[] vertices, int[] triangles)
		{
			if (vertices == null || triangles == null)
			{
				Debug.LogWarning("[Lge.Vhacd] Decompose: vertices/triangles is null.");
				return false;
			}

			if (vertices.Length == 0 || triangles.Length == 0)
			{
				return false;
			}

			if (triangles.Length % 3 != 0)
			{
				Debug.LogWarning($"[Lge.Vhacd] Decompose: triangle index count {triangles.Length} is not a multiple of 3.");
				return false;
			}

			var vertexCount = vertices.Length;
			for (var i = 0; i < triangles.Length; i++)
			{
				var index = triangles[i];
				if (index < 0 || index >= vertexCount)
				{
					Debug.LogWarning($"[Lge.Vhacd] Decompose: triangle index {index} out of range [0, {vertexCount}).");
					return false;
				}
			}

			for (var i = 0; i < vertexCount; i++)
			{
				var v = vertices[i];
				if (float.IsNaN(v.x) || float.IsInfinity(v.x) ||
					float.IsNaN(v.y) || float.IsInfinity(v.y) ||
					float.IsNaN(v.z) || float.IsInfinity(v.z))
				{
					Debug.LogWarning($"[Lge.Vhacd] Decompose: vertex {i} is not finite.");
					return false;
				}
			}

			return true;
		}

		private static int _convexityUnavailable;

		/// <summary>
		/// Ratio of the mesh's own volume to the volume of its convex hull, computed without voxelization
		/// (a few milliseconds for thousands of triangles). Values near 1 mean the mesh is already convex and
		/// can be used as a single hull. Thread-safe. Returns false if the input is invalid, the hull is
		/// degenerate, or the native library predates this function.
		/// </summary>
		public static unsafe bool TryGetConvexity(Vector3[] vertices, int[] triangles, out double ratio)
		{
			ratio = 0;
			if (Volatile.Read(ref _convexityUnavailable) != 0 || !ValidateInput(vertices, triangles))
			{
				return false;
			}

			try
			{
				double meshVolume, hullVolume;
				int result;
				fixed (Vector3* pv = vertices)
				fixed (int* pt = triangles)
				{
					result = VhacdNative.vhacd_convexity(
						(float*)pv, (uint)vertices.Length, (uint*)pt, (uint)(triangles.Length / 3), &meshVolume, &hullVolume);
				}

				if (result != 0 || !(hullVolume > 0) || double.IsNaN(meshVolume))
				{
					return false;
				}
				ratio = meshVolume / hullVolume;
				return true;
			}
			catch (Exception e) when (e is DllNotFoundException || e is EntryPointNotFoundException || e is BadImageFormatException)
			{
				if (Interlocked.Exchange(ref _convexityUnavailable, 1) == 0)
				{
					Debug.LogWarning($"[Lge.Vhacd] vhacd_convexity is unavailable ({e.GetType().Name}); convexity checks are disabled.");
				}
				return false;
			}
		}

		private static unsafe int Compute(IntPtr handle, Vector3[] vertices, int[] triangles, ref VhacdParameters parameters)
		{
			// Vector3 is three contiguous floats; int[] has the same layout as uint[].
			fixed (Vector3* pv = vertices)
			fixed (int* pt = triangles)
			fixed (VhacdParameters* pp = &parameters)
			{
				return VhacdNative.lge_vhacd_compute(handle, (float*)pv, (uint)vertices.Length, (uint*)pt, (uint)(triangles.Length / 3), pp);
			}
		}

		private static unsafe HullData[] ReadHulls(IntPtr handle)
		{
			var count = VhacdNative.lge_vhacd_hull_count(handle);
			var hulls = new List<HullData>((int)Math.Min(count, 4096u));

			for (uint i = 0; i < count; i++)
			{
				double* points;
				uint* tris;
				uint pointCount, triangleCount;
				double volume;

				var rc = VhacdNative.lge_vhacd_get_hull(handle, i, &points, &pointCount, &tris, &triangleCount, &volume);
				if (rc < 0 || points == null || tris == null || pointCount == 0 || triangleCount == 0)
				{
					continue;
				}

				var hullVertices = new Vector3[pointCount];
				for (var k = 0; k < pointCount; k++)
				{
					hullVertices[k] = new Vector3((float)points[k * 3], (float)points[k * 3 + 1], (float)points[k * 3 + 2]);
				}

				var indexCount = (long)triangleCount * 3;
				var hullTriangles = new int[indexCount];
				for (long k = 0; k < indexCount; k++)
				{
					hullTriangles[k] = (int)tris[k];
				}

				hulls.Add(new HullData
				{
					Vertices = hullVertices,
					Triangles = hullTriangles,
					Volume = volume,
				});
			}

			return hulls.ToArray();
		}
	}
}
