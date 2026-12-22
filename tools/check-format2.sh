#!/bin/sh
# check-format2.sh [DIR]
#
# The images TSTUFSFM formats (src/ufsfmtf.c: block sizes 4096 and 8192, fragments
# of 512 to 4096, groups of 8 to 32 MB, one to 100 MB) under fsck_ffs, as plan-2.0
# B.5 asks: `fsck_ffs -n -f` must exit 0 and say nothing but its phases, and
# `fsck_ffs -y -f` run twice on a copy must change no byte.
#
# Needs a built host test (`mbt test --only TSTUFSFM` does it) and fsck_ffs:
# FSCK=command, a fsck_ffs on the PATH, or the docker image ufsd-utils-tools.
# The images go to DIR (default: a new temporary directory, removed at the end).
# Exit code: 0 all clean, 1 an image is not, 2 the setup failed.
set -u
cd "$(dirname "$0")/.." || exit 2
keep=1
dir=${1:-}
if [ -z "$dir" ]; then dir=$(mktemp -d "${TMPDIR:-/tmp}/f2img.XXXXXX"); keep=0; fi
mkdir -p "$dir" || exit 2

if [ -n "${FSCK:-}" ]; then mode=cmd; fsck=$FSCK
elif command -v fsck_ffs >/dev/null 2>&1; then mode=cmd; fsck=fsck_ffs
elif command -v docker >/dev/null 2>&1 && docker image inspect ufsd-utils-tools >/dev/null 2>&1; then mode=docker
else echo "check-format2: no fsck_ffs (set FSCK, or build the image ufsd-utils-tools)" >&2; exit 2
fi
run() {   # run FLAGS IMAGE
    if [ "$mode" = docker ]; then
        docker run --rm -v "$(dirname "$2")":/work ufsd-utils-tools fsck_ffs $1 "/work/$(basename "$2")" 2>&1
    else
        $fsck $1 "$2" 2>&1
    fi
}

mbt test --only TSTUFSFM >/dev/null 2>&1 || { echo "check-format2: TSTUFSFM failed" >&2; exit 2; }
UFSFM_DUMP=$dir build/host/tstufsfm >/dev/null || exit 2

bad=0
for img in "$dir"/*.img; do
    name=$(basename "$img" .img)
    out=$(run "-n -f" "$img"); rc=$?
    extra=$(echo "$out" | grep -v -E '^\*\* |^[0-9]+ files, |^$|not a character device|CONTINUE' | wc -l)
    cp "$img" "$img.w"
    a=$(sha256sum < "$img.w" | cut -d" " -f1)
    run "-y -f" "$img.w" >/dev/null; r1=$?
    run "-y -f" "$img.w" >/dev/null; r2=$?
    b=$(sha256sum < "$img.w" | cut -d" " -f1)
    rm -f "$img.w"
    if [ "$rc" = 0 ] && [ "$extra" = 0 ] && [ "$r1" = 0 ] && [ "$r2" = 0 ] && [ "$a" = "$b" ]; then
        echo "clean  $name"
    else
        echo "BAD    $name (-n exit $rc, $extra message lines, -y exits $r1 $r2, unchanged: $([ "$a" = "$b" ] && echo yes || echo no))"
        bad=1
    fi
done
[ "$keep" = 0 ] && rm -rf "$dir"
exit $bad
