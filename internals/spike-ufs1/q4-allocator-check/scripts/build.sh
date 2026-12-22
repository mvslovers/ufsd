#!/bin/sh
# Build the check program (q4check) against the allocator sources of q3-size.
#
# usage: build.sh OUTDIR [N [SKIP]]
#   N omitted  the sources as they are in this tree (all fixes in)
#   N = 0..6   the sources of the spike as merged (commit BASE below) with the
#              first N patches of ../patches applied: N = 0 is the allocator as
#              it was, N = 6 the one in this tree. The patches are the fixes of
#              this step, one per finding (see RESULT.md section 3).
#   SKIP       one patch number left out of the first N: "6 3" is the allocator
#              with every fix but the third, to show what that fix alone does.
# Output: OUTDIR/q4check (-N, -N-noSKIP), built with the sanitizers. Needs gcc,
# git, patch.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Q4=$(dirname "$HERE")
Q3=$(dirname "$Q4")/q3-size
OUT=$1; N=$2; SKIP=$3
BASE=921124555eceae12631eaff9fdb78b4d2ff8718b      # main when the spike result was merged
CFLAGS=${CFLAGS:--std=gnu99 -Wall -g -O1 -fsanitize=address,undefined}
# file names in messages relative to the repository, whatever the build directory
MAPS="-ffile-prefix-map=$Q4=q4-allocator-check -ffile-prefix-map=$Q3=q3-size"
mkdir -p "$OUT"
SRC=$Q3
if [ -n "$N" ]; then
    SRC=$OUT/src$N${SKIP:+-no$SKIP}
    rm -rf "$SRC"; mkdir -p "$SRC"
    for f in ffs.h ffsalloc.c ffsbal.c ffscg.c ffsmkfs.c; do
        git -C "$Q3" show "$BASE:internals/spike-ufs1/q3-size/$f" > "$SRC/$f"
    done
    i=0
    for p in "$Q4"/patches/*.patch; do
        i=$((i+1))
        [ "$i" -le "$N" ] && [ "$i" != "$SKIP" ] && (cd "$SRC" && patch -p1 -s < "$p")
    done
fi
gcc $CFLAGS $MAPS${N:+ -ffile-prefix-map=$SRC=q3-size} -I "$SRC" -o "$OUT/q4check${N:+-$N}${SKIP:+-no$SKIP}" \
    "$Q4/q4check.c" "$Q4/ffsbe.c" "$Q4/ffstrunc.c" \
    "$SRC/ffsalloc.c" "$SRC/ffsbal.c" "$SRC/ffscg.c" "$SRC/ffsmkfs.c"
echo "built $OUT/q4check${N:+-$N}${SKIP:+-no$SKIP} from $SRC"
