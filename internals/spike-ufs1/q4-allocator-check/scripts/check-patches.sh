#!/bin/sh
# The patches of ../patches, applied in order to the allocator sources of the
# spike as merged (BASE of build.sh), must give the sources of ../../q3-size.
# usage: check-patches.sh [WORKDIR]   (default: a temporary directory)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Q3=$(dirname "$(dirname "$HERE")")/q3-size
W=${1:-$(mktemp -d)}
CFLAGS=-fsyntax-only sh "$HERE/build.sh" "$W" 6 >/dev/null 2>&1 || true
for f in ffs.h ffsalloc.c ffsbal.c ffscg.c ffsmkfs.c; do
    cmp "$W/src6/$f" "$Q3/$f" && echo "$f: as in q3-size"
done
