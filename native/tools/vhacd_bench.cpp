// Benchmark of the lge_vhacd shim (V-HACD 4.x) with an optional comparison against the old V-HACD 2.3
// library (com.unity.robotics.vhacd, liblibvhacd.so) that is loaded with dlopen.
//
// vhacd_bench [options] mesh.obj|mesh.stl ...
//   --resolution N        voxel resolution (4.x default here: 100000; legacy: 50000, see --legacy-resolution)
//   --async 0|1           4.x asyncACD (V-HACD spawns its own 8 worker threads per call)
//   --max-hulls N         maxConvexHulls (32)
//   --max-verts N         maxNumVerticesPerCH (32)
//   --error X             minimumVolumePercentErrorAllowed (1.0)
//   --depth N             maxRecursionDepth (10)
//   --min-edge N          minEdgeLength (2)
//   --fill 0|1|2          fillMode: 0 flood, 1 surface, 2 raycast (0)
//   --shrinkwrap 0|1      (1)
//   --threads N           decompose N files concurrently (1)
//   --min-verts N         skip meshes with fewer vertices (0; CLOiSim skips < 255)
//   --repeat N            run the whole file list N times, report the best wall time (1)
//   --legacy PATH         use the V-HACD 2.3 library at PATH instead, with CLOiSim's former parameters
//   --legacy-resolution N resolution for --legacy (50000)
//   --quiet               only print the summary line
// volRatio = sum of hull volumes / volume of the input mesh (1.0 = tight, larger = looser, overlaps count twice).
// OBJ (polygons are fan triangulated) and binary/ASCII STL are supported, DAE is not.
#include "lge_vhacd.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#	include <dlfcn.h>
#endif

namespace {

struct Mesh {
	std::string path;
	std::vector<float> points;
	std::vector<uint32_t> triangles;
	double volume = 0.0; // |signed volume| of the input, to judge how tight the hulls are
};

double MeshVolume(const Mesh& m) {
	double sum = 0.0;
	for (size_t i = 0; i + 2 < m.triangles.size(); i += 3) {
		const float* a = &m.points[m.triangles[i] * 3];
		const float* b = &m.points[m.triangles[i + 1] * 3];
		const float* c = &m.points[m.triangles[i + 2] * 3];
		sum += (double)a[0] * ((double)b[1] * c[2] - (double)b[2] * c[1]) - (double)a[1] * ((double)b[0] * c[2] - (double)b[2] * c[0]) +
			(double)a[2] * ((double)b[0] * c[1] - (double)b[1] * c[0]);
	}
	return std::fabs(sum) / 6.0;
}

std::string Lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

bool LoadObj(const std::string& path, Mesh& m) {
	std::ifstream in(path);
	if (!in) {
		return false;
	}
	std::string line;
	while (std::getline(in, line)) {
		if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
			float x, y, z;
			if (std::sscanf(line.c_str() + 2, "%f %f %f", &x, &y, &z) == 3) {
				m.points.insert(m.points.end(), {x, y, z});
			}
		} else if (line.size() > 2 && line[0] == 'f' && line[1] == ' ') {
			std::istringstream ss(line.substr(2));
			std::string tok;
			std::vector<uint32_t> face;
			const int64_t count = (int64_t)(m.points.size() / 3);
			while (ss >> tok) {
				const long idx = std::strtol(tok.c_str(), nullptr, 10); // "v", "v/vt", "v//vn", "v/vt/vn"
				if (idx == 0) {
					continue;
				}
				const int64_t resolved = idx > 0 ? idx - 1 : count + idx;
				if (resolved < 0 || resolved >= count) {
					return false;
				}
				face.push_back((uint32_t)resolved);
			}
			for (size_t i = 1; i + 1 < face.size(); ++i) {
				m.triangles.insert(m.triangles.end(), {face[0], face[i], face[i + 1]});
			}
		}
	}
	return !m.points.empty() && !m.triangles.empty();
}

// STL stores every triangle with its own vertices; weld identical ones like a mesh importer would.
struct VertexWelder {
	std::map<std::array<float, 3>, uint32_t> table;
	Mesh* mesh;
	explicit VertexWelder(Mesh* m) : mesh(m) {}
	uint32_t Add(float x, float y, float z) {
		const std::array<float, 3> key = {x, y, z};
		auto it = table.find(key);
		if (it != table.end()) {
			return it->second;
		}
		const uint32_t index = (uint32_t)(mesh->points.size() / 3);
		mesh->points.insert(mesh->points.end(), {x, y, z});
		table.emplace(key, index);
		return index;
	}
};

