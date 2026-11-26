#!/usr/bin/env bash
# Builds a Release liblge_vhacd.so and copies it (and its .meta) into the Unity package for local development.
# The copied files are ignored by git on main; CI adds them to the upm/v* release commits.
# Usage: native/scripts/install-local.sh [extra cmake configure args]
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
build="$root/build"
package="$root/packages/com.lge-ros2.vhacd"
dest="$package/Runtime/Plugins/linux/x86_64"
templates="$package/Plugins~/meta-templates"

cmake -S "$root/native" -B "$build" -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build "$build" -j --target lge_vhacd

mkdir -p "$dest"
cp "$build/liblge_vhacd.so" "$dest/"
echo "installed $dest/liblge_vhacd.so"

if [ -f "$templates/liblge_vhacd.so.meta" ]; then
	cp "$templates/liblge_vhacd.so.meta" "$dest/"
	echo "installed $dest/liblge_vhacd.so.meta"
else
	echo "warning: $templates/liblge_vhacd.so.meta not found, Unity will generate its own .meta (import settings may differ)" >&2
fi

if [ -d "$templates/folders" ]; then
	# Folder .meta files of Runtime/Plugins/linux/x86_64 (the Windows ones would be orphans here).
	cp "$templates/folders/Plugins.meta" "$package/Runtime/"
	cp "$templates/folders/Plugins/linux.meta" "$package/Runtime/Plugins/"
	cp "$templates/folders/Plugins/linux/x86_64.meta" "$package/Runtime/Plugins/linux/"
fi
