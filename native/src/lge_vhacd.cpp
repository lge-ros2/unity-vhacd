// Shim around the header-only V-HACD 4.x with a flat C ABI (see include/lge_vhacd.h).
#define ENABLE_VHACD_IMPLEMENTATION 1
#include "VHACD.h"

#define LGE_VHACD_BUILD 1
#include "lge_vhacd.h"

#include <atomic>
#include <exception>
#include <memory>
#include <new>
#include <vector>

namespace {

struct Hull {
	std::vector<double> points; // xyz
	std::vector<uint32_t> triangles; // 3 indices per triangle
	double volume = 0.0;
};

// Polled by V-HACD's progress reporting: re-applies a cancel request that arrived before
// Compute() reset its internal canceled flag.
class CancelWatcher final : public VHACD::IVHACD::IUserCallback {
public:
	explicit CancelWatcher(const std::atomic<bool>& flag, VHACD::IVHACD* impl)
		: flag_(flag), impl_(impl) {}

	void Update(const double, const double, const char* const, const char*) override {
		if (flag_.load(std::memory_order_acquire)) {
			impl_->Cancel();
		}
	}

private:
	const std::atomic<bool>& flag_;
	VHACD::IVHACD* impl_;
};

struct Handle {
	VHACD::IVHACD* impl = nullptr;
	std::atomic<bool> cancelRequested{false};
	std::vector<Hull> hulls;

	Handle() : impl(VHACD::CreateVHACD()) {
		if (impl == nullptr) {
			throw std::bad_alloc();
		}
	}
	~Handle() {
		if (impl != nullptr) {
			impl->Release();
		}
	}
	Handle(const Handle&) = delete;
	Handle& operator=(const Handle&) = delete;
};

} // namespace

extern "C" {

uint32_t lge_vhacd_abi_version(void) {
	return LGE_VHACD_ABI_VERSION;
}

void* lge_vhacd_create(void) {
	try {
		return new Handle();
	} catch (...) {
		return nullptr;
	}
}

int lge_vhacd_compute(void* h, const float* pts, uint32_t nPts, const uint32_t* tris, uint32_t nTris, const lge_vhacd_params* p) {
	if (h == nullptr || pts == nullptr || tris == nullptr || p == nullptr || nPts == 0 || nTris == 0) {
		return LGE_VHACD_ERR_INVALID_ARG;
	}
	if (p->fillMode > LGE_VHACD_FILL_RAYCAST) {
		return LGE_VHACD_ERR_INVALID_ARG;
	}

	Handle* handle = static_cast<Handle*>(h);
	try {
		handle->hulls.clear();

		const uint64_t indexCount = static_cast<uint64_t>(nTris) * 3u;
		for (uint64_t i = 0; i < indexCount; ++i) {
			if (tris[i] >= nPts) {
				return LGE_VHACD_ERR_INVALID_ARG;
			}
		}

		if (handle->cancelRequested.load(std::memory_order_acquire)) {
			return LGE_VHACD_ERR_CANCELED;
		}

		VHACD::IVHACD::Parameters params;
		params.m_maxConvexHulls = p->maxConvexHulls;
		params.m_resolution = p->resolution;
		params.m_minimumVolumePercentErrorAllowed = p->minimumVolumePercentErrorAllowed;
		params.m_maxRecursionDepth = p->maxRecursionDepth;
		params.m_shrinkWrap = p->shrinkWrap != 0;
		params.m_fillMode = static_cast<VHACD::FillMode>(p->fillMode);
		params.m_maxNumVerticesPerCH = p->maxNumVerticesPerCH;
		params.m_asyncACD = p->asyncACD != 0;
		params.m_minEdgeLength = p->minEdgeLength;
		params.m_findBestPlane = p->findBestPlane != 0;

		CancelWatcher watcher(handle->cancelRequested, handle->impl);
		params.m_callback = &watcher;

		const bool ok = handle->impl->Compute(pts, nPts, tris, nTris, params);
		if (handle->cancelRequested.load(std::memory_order_acquire)) {
			return LGE_VHACD_ERR_CANCELED;
		}
		if (!ok) {
			return LGE_VHACD_ERR_COMPUTE_FAILED;
		}

		const uint32_t count = handle->impl->GetNConvexHulls();
		handle->hulls.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			VHACD::IVHACD::ConvexHull ch;
			if (!handle->impl->GetConvexHull(i, ch)) {
				continue;
			}
			Hull hull;
			hull.volume = ch.m_volume;
			hull.points.reserve(ch.m_points.size() * 3);
			for (const VHACD::Vertex& v : ch.m_points) {
				hull.points.push_back(v.mX);
				hull.points.push_back(v.mY);
				hull.points.push_back(v.mZ);
			}
			hull.triangles.reserve(ch.m_triangles.size() * 3);
			for (const VHACD::Triangle& t : ch.m_triangles) {
				hull.triangles.push_back(t.mI0);
				hull.triangles.push_back(t.mI1);
				hull.triangles.push_back(t.mI2);
			}
			handle->hulls.push_back(std::move(hull));
		}
		// V-HACD keeps its own copy of the hulls; the shim owns what the caller reads.
		handle->impl->Clean();
		return LGE_VHACD_OK;
	} catch (...) {
		handle->hulls.clear();
		return LGE_VHACD_ERR_EXCEPTION;
	}
}

