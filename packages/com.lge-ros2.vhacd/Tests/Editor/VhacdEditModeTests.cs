/*
 * Copyright (c) 2026 LG Electronics Inc.
 *
 * SPDX-License-Identifier: MIT
 */

using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using NUnit.Framework;
using UnityEngine;

namespace Lge.Vhacd.Tests
{
	internal static class TestMeshes
	{
		// 2 x 4 x 6 box (volume 48).
		public static void Box(out Vector3[] vertices, out int[] triangles)
		{
			vertices = new Vector3[8];
			for (var i = 0; i < 8; i++)
			{
				vertices[i] = new Vector3((i & 1) != 0 ? 1f : -1f, (i & 2) != 0 ? 2f : -2f, (i & 4) != 0 ? 3f : -3f);
			}

			var quads = new[,] { { 0, 2, 3, 1 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 1, 3, 7, 5 } };
			triangles = new int[36];
			for (var q = 0; q < 6; q++)
			{
				var t = q * 6;
				triangles[t] = quads[q, 0];
				triangles[t + 1] = quads[q, 1];
				triangles[t + 2] = quads[q, 2];
				triangles[t + 3] = quads[q, 0];
				triangles[t + 4] = quads[q, 2];
				triangles[t + 5] = quads[q, 3];
			}
		}

		// L-shaped polygon (area 3, convex hull area 3.5) extruded by 1.
		public static void LPrism(out Vector3[] vertices, out int[] triangles)
		{
			var polygon = new[] { new Vector2(0, 0), new Vector2(2, 0), new Vector2(2, 1), new Vector2(1, 1), new Vector2(1, 2), new Vector2(0, 2) };
			vertices = new Vector3[12];
			for (var i = 0; i < 6; i++)
			{
				vertices[i] = new Vector3(polygon[i].x, polygon[i].y, 0f);
				vertices[i + 6] = new Vector3(polygon[i].x, polygon[i].y, 1f);
			}

			var list = new System.Collections.Generic.List<int>();
			// The polygon is star-shaped from vertex 0, so a fan triangulates both caps.
			for (var i = 1; i + 1 < 6; i++)
			{
				list.AddRange(new[] { 6, i + 6, i + 7 });
				list.AddRange(new[] { 0, i + 1, i });
			}
			for (var i = 0; i < 6; i++)
			{
				var j = (i + 1) % 6;
				list.AddRange(new[] { i, j, j + 6, i, j + 6, i + 6 });
			}
			triangles = list.ToArray();
		}

		public static HullData[] SampleHulls()
		{
			return new[]
			{
				new HullData
				{
					Vertices = new[] { Vector3.zero, Vector3.right, Vector3.up, Vector3.forward },
					Triangles = new[] { 0, 1, 2, 0, 2, 3, 0, 3, 1, 1, 3, 2 },
					Volume = 1.0 / 6.0,
				},
				new HullData
				{
					Vertices = new[] { new Vector3(2, 0, 0), new Vector3(3, 0, 0), new Vector3(2, 1, 0), new Vector3(2, 0, 1) },
					Triangles = new[] { 0, 1, 2, 0, 2, 3, 0, 3, 1, 1, 3, 2 },
					Volume = 1.0 / 6.0,
				},
			};
		}
	}

	public class VhacdParametersTests
	{
		[Test]
		public void Layout_MatchesNativeStructSize()
		{
			Assert.That(Marshal.SizeOf<VhacdParameters>(), Is.EqualTo(40));
		}

		[Test]
		public void Default_KeepsTunedValues()
		{
			var p = VhacdParameters.Default;

			Assert.That(p.MinimumVolumePercentErrorAllowed, Is.EqualTo(100.0));
			Assert.That(p.MaxConvexHulls, Is.EqualTo(32u));
			Assert.That(p.Resolution, Is.EqualTo(100000u));
			Assert.That(p.MaxRecursionDepth, Is.EqualTo(10u));
			Assert.That(p.MaxNumVerticesPerCH, Is.EqualTo(32u));
			Assert.That(p.MinEdgeLength, Is.EqualTo(2u));
			Assert.That(p.FillMode, Is.EqualTo(FillMode.FloodFill));
			Assert.That(p.ShrinkWrap, Is.True);
			Assert.That(p.AsyncACD, Is.True);
			Assert.That(p.FindBestPlane, Is.False);
		}

		[Test]
		public void BoolProperties_RoundTrip()
		{
			var p = VhacdParameters.Default;
			p.ShrinkWrap = false;
			p.AsyncACD = false;
			p.FindBestPlane = true;

			Assert.That(p.ShrinkWrap, Is.False);
			Assert.That(p.AsyncACD, Is.False);
			Assert.That(p.FindBestPlane, Is.True);
		}
	}

	public class VhacdCacheTests
	{
		private string _directory;

		[SetUp]
		public void SetUp()
		{
			_directory = Path.Combine(Path.GetTempPath(), "lge-vhacd-test-" + Guid.NewGuid().ToString("N"));
		}

		[TearDown]
		public void TearDown()
		{
			if (Directory.Exists(_directory))
			{
				Directory.Delete(_directory, true);
			}
		}