bool LoadStl(const std::string& path, Mesh& m) {
	std::ifstream in(path, std::ios::binary);
	if (!in) {
		return false;
	}
	std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	VertexWelder welder(&m);

	bool binary = false;
	uint32_t n = 0;
	if (data.size() >= 84) {
		std::memcpy(&n, data.data() + 80, 4);
		binary = (size_t)84 + (size_t)n * 50 == data.size();
	}
	if (binary) {
		const char* p = data.data() + 84;
		for (uint32_t i = 0; i < n; ++i, p += 50) {
			float v[12];
			std::memcpy(v, p, 48); // normal + 3 vertices
			const uint32_t a = welder.Add(v[3], v[4], v[5]);
			const uint32_t b = welder.Add(v[6], v[7], v[8]);
			const uint32_t c = welder.Add(v[9], v[10], v[11]);
			m.triangles.insert(m.triangles.end(), {a, b, c});
		}
	} else {
		std::istringstream ss(std::string(data.begin(), data.end()));
		std::string tok;
		std::vector<uint32_t> tri;
		while (ss >> tok) {
			if (tok == "vertex") {
				float x, y, z;
				if (!(ss >> x >> y >> z)) {
					return false;
				}
				tri.push_back(welder.Add(x, y, z));
				if (tri.size() == 3) {
					m.triangles.insert(m.triangles.end(), tri.begin(), tri.end());
					tri.clear();
				}
			}
		}
	}
	return !m.points.empty() && !m.triangles.empty();
}

bool LoadMesh(const std::string& path, Mesh& m) {
	m.path = path;
	const size_t dot = path.find_last_of('.');
	const std::string ext = dot == std::string::npos ? "" : Lower(path.substr(dot));
	if (ext == ".obj") {
		return LoadObj(path, m);
	}
	if (ext == ".stl") {
		return LoadStl(path, m);
	}
	return false;
}

// ---- Old V-HACD 2.3 (com.unity.robotics.vhacd) -------------------------------------------------------------------

// Native layout of VHACD::IVHACD::Parameters in V-HACD 2.3 (matches MeshProcess.VHACD.Parameters in CLOiSim).
struct LegacyParameters {
	double m_concavity;
	double m_alpha;
	double m_beta;
	double m_minVolumePerCH;
	void* m_callback;
	void* m_logger;
	uint32_t m_resolution;
	uint32_t m_maxNumVerticesPerCH;
	uint32_t m_planeDownsampling;
	uint32_t m_convexhullDownsampling;
	uint32_t m_pca;
	uint32_t m_mode;
	uint32_t m_convexhullApproximation;
	uint32_t m_oclAcceleration;
	uint32_t m_maxConvexHulls;
	bool m_projectHullVertices;
};

struct LegacyConvexHull {
	double* m_points;
	uint32_t* m_triangles;
	uint32_t m_nPoints;
	uint32_t m_nTriangles;
	double m_volume;
	double m_center[3];
};

struct LegacyApi {
	void* lib = nullptr;
	void* (*create)() = nullptr;
	void (*destroy)(void*) = nullptr;
	bool (*computeFloat)(void*, const float*, uint32_t, const uint32_t*, uint32_t, const LegacyParameters*) = nullptr;
	uint32_t (*hullCount)(void*) = nullptr;
	void (*getHull)(void*, uint32_t, LegacyConvexHull*) = nullptr;
};

bool LoadLegacy(const char* path, LegacyApi& api) {
#if defined(_WIN32)
	(void)path;
	(void)api;
	std::fprintf(stderr, "--legacy is only supported on Linux\n");
	return false;
#else
	api.lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	if (api.lib == nullptr) {
		std::fprintf(stderr, "dlopen(%s): %s\n", path, dlerror());
		return false;
	}
	api.create = (void* (*)())dlsym(api.lib, "CreateVHACD");
	api.destroy = (void (*)(void*))dlsym(api.lib, "DestroyVHACD");
	api.computeFloat = (bool (*)(void*, const float*, uint32_t, const uint32_t*, uint32_t, const LegacyParameters*))dlsym(api.lib, "ComputeFloat");
	api.hullCount = (uint32_t (*)(void*))dlsym(api.lib, "GetNConvexHulls");
	api.getHull = (void (*)(void*, uint32_t, LegacyConvexHull*))dlsym(api.lib, "GetConvexHull");
	if (!api.create || !api.destroy || !api.computeFloat || !api.hullCount || !api.getHull) {
		std::fprintf(stderr, "%s does not export the V-HACD 2.3 C API\n", path);
		return false;
	}
	return true;
#endif
}