void lge_vhacd_cancel(void* h) {
	if (h == nullptr) {
		return;
	}
	Handle* handle = static_cast<Handle*>(h);
	handle->cancelRequested.store(true, std::memory_order_release);
	try {
		handle->impl->Cancel();
	} catch (...) {
	}
}

uint32_t lge_vhacd_hull_count(void* h) {
	if (h == nullptr) {
		return 0;
	}
	return static_cast<uint32_t>(static_cast<Handle*>(h)->hulls.size());
}

int lge_vhacd_get_hull(void* h, uint32_t i, const double** pts, uint32_t* nPts, const uint32_t** tris, uint32_t* nTris, double* volume) {
	if (h == nullptr || pts == nullptr || nPts == nullptr || tris == nullptr || nTris == nullptr) {
		return LGE_VHACD_ERR_INVALID_ARG;
	}
	const Handle* handle = static_cast<const Handle*>(h);
	if (i >= handle->hulls.size()) {
		return LGE_VHACD_ERR_INVALID_ARG;
	}
	const Hull& hull = handle->hulls[i];
	*pts = hull.points.data();
	*nPts = static_cast<uint32_t>(hull.points.size() / 3);
	*tris = hull.triangles.data();
	*nTris = static_cast<uint32_t>(hull.triangles.size() / 3);
	if (volume != nullptr) {
		*volume = hull.volume;
	}
	return LGE_VHACD_OK;
}

void lge_vhacd_destroy(void* h) {
	delete static_cast<Handle*>(h);
}

int vhacd_convexity(const float* pts, uint32_t nPts, const uint32_t* tris, uint32_t nTris, double* meshVolume, double* hullVolume) {
	if (!pts || !tris || !meshVolume || !hullVolume || nPts < 4 || nTris < 4) {
		return -1;
	}
	try {
		std::vector<VHACD::Vertex> vertices;
		vertices.reserve(nPts);
		for (uint32_t i = 0; i < nPts; ++i) {
			vertices.emplace_back(pts[i * 3], pts[i * 3 + 1], pts[i * 3 + 2]);
		}
		std::vector<VHACD::Triangle> triangles;
		triangles.reserve(nTris);
		for (uint32_t i = 0; i < nTris; ++i) {
			const uint32_t a = tris[i * 3], b = tris[i * 3 + 1], c = tris[i * 3 + 2];
			if (a >= nPts || b >= nPts || c >= nPts) {
				return -1;
			}
			triangles.emplace_back(a, b, c);
		}

		VHACD::QuickHull qh;
		if (qh.ComputeConvexHull(vertices, nPts) == 0) {
			return -2;
		}
		*meshVolume = VHACD::ComputeMeshVolume(vertices, triangles);
		*hullVolume = VHACD::ComputeMeshVolume(qh.GetVertices(), qh.GetIndices());
		return 0;
	} catch (...) {
		return -4;
	}
}

} // extern "C"
