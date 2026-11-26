/*
 * Copyright (c) 2026 LG Electronics Inc.
 *
 * SPDX-License-Identifier: MIT
 */

using System;
using System.Runtime.InteropServices;

namespace Lge.Vhacd
{
	/// <summary>P/Invoke declarations of the lge_vhacd C ABI (native/include/lge_vhacd.h).</summary>
	internal static unsafe class VhacdNative
	{
		// Unity resolves this to liblge_vhacd.so (Linux) / lge_vhacd.dll (Windows).
		private const string Library = "lge_vhacd";

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern uint lge_vhacd_abi_version();

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern IntPtr lge_vhacd_create();

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern int lge_vhacd_compute(
			IntPtr handle, float* points, uint pointCount, uint* triangles, uint triangleCount, VhacdParameters* parameters);

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern void lge_vhacd_cancel(IntPtr handle);

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern uint lge_vhacd_hull_count(IntPtr handle);

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern int lge_vhacd_get_hull(
			IntPtr handle, uint index, double** points, uint* pointCount, uint** triangles, uint* triangleCount, double* volume);

		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern void lge_vhacd_destroy(IntPtr handle);

		// Added after ABI version 1 (additive); missing in libraries built before 0.1.1.
		[DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
		internal static extern int vhacd_convexity(
			float* points, uint pointCount, uint* triangles, uint triangleCount, double* meshVolume, double* hullVolume);
	}
}
