# Changelog

## [0.1.1]

- `Vhacd.TryGetConvexity`: ratio of a mesh's volume to its convex hull volume, computed with V-HACD's QuickHull and no voxelization (a few ms per mesh). Lets callers skip decomposition for meshes that are already convex. Backed by the new native export `vhacd_convexity`; the C ABI version stays 1 and older libraries simply report the function as unavailable.
- CI: GitHub Actions moved to their Node 24 releases.

## [0.1.0]

- Initial release: V-HACD 4.1.0 native wrapper (`lge_vhacd`, C ABI version 1) for Linux and Windows x86_64.
- `Vhacd.Decompose`: thread-safe decomposition into `HullData[]` with cancellation support; never throws.
- `VhacdCache`: content-addressed on-disk cache with atomic writes, corruption handling and LRU trimming.
