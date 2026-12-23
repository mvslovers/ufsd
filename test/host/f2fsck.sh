#!/bin/sh
# f2fsck.sh -- let fsck_ffs judge the images TSTUFSW2 writes (plan-2.0 B.7, #235)
#
# Builds and runs the host test TSTUFSW2 with UFSD_F2_DUMP set, so that the
# image after each scenario is written to a directory, and checks every one of
# them with NetBSD's fsck_ffs: `-n -f` must end with exit 0 and print nothing
# but its banner; on the image after the unmount of each disk (marked clean)
# `-y -f` is run twice on a copy and must change nothing (same SHA-256 before
# and after).
#
# fsck_ffs comes from FSCK_CMD (a command that takes the fsck_ffs arguments
# and a path), or, by default, from the Docker image FSCK_IMAGE (default
# ufsd-utils-tools: any image with NetBSD's fsck_ffs on its PATH; the build of
# one is internals/spike-ufs1/q4-allocator-check/scripts/tools-container.sh).
# Nothing is installed on the host and no root is needed.
#
# usage: test/host/f2fsck.sh [WORKDIR]      (default: a fresh directory in /tmp)
set -e
cd "$(dirname "$0")/../.."
W=${1:-$(mktemp -d /tmp/f2fsck.XXXXXX)}
IMG=${FSCK_IMAGE:-ufsd-utils-tools}
mkdir -p "$W"
mbt test --only TSTUFSW2 >/dev/null
UFSD_F2_DUMP=$W build/host/tstufsw2 > "$W/test.out" 2>&1 || { tail -20 "$W/test.out"; echo "TSTUFSW2 failed"; exit 1; }

fsck() {   # fsck FLAGS FILE: run fsck_ffs on a file of $W
    if [ -n "$FSCK_CMD" ]; then
        $FSCK_CMD "$1" "-f" "$W/$2"
    else
        docker run --rm -v "$W":/img "$IMG" fsck_ffs "$1" -f "/img/$2"
    fi
}

bad=0; n=0
for f in "$W"/*.img; do
    b=$(basename "$f")
    n=$((n + 1))
    rc=0
    out=$(fsck -n "$b" 2>&1) || rc=$?
    # the banner and the phases are expected; anything else is a message
    msgs=$(printf '%s\n' "$out" | grep -v -e '^\*\* ' -e 'is not a character device' \
           -e '^CONTINUE' -e '^[0-9]* files, ' -e '^$' || true)
    if [ "$rc" != 0 ] || [ -n "$msgs" ]; then
        bad=$((bad + 1))
        echo "NOT CLEAN: $b (exit $rc)"
        printf '%s\n' "$msgs" | head -5
    fi
done
echo "fsck_ffs -n -f: $n images, $bad not clean"

for tag in one two; do
    for last in "$W"/$tag-final.img; do
        cp "$last" "$W/copy-$tag.img"
        a=$(sha256sum "$W/copy-$tag.img" | cut -d' ' -f1)
        fsck -y "copy-$tag.img" >/dev/null 2>&1 || bad=$((bad + 1))
        fsck -y "copy-$tag.img" >/dev/null 2>&1 || bad=$((bad + 1))
        b2=$(sha256sum "$W/copy-$tag.img" | cut -d' ' -f1)
        if [ "$a" = "$b2" ]; then echo "$tag: fsck_ffs -y -f twice changes nothing"
        else echo "$tag: fsck_ffs -y CHANGED the image"; bad=$((bad + 1)); fi
        rm -f "$W/copy-$tag.img"
    done
done
[ "$bad" = 0 ] && echo "all clean" || { echo "$bad problem(s); images in $W"; exit 1; }
