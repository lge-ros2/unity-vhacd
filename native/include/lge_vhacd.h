// C ABI of the V-HACD 4.x shim used by the com.lge-ros2.vhacd Unity package.
// Keep this file in sync with packages/com.lge-ros2.vhacd/Runtime/VhacdNative.cs and VhacdParameters.cs.
#ifndef LGE_VHACD_H
#define LGE_VHACD_H

#include <stdint.h>

#if defined(_WIN32)
#	if defined(LGE_VHACD_BUILD)
#		define LGE_VHACD_API __declspec(dllexport)
#	else
#		define LGE_VHACD_API __declspec(dllimport)
#	endif
#else
#	define LGE_VHACD_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define LGE_VHACD_ABI_VERSION 1u

// Return codes. 0 is success, anything negative is an error.
#define LGE_VHACD_OK 0
#define LGE_VHACD_ERR_INVALID_ARG -1 // null pointer, empty mesh, index out of range, ...
#define LGE_VHACD_ERR_COMPUTE_FAILED -2 // V-HACD refused or failed to run
#define LGE_VHACD_ERR_CANCELED -3 // lge_vhacd_cancel() was called
#define LGE_VHACD_ERR_EXCEPTION -4 // C++ exception inside the library (e.g. out of memory)

// fillMode values.
#define LGE_VHACD_FILL_FLOOD 0u
#define LGE_VHACD_FILL_SURFACE 1u
#define LGE_VHACD_FILL_RAYCAST 2u

// double first so there is no implicit padding between members: 8 + 6 * 4 + 4 * 1 = 36, padded to 40.
typedef struct lge_vhacd_params {
	double minimumVolumePercentErrorAllowed;
	uint32_t maxConvexHulls;
	uint32_t resolution;
	uint32_t maxRecursionDepth;
	uint32_t maxNumVerticesPerCH;
	uint32_t minEdgeLength;
	uint32_t fillMode; // 0 flood, 1 surface, 2 raycast
	uint8_t shrinkWrap;
	uint8_t asyncACD;
	uint8_t findBestPlane;
	uint8_t _reserved;
} lge_vhacd_params;

#ifdef __cplusplus
static_assert(sizeof(lge_vhacd_params) == 40, "lge_vhacd_params must be 40 bytes");
#else
_Static_assert(sizeof(lge_vhacd_params) == 40, "lge_vhacd_params must be 40 bytes");
#endif

LGE_VHACD_API uint32_t lge_vhacd_abi_version(void);

// A handle owns one V-HACD instance and the hulls of its last successful compute.
// Different handles may be used concurrently from different threads; a single handle is not thread safe,
// except for lge_vhacd_cancel(), which may be called from any thread while lge_vhacd_compute() runs.
LGE_VHACD_API void* lge_vhacd_create(void);

// pts: nPts * 3 floats (xyz), tris: nTris * 3 uint32 vertex indices. Blocks until finished.
// Previous hulls of the handle are discarded. Returns 0 on success, a negative LGE_VHACD_ERR_* otherwise.
LGE_VHACD_API int lge_vhacd_compute(void* h, const float* pts, uint32_t nPts, const uint32_t* tris, uint32_t nTris, const lge_vhacd_params* p);

LGE_VHACD_API void lge_vhacd_cancel(void* h);

// 0 when nothing was computed, the compute failed or it was canceled.
LGE_VHACD_API uint32_t lge_vhacd_hull_count(void* h);

// Hull i: pts is nPts * 3 doubles (xyz), tris is nTris * 3 uint32 indices, both in the coordinate system of the input mesh.
// The pointers stay valid until the next lge_vhacd_compute() or lge_vhacd_destroy() on the same handle. volume may be null.
LGE_VHACD_API int lge_vhacd_get_hull(void* h, uint32_t i, const double** pts, uint32_t* nPts, const uint32_t** tris, uint32_t* nTris, double* volume);

LGE_VHACD_API void lge_vhacd_destroy(void* h);

// Volume of the closed triangle mesh (absolute signed-tetrahedron sum) and of its convex hull, without
// voxelization. meshVolume / hullVolume close to 1 means the mesh is already convex. Stateless and
// thread-safe. Added after ABI version 1 without changing existing entry points; older libraries lack it.
LGE_VHACD_API int vhacd_convexity(const float* pts, uint32_t nPts, const uint32_t* tris, uint32_t nTris, double* meshVolume, double* hullVolume);

#ifdef __cplusplus
}
#endif

#endif // LGE_VHACD_H
