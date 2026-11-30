# Changelog

## [Unreleased]

- Test assembly renamed to `Lge.Vhacd.Editor.Tests` (Unity package naming convention).

## [0.1.2]

- EditMode tests (`Tests/Editor`, assembly `Lge.Vhacd.Tests.Editor`): parameter layout and defaults, `VhacdCache` keys, round trip, corruption handling, LRU timestamp and trimming, and native `TryGetConvexity` / `Decompose` checks. Run them by listing the package in the project's `testables`.
- Native ctest: `vhacd_convexity` cases; fixed the L-prism test mesh, whose top cap was not closed.

## [0.1.1]

- `Vhacd.TryGetConvexity`: ratio of a mesh's volume to its convex hull volume, computed with V-HACD's QuickHull and no voxelization (a few ms per mesh). Lets callers skip decomposition for meshes that are already convex. Backed by the new native export `vhacd_convexity`; the C ABI version stays 1 and older libraries simply report the function as unavailable.
- CI: GitHub Actions moved to their Node 24 releases.

## [0.1.0]

- Initial release: V-HACD 4.1.0 native wrapper (`lge_vhacd`, C ABI version 1) for Linux and Windows x86_64.
- `Vhacd.Decompose`: thread-safe decomposition into `HullData[]` with cancellation support; never throws.
- `VhacdCache`: content-addressed on-disk cache with atomic writes, corruption handling and LRU trimming.