// ---- Benchmark ---------------------------------------------------------------------------------------------------

struct Options {
	lge_vhacd_params params = {};
	uint32_t legacyResolution = 50000;
	int threads = 1;
	int repeat = 1;
	uint32_t minVerts = 0;
	bool quiet = false;
	const char* legacyPath = nullptr;
};

struct Result {
	double ms = 0.0;
	uint32_t hulls = 0;
	uint64_t hullVerts = 0;
	double hullVolume = 0.0; // sum over the hulls; overlapping hulls count twice
	int code = 0;
};

Result RunNew(const Mesh& m, const Options& o) {
	Result r;
	void* h = lge_vhacd_create();
	const auto t0 = std::chrono::steady_clock::now();
	r.code = lge_vhacd_compute(h, m.points.data(), (uint32_t)(m.points.size() / 3), m.triangles.data(), (uint32_t)(m.triangles.size() / 3), &o.params);
	r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	if (r.code == 0) {
		r.hulls = lge_vhacd_hull_count(h);
		for (uint32_t i = 0; i < r.hulls; ++i) {
			const double* pts;
			const uint32_t* tris;
			uint32_t np, nt;
			double volume = 0.0;
			if (lge_vhacd_get_hull(h, i, &pts, &np, &tris, &nt, &volume) == 0) {
				r.hullVerts += np;
				r.hullVolume += volume;
			}
		}
	}
	lge_vhacd_destroy(h);
	return r;
}

Result RunLegacy(const LegacyApi& api, const Mesh& m, const Options& o) {
	Result r;
	// CLOiSim's former parameters (Assets/Scripts/Tools/Mesh/VHACD.cs before the 4.x migration).
	LegacyParameters p = {};
	p.m_resolution = o.legacyResolution;
	p.m_concavity = 0.05;
	p.m_planeDownsampling = 8;
	p.m_convexhullDownsampling = 8;
	p.m_alpha = 0.05;
	p.m_beta = 0.05;
	p.m_pca = 0;
	p.m_mode = 0;
	p.m_maxNumVerticesPerCH = 32;
	p.m_minVolumePerCH = 0.003;
	p.m_convexhullApproximation = 1;
	p.m_oclAcceleration = 1;
	p.m_maxConvexHulls = 32;
	p.m_projectHullVertices = true;

	void* h = api.create();
	const auto t0 = std::chrono::steady_clock::now();
	const bool ok = api.computeFloat(h, m.points.data(), (uint32_t)(m.points.size() / 3), m.triangles.data(), (uint32_t)(m.triangles.size() / 3), &p);
	r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	r.code = ok ? 0 : -2;
	r.hulls = api.hullCount(h);
	for (uint32_t i = 0; i < r.hulls; ++i) {
		LegacyConvexHull ch = {};
		api.getHull(h, i, &ch);
		r.hullVerts += ch.m_nPoints;
		r.hullVolume += ch.m_volume;
	}
	api.destroy(h);
	return r;
}

} // namespace

