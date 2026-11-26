/*
 * Copyright (c) 2026 LG Electronics Inc.
 *
 * SPDX-License-Identifier: MIT
 */

using System.Runtime.InteropServices;
using System.Threading;
using UnityEngine;

namespace Lge.Vhacd
{
	/// <summary>Voxel fill algorithm used by V-HACD (values match the native ABI).</summary>
	public enum FillMode : uint
	{
		FloodFill = 0,
		SurfaceOnly = 1,
		RaycastFill = 2,
	}

	/// <summary>
	/// Decomposition parameters. Memory layout is identical to the native lge_vhacd_params (40 bytes);
	/// do not reorder or add fields.
	/// </summary>
	[StructLayout(LayoutKind.Sequential)]
	public struct VhacdParameters
	{
		internal const int NativeSize = 40;

		/// <summary>Stop splitting when the volume error (in percent) of a part falls below this value.</summary>
		public double MinimumVolumePercentErrorAllowed;

		/// <summary>Maximum number of convex hulls to generate.</summary>
		public uint MaxConvexHulls;

		/// <summary>Maximum number of voxels used for the voxelized mesh.</summary>
		public uint Resolution;

		/// <summary>Maximum recursion depth of the decomposition.</summary>
		public uint MaxRecursionDepth;

		/// <summary>Maximum number of vertices of each generated hull.</summary>
		public uint MaxNumVerticesPerCH;

		/// <summary>Minimum size (in voxels) of a part edge; smaller parts are not split further.</summary>
		public uint MinEdgeLength;

		public FillMode FillMode;

		private byte _shrinkWrap;
		private byte _asyncACD;
		private byte _findBestPlane;
#pragma warning disable 0169
		private byte _reserved;
#pragma warning restore 0169

		/// <summary>Shrink the hull vertices onto the source mesh surface.</summary>
		public bool ShrinkWrap
		{
			get => _shrinkWrap != 0;
			set => _shrinkWrap = value ? (byte)1 : (byte)0;
		}

		/// <summary>Let V-HACD use its own worker threads (parallel decomposition).</summary>
		public bool AsyncACD
		{
			get => _asyncACD != 0;
			set => _asyncACD = value ? (byte)1 : (byte)0;
		}

		/// <summary>Refine the split plane (slower, usually slightly better parts).</summary>
		public bool FindBestPlane
		{
			get => _findBestPlane != 0;
			set => _findBestPlane = value ? (byte)1 : (byte)0;
		}

		public static VhacdParameters Default
		{
			get
			{
				var p = new VhacdParameters
				{
					// Bench (22 robot meshes): 1.0 always saturates MaxConvexHulls; 100 gives ~1.8x the
					// legacy 2.3 hull count with tighter fit at ~3.6x the speed. 150-200 matches 2.3's hull count.
					MinimumVolumePercentErrorAllowed = 100.0,
					MaxConvexHulls = 32,
					Resolution = 100000,
					MaxRecursionDepth = 10,
					MaxNumVerticesPerCH = 32,
					MinEdgeLength = 2,
					FillMode = FillMode.FloodFill,
				};
				p.ShrinkWrap = true;
				p.AsyncACD = true;
				p.FindBestPlane = false;
				return p;
			}
		}

		private static int _layoutState; // 0 = unchecked, 1 = valid, 2 = invalid

		/// <summary>Verifies once that the managed layout matches the native ABI; logs an error once if not.</summary>
		internal static bool IsLayoutValid
		{
			get
			{
				var state = Volatile.Read(ref _layoutState);
				if (state == 0)
				{
					var size = Marshal.SizeOf<VhacdParameters>();
					state = (size == NativeSize) ? 1 : 2;
					if (Interlocked.CompareExchange(ref _layoutState, state, 0) == 0 && state == 2)
					{
						Debug.LogError($"[Lge.Vhacd] VhacdParameters size is {size} bytes, expected {NativeSize}. Decomposition is disabled.");
					}
					state = Volatile.Read(ref _layoutState);
				}
				return state == 1;
			}
		}

		/// <summary>Layout-independent, deterministic serialization of the parameters (used for cache keys).</summary>
		internal void WriteKeyBytes(byte[] destination, int offset)
		{
			System.BitConverter.GetBytes(MinimumVolumePercentErrorAllowed).CopyTo(destination, offset);
			System.BitConverter.GetBytes(MaxConvexHulls).CopyTo(destination, offset + 8);
			System.BitConverter.GetBytes(Resolution).CopyTo(destination, offset + 12);
			System.BitConverter.GetBytes(MaxRecursionDepth).CopyTo(destination, offset + 16);
			System.BitConverter.GetBytes(MaxNumVerticesPerCH).CopyTo(destination, offset + 20);
			System.BitConverter.GetBytes(MinEdgeLength).CopyTo(destination, offset + 24);
			System.BitConverter.GetBytes((uint)FillMode).CopyTo(destination, offset + 28);
			destination[offset + 32] = _shrinkWrap != 0 ? (byte)1 : (byte)0;
			destination[offset + 33] = _asyncACD != 0 ? (byte)1 : (byte)0;
			destination[offset + 34] = _findBestPlane != 0 ? (byte)1 : (byte)0;
			destination[offset + 35] = 0;
		}

		internal const int KeyByteCount = 36;
	}
}
