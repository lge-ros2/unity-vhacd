# V-HACD 4.1 for Unity

Approximate convex decomposition for Unity, built on [V-HACD 4.1](https://github.com/kmammou/v-hacd) (BSD-3-Clause).
The native library is wrapped behind a small C ABI (`lge_vhacd`), so the managed API is independent of the V-HACD headers.

- Thread-safe: every `Vhacd.Decompose` call owns its own native handle, and nothing touches `UnityEngine.Mesh`, so it can run in `Task.Run`.
- Never throws: invalid input, cancellation, native errors or a missing native library produce an empty result (and a warning).
- Content-addressed on-disk cache (`VhacdCache`) that skips the decomposition when the same mesh and parameters were seen before.

## Requirements

- Unity 6000.6 or newer
- Linux x86_64 or Windows x86_64 (Editor and Standalone)

## Installation

Add one line to `Packages/manifest.json`:

```json
"com.lge-ros2.vhacd": "https://github.com/lge-ros2/unity-vhacd.git?path=/packages/com.lge-ros2.vhacd#upm/v0.1.0"
```

Use an `upm/v*` tag: only those commits carry the native libraries (`main` has sources only).

### Local development install

On a checkout of the repository, build the native library and install it into the package:

```bash
native/scripts/install-local.sh
```

then reference the package with a `file:` dependency, e.g.
`"com.lge-ros2.vhacd": "file:../../unity-vhacd/packages/com.lge-ros2.vhacd"`.

### Expected plugin layout

Unity needs `.meta` files next to the native binaries, and a git-based package is immutable, so the release job and
`install-local.sh` assemble the layout from `Plugins~/meta-templates/` (a `~` folder is ignored by Unity):

```
Plugins~/meta-templates/
  folders/Plugins.meta, folders/Plugins/linux.meta, folders/Plugins/linux/x86_64.meta,
  folders/Plugins/windows.meta, folders/Plugins/windows/x86_64.meta
  liblge_vhacd.so.meta
  lge_vhacd.dll.meta
```

1. Copy the `folders/*` tree into `Runtime/` (creates `Runtime/Plugins.meta`, `Runtime/Plugins/linux.meta`, ...).
   The directories `Runtime/Plugins/{linux,windows}/x86_64/` must exist next to those metas; create them if needed.
2. Copy `liblge_vhacd.so` and `liblge_vhacd.so.meta` into `Runtime/Plugins/linux/x86_64/`.
3. Copy `lge_vhacd.dll` and `lge_vhacd.dll.meta` into `Runtime/Plugins/windows/x86_64/`.

```bash
P=packages/com.lge-ros2.vhacd
mkdir -p $P/Runtime/Plugins/linux/x86_64 $P/Runtime/Plugins/windows/x86_64
cp -r $P/Plugins~/meta-templates/folders/* $P/Runtime/
cp liblge_vhacd.so $P/Plugins~/meta-templates/liblge_vhacd.so.meta $P/Runtime/Plugins/linux/x86_64/
cp lge_vhacd.dll   $P/Plugins~/meta-templates/lge_vhacd.dll.meta   $P/Runtime/Plugins/windows/x86_64/
```

The GUIDs in the templates are fixed, so the plugin references stay stable between releases.

## Usage

```csharp
using System.Threading;
using System.Threading.Tasks;
using Lge.Vhacd;
using UnityEngine;

var vertices = mesh.vertices;   // on the main thread
var triangles = mesh.triangles;

var parameters = VhacdParameters.Default;
var cache = new VhacdCache(cacheDirectory);   // directory chosen by the caller
cache.TrimInBackground();                     // optional: enforce the size limit once at startup

HullData[] hulls = await Task.Run(() =>
{
    var key = VhacdCache.ComputeKey(vertices, triangles, parameters);
    if (cache.TryLoad(key, out var cached))
    {
        return cached;
    }

    var result = Vhacd.Decompose(vertices, triangles, parameters, cancellationToken);
    cache.Store(key, result);   // empty results (failures, cancellation) are not stored
    return result;
});

// back on the main thread
foreach (var hull in hulls)
{
    var hullMesh = new Mesh { vertices = hull.Vertices, triangles = hull.Triangles };
    var collider = gameObject.AddComponent<MeshCollider>();
    collider.sharedMesh = hullMesh;
    collider.convex = true;
}
```

`HullData.Vertices` / `Triangles` are in the same coordinate system as the input mesh; `Volume` is the hull volume.

## API

| Member | Description |
|---|---|
| `Vhacd.LibraryVersion` | Version of the bundled V-HACD source (`"4.1.0"`). |
| `Vhacd.AbiVersion` | ABI version of the loaded native library, `0` if it cannot be loaded. The managed code expects `1` and refuses to decompose on a mismatch. |
| `Vhacd.Decompose(vertices, triangles, in parameters, ct)` | Returns the hulls; an empty array on any failure. Cancelling the token aborts the native computation. |
| `VhacdCache(directory, maxBytes = 1 GiB)` | Disk cache rooted at `directory`. |
| `VhacdCache.ComputeKey(vertices, triangles, in parameters)` | SHA-256 hex key of the input. |
| `VhacdCache.TryLoad(key, out hulls)` / `Store(key, hulls)` | Best-effort lookup / insert. |
| `VhacdCache.TrimInBackground()` | Evict least recently used entries when over the size limit. |

### VhacdParameters

| Field | Default | Meaning |
|---|---|---|
| `MinimumVolumePercentErrorAllowed` | 100.0 | Stop splitting a part when its volume error (percent) is below this. Lower values give more, tighter hulls (1.0 almost always hits `MaxConvexHulls`; 150-200 ≈ legacy 2.3 hull count). |
| `MaxConvexHulls` | 32 | Upper bound of generated hulls. |
| `Resolution` | 100000 | Voxel count of the voxelized mesh. Higher is more precise and slower. |
| `MaxRecursionDepth` | 10 | Maximum split depth. |
| `MaxNumVerticesPerCH` | 32 | Maximum vertices per hull. |
| `MinEdgeLength` | 2 | Minimum part edge length (in voxels) that is still split. |
| `FillMode` | `FloodFill` | `FloodFill`, `SurfaceOnly` or `RaycastFill`. |
| `ShrinkWrap` | true | Snap hull vertices onto the source surface. |
| `AsyncACD` | true | Let V-HACD parallelize internally with its own threads. |
| `FindBestPlane` | false | Refine split planes (slower). |

The struct is blittable and exactly mirrors the native `lge_vhacd_params` (40 bytes). Do not reorder or add fields.
`default(VhacdParameters)` is not a valid configuration, start from `VhacdParameters.Default`.

## Disk cache

Key: `SHA-256` over the tag `lge-vhacd`, the cache format version, the ABI version, the V-HACD version, all parameter
fields, and the raw bytes of the vertex and triangle arrays (with their lengths). Changing any of these (a different
mesh file, import settings, parameters, or a new V-HACD/ABI version) yields a different key, so stale entries are never
used and simply age out.

File: `<directory>/<first 2 hex digits of key>/<key>.bin`, little endian:

```
"LVHC"  uint32 formatVersion (1)  uint32 hullCount
per hull: uint32 vertexCount  uint32 indexCount  double volume  float[vertexCount*3]  int[indexCount]
```

- Writes go to `<file>.<random>.tmp` and are moved into place, so concurrent writers (tasks or processes) never expose partial files.
- A file with a bad magic/version, inconsistent lengths, trailing bytes or out-of-range indices is deleted and reported as a miss.
- A hit refreshes the file's last-write time; `TrimInBackground` deletes the oldest entries once the total exceeds
  `maxBytes` (down to 90%) and removes `*.tmp` files older than one hour.
- All IO errors are swallowed (one warning is logged); caching is purely an optimization.
- Hashing assumes a little-endian host (x86_64).

## Tests

EditMode tests live in `Tests/Editor`. To see them in the Unity Test Runner, add the package to the project's `testables` in `Packages/manifest.json`:

```json
"testables": ["com.lge-ros2.vhacd"]
```

The native tests run with `ctest` (see the repository README).

## License

MIT. V-HACD is BSD-3-Clause, see `Third Party Notices.md`.
