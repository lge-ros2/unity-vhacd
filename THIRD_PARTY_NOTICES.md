# Third-Party Notices

## V-HACD 4.1.0

- Location: `native/third_party/v-hacd/` (`VHACD.h`, `LICENSE`, `VERSION`), compiled into `liblge_vhacd.so` / `lge_vhacd.dll`
- Source: https://github.com/kmammou/v-hacd, tag `v4.1.0` (commit `22ec20a7f8ea221ab600df869369b9c6a258cb10`), file `include/VHACD.h`, unmodified. `native/scripts/sync-vhacd.sh` downloads it again.
- Copyright (c) 2011, Khaled Mamou (kmamou at gmail dot com)
- License: BSD-3-Clause (see `native/third_party/v-hacd/LICENSE`). Binary redistributions must reproduce this notice: it is also in `packages/com.lge-ros2.vhacd/Third Party Notices.md`.

`VHACD.h` is a single header and contains code and attributions that originate from other authors. All of it is distributed in that header under the V-HACD license above; the file carries these notes:

- **Convex hull generation** (`ConvexHull`, `ConvexHullFace`, the `Googol` big number class and the normal map, all code up to the comment `End of ConvexHull generation code by Julio Jerez` at line 3489): written by Julio Jerez, author of the Newton Dynamics physics engine, and contributed for V-HACD 4.0 (replacing the earlier Bullet based hull code). The header carries no separate copyright or license text for this block.
- **TRIANGLE_AREA_3D** (`ComputeArea`): the header keeps the original comment block of John Burkardt (modified 22 April 1999, "Maintaining comment due to attribution"). No license text is embedded.
- **Triangle / box overlap test** (`TriBoxOverlap`, `PlaneBoxOverlap`, `AxisTest`): a separating axis test in the style of Tomas Akenine-Moller's public triangle-box overlap code. The header contains no attribution for it; its inline comments labelled "Bullet 1/2/3" only name the test stages. The header states that all Bullet code was removed in 4.0.
- **Ray / triangle intersection** (`IntersectRayTriTwoSided`): comment "Moller and Trumbore's method"; an algorithm credit, no code license.
- **Optional profiler and task runner interfaces** (`IUserProfiler`, `IUserTaskRunner`): added by Danny Couture at Epic Games for the UE4 integration, according to the header comments. No separate license text is embedded.
- History of the algorithm named in the header: the first version "ACD" was written by John W. Ratcliff, "HACD" and "V-HACD" by Khaled Mamou. No code of the older versions is part of `VHACD.h`.

No other `Copyright`, `License` or `SPDX` notice appears in `VHACD.h` besides the Khaled Mamou BSD-3-Clause header on line 1.

## C++ runtime (Linux build)

`liblge_vhacd.so` is linked with `-static-libstdc++ -static-libgcc` so that it loads on distributions with an older libstdc++. The statically linked GCC runtime libraries are covered by the GCC Runtime Library Exception (GPLv3 with exception, https://www.gnu.org/licenses/gcc-exception-3.1.html), which allows distributing them inside a binary under any license.

## C++ runtime (Windows build)

`lge_vhacd.dll` is built with the static MSVC runtime (`/MT`), so it does not depend on the Visual C++ Redistributable.