		private static string Key(int seed)
		{
			TestMeshes.Box(out var vertices, out var triangles);
			vertices[0].x += seed;
			return VhacdCache.ComputeKey(vertices, triangles, VhacdParameters.Default);
		}

		private string PathOf(string key) => Path.Combine(_directory, key.Substring(0, 2), key + ".bin");

		[Test]
		public void Constructor_RejectsEmptyDirectory()
		{
			Assert.Throws<ArgumentException>(() => new VhacdCache(string.Empty));
		}

		[Test]
		public void ComputeKey_IsDeterministicLowercaseSha256Hex()
		{
			var key = Key(0);

			Assert.That(key, Is.EqualTo(Key(0)));
			Assert.That(key, Does.Match("^[0-9a-f]{64}$"));
		}

		[Test]
		public void ComputeKey_ChangesWithVerticesTrianglesAndParameters()
		{
			TestMeshes.Box(out var vertices, out var triangles);
			var p = VhacdParameters.Default;
			var baseKey = VhacdCache.ComputeKey(vertices, triangles, p);

			var movedVertices = (Vector3[])vertices.Clone();
			movedVertices[3].y += 1e-4f;
			var swappedTriangles = (int[])triangles.Clone();
			(swappedTriangles[1], swappedTriangles[2]) = (swappedTriangles[2], swappedTriangles[1]);
			var otherParams = p;
			otherParams.Resolution += 1;
			var otherFlag = p;
			otherFlag.ShrinkWrap = !p.ShrinkWrap;

			Assert.That(VhacdCache.ComputeKey(movedVertices, triangles, p), Is.Not.EqualTo(baseKey));
			Assert.That(VhacdCache.ComputeKey(vertices, swappedTriangles, p), Is.Not.EqualTo(baseKey));
			Assert.That(VhacdCache.ComputeKey(vertices, triangles, otherParams), Is.Not.EqualTo(baseKey));
			Assert.That(VhacdCache.ComputeKey(vertices, triangles, otherFlag), Is.Not.EqualTo(baseKey));
		}

		[Test]
		public void StoreThenLoad_ReturnsTheSameHulls()
		{
			var cache = new VhacdCache(_directory);
			var key = Key(0);
			var stored = TestMeshes.SampleHulls();

			cache.Store(key, stored);
			Assert.That(cache.TryLoad(key, out var loaded), Is.True);

			Assert.That(loaded.Length, Is.EqualTo(stored.Length));
			for (var i = 0; i < stored.Length; i++)
			{
				Assert.That(loaded[i].Vertices, Is.EqualTo(stored[i].Vertices));
				Assert.That(loaded[i].Triangles, Is.EqualTo(stored[i].Triangles));
				Assert.That(loaded[i].Volume, Is.EqualTo(stored[i].Volume));
			}
		}

		[Test]
		public void TryLoad_MissingOrInvalidKey_IsMiss()
		{
			var cache = new VhacdCache(_directory);

			Assert.That(cache.TryLoad(Key(1), out var hulls), Is.False);
			Assert.That(hulls, Is.Null);
			Assert.That(cache.TryLoad("../not-a-key", out _), Is.False);
			Assert.That(cache.TryLoad(null, out _), Is.False);
		}

		[Test]
		public void Store_IgnoresEmptyResultsAndInvalidKeys()
		{
			var cache = new VhacdCache(_directory);

			cache.Store(Key(0), Array.Empty<HullData>());
			cache.Store(Key(1), null);
			cache.Store("ZZ", TestMeshes.SampleHulls());

			Assert.That(Directory.Exists(_directory) ? Directory.GetFiles(_directory, "*", SearchOption.AllDirectories) : Array.Empty<string>(), Is.Empty);
		}

		[Test]
		public void TryLoad_CorruptedEntry_IsDeletedAndReportedAsMiss()
		{
			var cache = new VhacdCache(_directory);
			var key = Key(0);
			cache.Store(key, TestMeshes.SampleHulls());

			var path = PathOf(key);
			var bytes = File.ReadAllBytes(path);
			File.WriteAllBytes(path, bytes.Take(bytes.Length - 7).ToArray());

			Assert.That(cache.TryLoad(key, out var hulls), Is.False);
			Assert.That(hulls, Is.Null);
			Assert.That(File.Exists(path), Is.False);
		}

		[Test]
		public void TryLoad_Hit_RefreshesTimestampForLru()
		{
			var cache = new VhacdCache(_directory);
			var key = Key(0);
			cache.Store(key, TestMeshes.SampleHulls());
			var old = DateTime.UtcNow.AddDays(-10);
			File.SetLastWriteTimeUtc(PathOf(key), old);

			Assert.That(cache.TryLoad(key, out _), Is.True);

			Assert.That(File.GetLastWriteTimeUtc(PathOf(key)), Is.GreaterThan(old.AddDays(1)));
		}

