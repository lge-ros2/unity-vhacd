// Tests of the lge_vhacd C ABI: hull counts of simple shapes, concurrent handles, cancel, argument checks,
// and vhacd_convexity() volume ratios.
#include "lge_vhacd.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <utility>
#include <vector>

#define CHECK(cond)                                                                        \
	do {                                                                                   \
		if (!(cond)) {                                                                     \
			std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			std::exit(1);                                                                  \
		}                                                                                  \
	} while (0)

namespace {

struct Mesh {
	std::vector<float> points;
	std::vector<uint32_t> triangles;
};

struct Summary {
	int code = 0;
	uint32_t hulls = 0;
	uint64_t pointTotal = 0;
	uint64_t triangleTotal = 0;
	bool operator==(const Summary& o) const {
		return code == o.code && hulls == o.hulls && pointTotal == o.pointTotal && triangleTotal == o.triangleTotal;
	}
};

Mesh MakeBox(float sx, float sy, float sz) {
	Mesh m;
	for (int i = 0; i < 8; ++i) {
		m.points.push_back((i & 1) ? sx : -sx);
		m.points.push_back((i & 2) ? sy : -sy);
		m.points.push_back((i & 4) ? sz : -sz);
	}
	// Outward facing quads of the cube, two triangles each.
	const uint32_t quads[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
	for (const auto& q : quads) {
		m.triangles.insert(m.triangles.end(), {q[0], q[1], q[2], q[0], q[2], q[3]});
	}
	return m;
}

// L-shaped prism: a concave polygon extruded along z.
Mesh MakeLPrism() {
	const float poly[6][2] = {{0, 0}, {2, 0}, {2, 1}, {1, 1}, {1, 2}, {0, 2}};
	Mesh m;
	for (int layer = 0; layer < 2; ++layer) {
		for (const auto& p : poly) {
			m.points.insert(m.points.end(), {p[0], p[1], layer ? 1.0f : 0.0f});
		}
	}
	// The polygon is convex as seen from vertex 0, so a fan triangulates it.
	for (uint32_t i = 1; i + 1 < 6; ++i) {
		m.triangles.insert(m.triangles.end(), {6, i + 6, i + 1 + 6}); // top (z = 1), counter clockwise seen from +z
		m.triangles.insert(m.triangles.end(), {0, i + 1, i}); // bottom (z = 0), reversed
	}
	for (uint32_t i = 0; i < 6; ++i) {
		const uint32_t j = (i + 1) % 6;
		m.triangles.insert(m.triangles.end(), {i, j, j + 6, i, j + 6, i + 6});
	}
	return m;
}

Mesh MakeTorus(int major, int minor, float R, float r) {
	Mesh m;
	const float twoPi = 6.28318530718f;
	for (int i = 0; i < major; ++i) {
		const float u = twoPi * i / major;
		for (int j = 0; j < minor; ++j) {
			const float v = twoPi * j / minor;
			m.points.push_back((R + r * std::cos(v)) * std::cos(u));
			m.points.push_back((R + r * std::cos(v)) * std::sin(u));
			m.points.push_back(r * std::sin(v));
		}
	}
	for (int i = 0; i < major; ++i) {
		for (int j = 0; j < minor; ++j) {
			const uint32_t a = i * minor + j;
			const uint32_t b = ((i + 1) % major) * minor + j;
			const uint32_t c = ((i + 1) % major) * minor + (j + 1) % minor;
			const uint32_t d = i * minor + (j + 1) % minor;
			m.triangles.insert(m.triangles.end(), {a, b, c, a, c, d});
		}
	}
	return m;
}

lge_vhacd_params DefaultParams(uint32_t resolution, bool async) {
	lge_vhacd_params p = {};
	p.minimumVolumePercentErrorAllowed = 1.0;
	p.maxConvexHulls = 32;
	p.resolution = resolution;
	p.maxRecursionDepth = 10;
	p.maxNumVerticesPerCH = 32;
	p.minEdgeLength = 2;
	p.fillMode = LGE_VHACD_FILL_FLOOD;
	p.shrinkWrap = 1;
	p.asyncACD = async ? 1 : 0;
	p.findBestPlane = 0;
	return p;
}

// Validates hull data (indices in range, finite coordinates) and sums it up.
Summary Collect(void* h, int code) {
	Summary s;
	s.code = code;
	if (code != LGE_VHACD_OK) {
		CHECK(lge_vhacd_hull_count(h) == 0);
		return s;
	}
	s.hulls = lge_vhacd_hull_count(h);
	for (uint32_t i = 0; i < s.hulls; ++i) {
		const double* pts = nullptr;
		const uint32_t* tris = nullptr;
		uint32_t nPts = 0, nTris = 0;
		double volume = -1.0;
		CHECK(lge_vhacd_get_hull(h, i, &pts, &nPts, &tris, &nTris, &volume) == LGE_VHACD_OK);
		CHECK(pts != nullptr && tris != nullptr);
		CHECK(nPts >= 4 && nTris >= 4);
		CHECK(volume >= 0.0); // V-HACD can emit flat (zero volume) hulls
		for (uint32_t k = 0; k < nPts * 3; ++k) {
			CHECK(std::isfinite(pts[k]));
		}
		for (uint32_t k = 0; k < nTris * 3; ++k) {
			CHECK(tris[k] < nPts);
		}
		s.pointTotal += nPts;
		s.triangleTotal += nTris;
	}
	return s;
}

Summary Decompose(const Mesh& mesh, const lge_vhacd_params& p) {
	void* h = lge_vhacd_create();
	CHECK(h != nullptr);
	const int code = lge_vhacd_compute(h, mesh.points.data(), (uint32_t)(mesh.points.size() / 3), mesh.triangles.data(),
		(uint32_t)(mesh.triangles.size() / 3), &p);
	const Summary s = Collect(h, code);
	lge_vhacd_destroy(h);
	return s;
}

void TestAbi() {
	CHECK(sizeof(lge_vhacd_params) == 40);
	CHECK(lge_vhacd_abi_version() == 1);
	std::puts("abi ok");
}

void TestBox() {
	const Mesh box = MakeBox(0.5f, 0.3f, 0.2f);
	for (bool async : {false, true}) {
		const Summary s = Decompose(box, DefaultParams(100000, async));
		std::printf("box async=%d: code=%d hulls=%u\n", async, s.code, s.hulls);
		CHECK(s.code == LGE_VHACD_OK);
		CHECK(s.hulls == 1);
	}
}

void TestConcave() {
	for (bool async : {false, true}) {
		const Summary l = Decompose(MakeLPrism(), DefaultParams(100000, async));
		std::printf("L-prism async=%d: code=%d hulls=%u\n", async, l.code, l.hulls);
		CHECK(l.code == LGE_VHACD_OK);
		CHECK(l.hulls >= 2);

		const Summary t = Decompose(MakeTorus(32, 16, 2.0f, 0.5f), DefaultParams(100000, async));
		std::printf("torus async=%d: code=%d hulls=%u points=%llu\n", async, t.code, t.hulls, (unsigned long long)t.pointTotal);
		CHECK(t.code == LGE_VHACD_OK);
		CHECK(t.hulls >= 2);
	}
}

void TestConcurrent() {
	const Mesh torus = MakeTorus(32, 16, 2.0f, 0.5f);
	for (bool async : {false, true}) {
		const lge_vhacd_params p = DefaultParams(100000, async);
		const Summary reference = Decompose(torus, p);
		CHECK(reference.code == LGE_VHACD_OK);
		const Summary again = Decompose(torus, p);
		const bool deterministic = (again == reference);
		std::printf("torus async=%d reference: hulls=%u points=%llu triangles=%llu, repeat identical=%d\n", async, reference.hulls,
			(unsigned long long)reference.pointTotal, (unsigned long long)reference.triangleTotal, deterministic);

		constexpr int kThreads = 8;
		std::vector<Summary> results(kThreads);
		std::vector<std::thread> threads;
		for (int t = 0; t < kThreads; ++t) {
			threads.emplace_back([&, t] {
				// Two rounds per thread so handles are created and destroyed while the others run.
				for (int round = 0; round < 2; ++round) {
					results[t] = Decompose(torus, p);
				}
			});
		}
		for (auto& th : threads) {
			th.join();
		}
		for (int t = 0; t < kThreads; ++t) {
			CHECK(results[t].code == LGE_VHACD_OK);
			if (deterministic) {
				CHECK(results[t] == reference);
			} else {
				// The result may depend on task scheduling; the hull count must still stay close.
				CHECK(results[t].hulls >= 2);
				CHECK(results[t].hulls + 2 >= reference.hulls && reference.hulls + 2 >= results[t].hulls);
			}
		}
		std::printf("8 concurrent handles async=%d match single run\n", async);
	}
}

void TestCancel() {
	const Mesh torus = MakeTorus(48, 24, 2.0f, 0.5f);

	// Canceled before compute.
	{
		void* h = lge_vhacd_create();
		lge_vhacd_cancel(h);
		const lge_vhacd_params p = DefaultParams(100000, false);
		const int code = lge_vhacd_compute(h, torus.points.data(), (uint32_t)(torus.points.size() / 3), torus.triangles.data(),
			(uint32_t)(torus.triangles.size() / 3), &p);
		CHECK(code == LGE_VHACD_ERR_CANCELED);
		CHECK(lge_vhacd_hull_count(h) == 0);
		lge_vhacd_destroy(h);
	}

	// Canceled while running, for both synchronous and asynchronous decomposition.
	for (bool async : {false, true}) {
		void* h = lge_vhacd_create();
		lge_vhacd_params p = DefaultParams(4000000, async);
		p.maxConvexHulls = 64;
		std::atomic<int> code{12345};
		const auto start = std::chrono::steady_clock::now();
		std::thread worker([&] {
			code = lge_vhacd_compute(h, torus.points.data(), (uint32_t)(torus.points.size() / 3), torus.triangles.data(),
				(uint32_t)(torus.triangles.size() / 3), &p);
		});
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		lge_vhacd_cancel(h);
		worker.join();
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		std::printf("cancel while running async=%d: code=%d after %.0f ms\n", async, code.load(), ms);
		CHECK(code == LGE_VHACD_ERR_CANCELED);
		CHECK(lge_vhacd_hull_count(h) == 0);
		lge_vhacd_destroy(h);
	}
}

void TestInvalidArguments() {
	const Mesh box = MakeBox(1, 1, 1);
	const lge_vhacd_params p = DefaultParams(10000, false);
	const uint32_t nPts = (uint32_t)(box.points.size() / 3);
	const uint32_t nTris = (uint32_t)(box.triangles.size() / 3);

	CHECK(lge_vhacd_compute(nullptr, box.points.data(), nPts, box.triangles.data(), nTris, &p) == LGE_VHACD_ERR_INVALID_ARG);
	void* h = lge_vhacd_create();
	CHECK(lge_vhacd_compute(h, nullptr, nPts, box.triangles.data(), nTris, &p) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(lge_vhacd_compute(h, box.points.data(), 0, box.triangles.data(), nTris, &p) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(lge_vhacd_compute(h, box.points.data(), nPts, box.triangles.data(), 0, &p) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(lge_vhacd_compute(h, box.points.data(), nPts, box.triangles.data(), nTris, nullptr) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(lge_vhacd_compute(h, box.points.data(), nPts - 1, box.triangles.data(), nTris, &p) == LGE_VHACD_ERR_INVALID_ARG); // index out of range
	lge_vhacd_params bad = p;
	bad.fillMode = 7;
	CHECK(lge_vhacd_compute(h, box.points.data(), nPts, box.triangles.data(), nTris, &bad) == LGE_VHACD_ERR_INVALID_ARG);

	const double* pts;
	const uint32_t* tris;
	uint32_t a, b;
	CHECK(lge_vhacd_hull_count(h) == 0);
	CHECK(lge_vhacd_get_hull(h, 0, &pts, &a, &tris, &b, nullptr) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(lge_vhacd_get_hull(nullptr, 0, &pts, &a, &tris, &b, nullptr) == LGE_VHACD_ERR_INVALID_ARG);

	// The handle stays usable after rejected calls, and recomputing replaces the old hulls.
	CHECK(lge_vhacd_compute(h, box.points.data(), nPts, box.triangles.data(), nTris, &p) == LGE_VHACD_OK);
	CHECK(lge_vhacd_hull_count(h) == 1);
	CHECK(lge_vhacd_compute(h, box.points.data(), nPts, box.triangles.data(), nTris, &p) == LGE_VHACD_OK);
	CHECK(lge_vhacd_hull_count(h) == 1);
	CHECK(lge_vhacd_get_hull(h, 1, &pts, &a, &tris, &b, nullptr) == LGE_VHACD_ERR_INVALID_ARG);
	lge_vhacd_destroy(h);

	// Destroy without compute, and with null.
	lge_vhacd_destroy(lge_vhacd_create());
	lge_vhacd_destroy(nullptr);
	lge_vhacd_cancel(nullptr);
	CHECK(lge_vhacd_hull_count(nullptr) == 0);
	std::puts("argument checks ok");
}

double ConvexityRatio(const Mesh& m) {
	double meshVolume = -1.0, hullVolume = -1.0;
	const int code = vhacd_convexity(m.points.data(), static_cast<uint32_t>(m.points.size() / 3), m.triangles.data(),
		static_cast<uint32_t>(m.triangles.size() / 3), &meshVolume, &hullVolume);
	CHECK(code == LGE_VHACD_OK);
	CHECK(meshVolume > 0.0 && hullVolume > 0.0);
	return meshVolume / hullVolume;
}

void TestConvexity() {
	// Box 2x4x6: both volumes are exact, the mesh is its own hull.
	const Mesh box = MakeBox(1.0f, 2.0f, 3.0f);
	double meshVolume = 0.0, hullVolume = 0.0;
	CHECK(vhacd_convexity(box.points.data(), 8, box.triangles.data(), 12, &meshVolume, &hullVolume) == LGE_VHACD_OK);
	CHECK(std::fabs(meshVolume - 48.0) < 1e-6);
	CHECK(std::fabs(hullVolume - 48.0) < 1e-6);

	// Winding does not matter: the volume is an absolute value.
	Mesh flipped = box;
	for (size_t i = 0; i < flipped.triangles.size(); i += 3) {
		std::swap(flipped.triangles[i + 1], flipped.triangles[i + 2]);
	}
	CHECK(std::fabs(ConvexityRatio(flipped) - 1.0) < 1e-9);

	// L prism: area 3 against a hull area of 3.5.
	CHECK(std::fabs(ConvexityRatio(MakeLPrism()) - 3.0 / 3.5) < 1e-6);

	// Torus: far from convex.
	CHECK(ConvexityRatio(MakeTorus(32, 16, 1.0f, 0.25f)) < 0.75);

	// Argument checks.
	const uint32_t nPts = 8, nTris = 12;
	CHECK(vhacd_convexity(nullptr, nPts, box.triangles.data(), nTris, &meshVolume, &hullVolume) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(vhacd_convexity(box.points.data(), nPts, nullptr, nTris, &meshVolume, &hullVolume) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(vhacd_convexity(box.points.data(), nPts, box.triangles.data(), nTris, nullptr, &hullVolume) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(vhacd_convexity(box.points.data(), nPts, box.triangles.data(), nTris, &meshVolume, nullptr) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(vhacd_convexity(box.points.data(), 3, box.triangles.data(), nTris, &meshVolume, &hullVolume) == LGE_VHACD_ERR_INVALID_ARG);
	CHECK(vhacd_convexity(box.points.data(), nPts, box.triangles.data(), 3, &meshVolume, &hullVolume) == LGE_VHACD_ERR_INVALID_ARG);
	Mesh outOfRange = box;
	outOfRange.triangles[5] = nPts;
	CHECK(vhacd_convexity(outOfRange.points.data(), nPts, outOfRange.triangles.data(), nTris, &meshVolume, &hullVolume) ==
		LGE_VHACD_ERR_INVALID_ARG);

	// Coplanar points have no 3D hull.
	Mesh flat = box;
	for (size_t i = 2; i < flat.points.size(); i += 3) {
		flat.points[i] = 0.0f;
	}
	const int flatCode = vhacd_convexity(flat.points.data(), nPts, flat.triangles.data(), nTris, &meshVolume, &hullVolume);
	CHECK(flatCode == LGE_VHACD_ERR_COMPUTE_FAILED);
	std::puts("convexity ok");
}

} // namespace

int main() {
	TestAbi();
	TestInvalidArguments();
	TestBox();
	TestConcave();
	TestConcurrent();
	TestCancel();
	TestConvexity();
	std::puts("all tests passed");
	return 0;
}
