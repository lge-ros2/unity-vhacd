# unity-vhacd

Convex decomposition for Unity with [V-HACD 4.1](https://github.com/kmammou/v-hacd), packaged as a UPM package. A small C library (`lge_vhacd`) wraps the header-only V-HACD behind a flat C ABI; the C# package calls it through P/Invoke and does not touch `UnityEngine.Mesh`, so it can run on any thread. It is used by [CLOiSim](https://github.com/lge-ros2/cloisim) to build collision hulls of dynamic models.

[![C++17](https://img.shields.io/badge/C++-17-blue.svg?style=flat&logo=cplusplus)](https://isocpp.org/) [![C#](https://img.shields.io/badge/C%23-Unity%20package-239120.svg?style=flat&logo=csharp)](https://learn.microsoft.com/dotnet/csharp/) [![CMake](https://img.shields.io/badge/CMake-3.10+-064F8C.svg?style=flat&logo=cmake)](https://cmake.org/) [![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20Windows-lightgrey.svg?style=flat)](#install) [![License](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

## Layout

| Path | Contents |
|---|---|
| `native/include/lge_vhacd.h` | C ABI (ABI version 1) |
| `native/src/lge_vhacd.cpp` | Shim around `VHACD::CreateVHACD()` (synchronous API) |
| `native/third_party/v-hacd/` | `VHACD.h` pinned to tag `v4.1.0`, its `LICENSE` and `VERSION` |
| `native/tests/decompose_test.cpp` | ctest: hull counts, 8 concurrent handles, cancel, argument checks |
| `native/tools/vhacd_bench.cpp` | OBJ/STL benchmark, optionally against the old V-HACD 2.3 library |
| `native/scripts/` | `sync-vhacd.sh` (re-download the pinned header), `install-local.sh` |
| `packages/com.lge-ros2.vhacd/` | UPM package: `Vhacd.Decompose`, `VhacdCache`, `.meta` templates |

Output libraries: `liblge_vhacd.so` (Linux x86_64), `lge_vhacd.dll` (Windows x86_64). The name differs from `libvhacd` on purpose so that it can coexist with `com.unity.robotics.vhacd` during a migration. Only `lge_vhacd_*` symbols are exported; libstdc++ and libgcc are linked statically on Linux.

## Install

Unity 6000.6 or newer, Linux / Windows x86_64 editor and Standalone player.

Add to `Packages/manifest.json`:

```json
"com.lge-ros2.vhacd": "https://github.com/lge-ros2/unity-vhacd.git?path=/packages/com.lge-ros2.vhacd#upm/v0.1.0"
```

The prebuilt libraries are not committed to `main`. A `v*` tag makes CI build them and add them (with their `.meta` files from `packages/com.lge-ros2.vhacd/Plugins~/meta-templates/`) to a commit tagged `upm/v*`, which is what the URL above points to.

## Usage

```csharp
using Lge.Vhacd;

var p = VhacdParameters.Default;
HullData[] hulls = Vhacd.Decompose(vertices, triangles, p);   // thread safe, empty array on failure

var cache = new VhacdCache(cacheDirectory);
var key = VhacdCache.ComputeKey(vertices, triangles, p);
if (!cache.TryLoad(key, out hulls)) {
	hulls = Vhacd.Decompose(vertices, triangles, p);
	cache.Store(key, hulls);
}
```

Different decompositions can run in parallel. With `asyncACD` on, V-HACD starts 8 worker threads per call, so more than a few parallel calls oversubscribe the CPU.

## Build native library

```bash
cmake -S native -B build -DBUILD_TESTS=ON -DBUILD_TOOLS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

`-DENABLE_ASAN=ON` builds the library and tests with AddressSanitizer and UBSan (Linux).

On Windows (Visual Studio 2022, static CRT):

```bat
cmake -S native -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

### Local development with a `file:` reference

```bash
native/scripts/install-local.sh
```

builds Release and copies `liblge_vhacd.so` (plus its `.meta` from `Plugins~/meta-templates/` when present) into `packages/com.lge-ros2.vhacd/Runtime/Plugins/linux/x86_64/`. These files are ignored by git. Point the project at the package folder:

```json
"com.lge-ros2.vhacd": "file:../../unity-vhacd/packages/com.lge-ros2.vhacd"
```

Restart the editor after replacing the library: Unity keeps a loaded native plugin mapped.

### Benchmark

```bash
build/vhacd_bench --resolution 100000 --async 1 --threads 2 --min-verts 255 mesh1.stl mesh2.obj
build/vhacd_bench --legacy path/to/liblibvhacd.so --threads 2 --min-verts 255 mesh1.stl mesh2.obj   # V-HACD 2.3, CLOiSim's former parameters
```

Prints time, hull count and hull vertex count per file and a `SUMMARY` line (wall time of the whole list with `--threads N` files in flight). OBJ and STL only.

### Updating V-HACD

`native/scripts/sync-vhacd.sh [tag]` downloads `VHACD.h` and `LICENSE` of a tag. After a version change update `native/third_party/v-hacd/VERSION`, re-read the header for embedded third-party blocks, and update `THIRD_PARTY_NOTICES.md`. The version is part of the cache key of `VhacdCache`.

## License

MIT. V-HACD is BSD-3-Clause. Third-party notices: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