int main(int argc, char** argv) {
	Options o;
	o.params.minimumVolumePercentErrorAllowed = 1.0;
	o.params.maxConvexHulls = 32;
	o.params.resolution = 100000;
	o.params.maxRecursionDepth = 10;
	o.params.maxNumVerticesPerCH = 32;
	o.params.minEdgeLength = 2;
	o.params.fillMode = LGE_VHACD_FILL_FLOOD;
	o.params.shrinkWrap = 1;
	o.params.asyncACD = 1;
	o.params.findBestPlane = 0;

	std::vector<std::string> files;
	for (int i = 1; i < argc; ++i) {
		const std::string a = argv[i];
		auto next = [&]() -> const char* {
			if (i + 1 >= argc) {
				std::fprintf(stderr, "missing value for %s\n", a.c_str());
				std::exit(2);
			}
			return argv[++i];
		};
		if (a == "--resolution") o.params.resolution = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--async") o.params.asyncACD = (uint8_t)std::atoi(next());
		else if (a == "--max-hulls") o.params.maxConvexHulls = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--max-verts") o.params.maxNumVerticesPerCH = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--error") o.params.minimumVolumePercentErrorAllowed = std::atof(next());
		else if (a == "--depth") o.params.maxRecursionDepth = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--min-edge") o.params.minEdgeLength = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--fill") o.params.fillMode = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--shrinkwrap") o.params.shrinkWrap = (uint8_t)std::atoi(next());
		else if (a == "--threads") o.threads = std::max(1, std::atoi(next()));
		else if (a == "--repeat") o.repeat = std::max(1, std::atoi(next()));
		else if (a == "--min-verts") o.minVerts = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--legacy") o.legacyPath = next();
		else if (a == "--legacy-resolution") o.legacyResolution = (uint32_t)std::strtoul(next(), nullptr, 10);
		else if (a == "--quiet") o.quiet = true;
		else if (a.rfind("--", 0) == 0) {
			std::fprintf(stderr, "unknown option %s\n", a.c_str());
			return 2;
		} else files.push_back(a);
	}
	if (files.empty()) {
		std::fprintf(stderr, "usage: vhacd_bench [options] mesh.obj|mesh.stl ... (see the header of tools/vhacd_bench.cpp)\n");
		return 2;
	}

	LegacyApi legacy;
	if (o.legacyPath != nullptr && !LoadLegacy(o.legacyPath, legacy)) {
		return 1;
	}

	std::vector<Mesh> meshes;
	for (const std::string& f : files) {
		Mesh m;
		if (!LoadMesh(f, m)) {
			std::fprintf(stderr, "skip %s (cannot load; only OBJ and STL are supported)\n", f.c_str());
			continue;
		}
		if (m.points.size() / 3 < o.minVerts) {
			if (!o.quiet) {
				std::fprintf(stderr, "skip %s (%zu vertices < %u)\n", f.c_str(), m.points.size() / 3, o.minVerts);
			}
			continue;
		}
		m.volume = MeshVolume(m);
		meshes.push_back(std::move(m));
	}
	if (meshes.empty()) {
		std::fprintf(stderr, "no meshes\n");
		return 1;
	}

	const bool useLegacy = o.legacyPath != nullptr;
	double bestWall = 1e300;
	std::vector<Result> bestResults;
	for (int rep = 0; rep < o.repeat; ++rep) {
		std::vector<Result> results(meshes.size());
		std::atomic<size_t> cursor{0};
		const auto t0 = std::chrono::steady_clock::now();
		std::vector<std::thread> workers;
		for (int t = 0; t < o.threads; ++t) {
			workers.emplace_back([&] {
				for (;;) {
					const size_t i = cursor.fetch_add(1);
					if (i >= meshes.size()) {
						return;
					}
					results[i] = useLegacy ? RunLegacy(legacy, meshes[i], o) : RunNew(meshes[i], o);
				}
			});
		}
		for (auto& w : workers) {
			w.join();
		}
		const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		if (wall < bestWall) {
			bestWall = wall;
			bestResults = results;
		}
	}

	double sumMs = 0.0;
	uint64_t sumHulls = 0, sumVerts = 0;
	int failures = 0;
	double ratioSum = 0.0;
	int ratioCount = 0;
	for (size_t i = 0; i < meshes.size(); ++i) {
		const Result& r = bestResults[i];
		const double ratio = meshes[i].volume > 1e-12 ? r.hullVolume / meshes[i].volume : 0.0;
		if (r.code == 0 && ratio > 0.0) {
			ratioSum += ratio;
			++ratioCount;
		}
		sumMs += r.ms;
		sumHulls += r.hulls;
		sumVerts += r.hullVerts;
		failures += r.code != 0;
		if (!o.quiet) {
			std::printf("%-60s verts=%-7zu tris=%-7zu %9.1f ms  hulls=%-3u hullVerts=%-5llu volRatio=%.2f%s\n", meshes[i].path.c_str(), meshes[i].points.size() / 3,
				meshes[i].triangles.size() / 3, r.ms, r.hulls, (unsigned long long)r.hullVerts, ratio, r.code != 0 ? "  FAILED" : "");
		}
	}
	std::printf("SUMMARY impl=%s resolution=%u async=%d threads=%d files=%zu wall_ms=%.0f sum_ms=%.0f hulls=%llu hullVerts=%llu meanVolRatio=%.2f failures=%d\n",
		useLegacy ? "v-hacd-2.3" : "v-hacd-4.1", useLegacy ? o.legacyResolution : o.params.resolution, (int)o.params.asyncACD, o.threads, meshes.size(), bestWall,
		sumMs, (unsigned long long)sumHulls, (unsigned long long)sumVerts, ratioCount ? ratioSum / ratioCount : 0.0, failures);
	return failures == 0 ? 0 : 1;
}
