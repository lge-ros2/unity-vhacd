#!/usr/bin/env bash
# Re-downloads VHACD.h and LICENSE of the pinned V-HACD tag into native/third_party/v-hacd/.
# Usage: native/scripts/sync-vhacd.sh [tag]    (default: v4.1.0)
set -euo pipefail

VHACD_TAG="${1:-v4.1.0}"
VHACD_COMMIT_EXPECTED="22ec20a7f8ea221ab600df869369b9c6a258cb10" # only checked for v4.1.0
dest="$(cd "$(dirname "${BASH_SOURCE[0]}")/../third_party/v-hacd" && pwd)"
base="https://raw.githubusercontent.com/kmammou/v-hacd/${VHACD_TAG}"

curl -sSfL -o "$dest/VHACD.h.tmp" "$base/include/VHACD.h"
curl -sSfL -o "$dest/LICENSE.tmp" "$base/LICENSE"
mv "$dest/VHACD.h.tmp" "$dest/VHACD.h"
mv "$dest/LICENSE.tmp" "$dest/LICENSE"

commit="$(git ls-remote https://github.com/kmammou/v-hacd.git "refs/tags/${VHACD_TAG}^{}" "refs/tags/${VHACD_TAG}" | tail -n1 | cut -f1)"
if [ "$VHACD_TAG" = "v4.1.0" ] && [ -n "$commit" ] && [ "$commit" != "$VHACD_COMMIT_EXPECTED" ]; then
	echo "warning: tag v4.1.0 now points to $commit, expected $VHACD_COMMIT_EXPECTED" >&2
fi

major=$(sed -n 's/^#[[:space:]]*define VHACD_VERSION_MAJOR \([0-9]*\)/\1/p' "$dest/VHACD.h")
minor=$(sed -n 's/^#[[:space:]]*define VHACD_VERSION_MINOR \([0-9]*\)/\1/p' "$dest/VHACD.h")
{
	echo "${major}.${minor}.${VHACD_TAG##*.}"
	echo "tag ${VHACD_TAG}"
	echo "commit ${commit:-unknown}"
	echo "source https://github.com/kmammou/v-hacd"
} > "$dest/VERSION"
echo "Synced V-HACD ${VHACD_TAG} (${commit:-unknown})"
sha256sum "$dest/VHACD.h"