		[Test]
		public void Trim_RemovesLeastRecentlyUsedEntriesAndStaleTempFiles()
		{
			var probe = new VhacdCache(_directory);
			probe.Store(Key(0), TestMeshes.SampleHulls());
			var entrySize = new FileInfo(PathOf(Key(0))).Length;

			// Room for two entries; three are stored, oldest first.
			var cache = new VhacdCache(_directory, entrySize * 2 + entrySize / 2);
			cache.Store(Key(1), TestMeshes.SampleHulls());
			cache.Store(Key(2), TestMeshes.SampleHulls());
			var now = DateTime.UtcNow;
			File.SetLastWriteTimeUtc(PathOf(Key(0)), now.AddMinutes(-30));
			File.SetLastWriteTimeUtc(PathOf(Key(1)), now.AddMinutes(-20));
			File.SetLastWriteTimeUtc(PathOf(Key(2)), now.AddMinutes(-10));

			var staleTemp = PathOf(Key(3)) + ".stale.tmp";
			var freshTemp = PathOf(Key(4)) + ".fresh.tmp";
			Directory.CreateDirectory(Path.GetDirectoryName(staleTemp));
			Directory.CreateDirectory(Path.GetDirectoryName(freshTemp));
			File.WriteAllBytes(staleTemp, new byte[] { 1 });
			File.WriteAllBytes(freshTemp, new byte[] { 1 });
			File.SetLastWriteTimeUtc(staleTemp, now.AddHours(-2));

			var trim = typeof(VhacdCache).GetMethod("Trim", BindingFlags.NonPublic | BindingFlags.Instance);
			Assert.That(trim, Is.Not.Null);
			trim.Invoke(cache, null);

			Assert.That(File.Exists(PathOf(Key(0))), Is.False, "oldest entry should be evicted");
			Assert.That(File.Exists(PathOf(Key(1))), Is.True);
			Assert.That(File.Exists(PathOf(Key(2))), Is.True);
			Assert.That(File.Exists(staleTemp), Is.False);
			Assert.That(File.Exists(freshTemp), Is.True);
		}
	}

	public class VhacdNativeTests
	{
		[Test]
		public void NativeLibrary_ReportsExpectedAbiVersion()
		{
			Assert.That(Vhacd.AbiVersion, Is.EqualTo(1u));
			Assert.That(Vhacd.LibraryVersion, Is.EqualTo("4.1.0"));
		}

		[Test]
		public void TryGetConvexity_BoxIsItsOwnHull()
		{
			TestMeshes.Box(out var vertices, out var triangles);

			Assert.That(Vhacd.TryGetConvexity(vertices, triangles, out var ratio), Is.True);
			Assert.That(ratio, Is.EqualTo(1.0).Within(1e-6));
		}

		[Test]
		public void TryGetConvexity_LPrismMatchesAreaRatio()
		{
			TestMeshes.LPrism(out var vertices, out var triangles);

			Assert.That(Vhacd.TryGetConvexity(vertices, triangles, out var ratio), Is.True);
			Assert.That(ratio, Is.EqualTo(3.0 / 3.5).Within(1e-5));
		}

		[Test]
		public void TryGetConvexity_InvalidInput_ReturnsFalse()
		{
			TestMeshes.Box(out var vertices, out var triangles);

			Assert.That(Vhacd.TryGetConvexity(null, triangles, out _), Is.False);
			Assert.That(Vhacd.TryGetConvexity(vertices, null, out _), Is.False);
			Assert.That(Vhacd.TryGetConvexity(vertices, triangles.Take(35).ToArray(), out _), Is.False);
		}

		[Test]
		public void Decompose_BoxGivesOneHull()
		{
			TestMeshes.Box(out var vertices, out var triangles);

			var hulls = Vhacd.Decompose(vertices, triangles, VhacdParameters.Default);

			Assert.That(hulls.Length, Is.EqualTo(1));
			Assert.That(hulls[0].Volume, Is.GreaterThan(0.0));
			Assert.That(hulls[0].Triangles.Length % 3, Is.Zero);
			Assert.That(hulls[0].Triangles.All(index => index >= 0 && index < hulls[0].Vertices.Length), Is.True);
		}

		[Test]
		public void Decompose_ConcaveMeshGivesSeveralHulls()
		{
			TestMeshes.LPrism(out var vertices, out var triangles);
			var p = VhacdParameters.Default;
			p.MinimumVolumePercentErrorAllowed = 1.0;

			var hulls = Vhacd.Decompose(vertices, triangles, p);

			Assert.That(hulls.Length, Is.GreaterThanOrEqualTo(2));
			Assert.That(hulls.All(hull => hull.Volume > 0.0), Is.True);
		}

		[Test]
		public void Decompose_InvalidOrCancelled_ReturnsEmptyWithoutThrowing()
		{
			TestMeshes.Box(out var vertices, out var triangles);
			using var cancelled = new CancellationTokenSource();
			cancelled.Cancel();

			Assert.That(Vhacd.Decompose(null, triangles, VhacdParameters.Default), Is.Empty);
			Assert.That(Vhacd.Decompose(vertices, new[] { 0, 1, 99 }, VhacdParameters.Default), Is.Empty);
			Assert.That(Vhacd.Decompose(vertices, triangles, VhacdParameters.Default, cancelled.Token), Is.Empty);
		}
	}
}
