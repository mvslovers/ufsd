#!/bin/sh
# Every run of the check, with its raw output under ../raw/. A couple of hours
# on a 4-CPU host (the VM boots under TCG, no KVM).
#
# usage: WORK=/some/dir run.sh [part...]
#   parts: tools main fallback fill edge small variants matrix controls groups
#          geometry q3suite coverage sizes      (default: all; MATRIX_FROM=n
#          starts the matrix at its n-th line)
# Needs docker, gcc, git, patch, python3 on the host; the tools container is
# made by tools-container.sh (network access for apt and the NetBSD sources).
# WORK needs a few GB: the images are 32 to 256 MB and are deleted after each case.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
Q4=$(dirname "$HERE")
Q3=$(dirname "$Q4")/q3-size
RAW=$Q4/raw
: "${WORK:?set WORK to a scratch directory}"
NAME=${TOOLS_CONTAINER:-ufsd230-tools}
PARTS=${*:-tools main fallback fill edge small variants matrix controls groups geometry q3suite coverage sizes}
BIN=$WORK/bin
mkdir -p "$RAW" "$BIN"

has() { for p in $PARTS; do [ "$p" = "$1" ] && return 0; done; return 1; }
dx() { docker exec "$NAME" "$@"; }
DOCK=/repo/internals/spike-ufs1/q4-allocator-check/scripts

# one case: the harness, then the checks in the container, keep the small files
# usage: runcase TAG VM KEEP BINARY ARGS...    (VM=1: Linux mount; KEEP=1: keep the images)
runcase() {
    tag=$1; vm=$2; keep=$3; bin=$4; shift 4
    set +e                              # a failing harness or check is a result, not the end of the run
    d=$WORK/$tag
    rm -rf "$d" "$RAW/$tag"; mkdir -p "$d" "$RAW/$tag"
    ASAN_OPTIONS=detect_leaks=0 "$bin" --out "$d" "$@" > "$d/harness.txt" 2>&1
    hrc=$?
    { echo "binary: $(basename "$bin")"; echo "args: $*"; echo "harness exit: $hrc"; } > "$RAW/$tag/args.txt"
    [ -f "$d/ufs1-be.img" ] && dx sh $DOCK/check-in-container.sh "/work/$tag" "$vm"
    for f in harness.txt fsck-n.txt fsck-y1.txt fsck-y2.txt sha-fsck.txt sha-image.txt compare.txt; do
        [ -f "$d/$f" ] && sed "s#$WORK#<work>#g; s#$HOME#~#g" "$d/$f" > "$RAW/$tag/$f"
    done
    for f in "$d"/snap-*.fsck; do [ -f "$f" ] && cp "$f" "$RAW/$tag/"; done
    [ -f "$d/model.manifest" ] && gzip -9 -n -c "$d/model.manifest" > "$RAW/$tag/model.manifest.gz"
    [ -f "$d/vm.txt" ] && tr -d '\r' < "$d/vm.txt" | gzip -9 -n > "$RAW/$tag/vm.txt.gz"
    nsnap=$(ls "$d"/snap-*.fsck 2>/dev/null | wc -l)
    bad=$(grep -L '^exit 0' "$d"/snap-*.fsck 2>/dev/null | wc -l)
    nmsg=$(grep -v -E '^$|is not a character device|^CONTINUE\? yes|^\*\* |^[0-9]+ files, |^exit [0-9]+$' "$d/fsck-n.txt" 2>/dev/null | wc -l)
    line="$tag: harness exit $hrc, fsck -n $(tail -1 "$d/fsck-n.txt" 2>/dev/null), $nmsg messages, fsck -y $(tail -1 "$d/fsck-y1.txt" 2>/dev/null) then $(tail -1 "$d/fsck-y2.txt" 2>/dev/null), snapshots $nsnap ($bad not clean)"
    [ "$vm" = 1 ] && line="$line, mount $(grep -v '^exit' "$d/compare.txt" | tail -1)"
    echo "$line" | tee -a "$RAW/summary.txt"
    rm -f "$d"/snap-*.img "$d"/ufs1-host.img
    [ "$keep" = 1 ] || rm -f "$d"/*.img
    set -e
}

sh "$HERE/tools-container.sh" up "$WORK"
if [ -z "$SKIPBUILD" ]; then       # SKIPBUILD=1 when another run of this script has built them
    sh "$HERE/build.sh" "$BIN"
    for n in 0 1 2 3 4 5; do sh "$HERE/build.sh" "$BIN" $n 2>/dev/null; done
fi
Q=$BIN/q4check

if has main; then
    runcase main 1 1 "$Q" --what std --seed 12345 --slots 2 --mb 128 --snaps
fi
if has tools; then
    { echo "== container"; dx grep PRETTY /etc/os-release; echo "== gcc"; dx gcc --version | head -1
      echo "== QEMU"; dx qemu-system-x86_64 --version | head -1; echo "== busybox"; dx busybox | head -1
      echo "== kernel package"; dx sh -c 'sha256sum /work/kernel/*.deb'
      echo "== NetBSD sources (sbin/fsck_ffs and what it needs)"; dx git -C /work/netbsd-src rev-parse HEAD
      echo "== fsck_ffs as built"; dx sha256sum /work/build/fsck_ffs
      echo "== host (harness, patches)"; gcc --version | head -1; patch --version | head -1; } > "$RAW/tools.txt" 2>&1
fi
if has groups; then
    [ -f "$WORK/main/ufs1-be.img" ] && python3 -I "$HERE/groupspan.py" "$WORK/main/ufs1-be.img" | tee "$RAW/main/groups.txt"
fi
if has geometry; then
    gcc -std=gnu99 -Wall -O1 -I "$Q3" -o "$BIN/geom" "$Q4/geom.c" "$Q3/ffscg.c" "$Q3/ffsmkfs.c" "$Q3/ffsalloc.c" "$Q3/ffsbal.c"
    : > "$RAW/geometry.txt"
    for mb in 128 260 518; do "$BIN/geom" $mb >> "$RAW/geometry.txt"; done
    cat "$RAW/geometry.txt"
fi
if has fallback; then
    runcase fallback-makefs-geometry 1 0 "$Q" --what std --seed 12345 --slots 2 --mb 128 --geom makefs --snaps
fi
if has fill; then
    runcase fill-minfree5 1 0 "$Q" --what fill --seed 10 --slots 1 --mb 128 --snaps
    runcase fill-minfree0 1 0 "$Q" --what fill --seed 11 --slots 2 --mb 128 --minfree 0 --snaps
fi
if has edge; then
    runcase edge 1 0 "$Q" --what edge --seed 12 --slots 1 --mb 64 --minfree 0 --snaps
fi
if has small; then
    runcase optim 1 0 "$Q" --what optim --seed 13 --slots 2 --mb 40 --snaps
fi
if has variants; then
    # the allocator as it was, and with the fixes of this step added one by one
    for n in 0 1 2 3 4; do
        runcase "before-$n-basic" 0 0 "$BIN/q4check-$n" --what basic --seed 1 --slots 2 --mb 64 --snaps
    done
    # the allocator with every fix but one, where the patches are independent
    # (the fixes 3 and 4 share lines, 6 builds on 5): what that fix alone is for
    for k in 1 2; do
        sh "$HERE/build.sh" "$BIN" 6 $k >/dev/null 2>&1
        runcase "without-$k-basic" 0 0 "$BIN/q4check-6-no$k" --what basic --seed 1 --slots 2 --mb 64 --snaps
    done
    runcase before-4-sparse 0 0 "$BIN/q4check-4" --what sparse --seed 1 --slots 2 --mb 128 --snaps
    runcase before-5-edge 0 0 "$BIN/q4check-5" --what edge --seed 12 --slots 1 --mb 64 --minfree 0 --snaps
fi
if has matrix; then
    i=0
    while read -r args; do
        [ -z "$args" ] && continue
        i=$((i+1))
        [ "$i" -ge "${MATRIX_FROM:-1}" ] || continue
        runcase "matrix-$i" 0 0 "$Q" $args
    done < "$HERE/matrix.txt"
fi
if has controls; then
    # damaged copies of the main image: fsck_ffs must say so, so it is not blind
    [ -f "$WORK/main/ufs1-be.img" ] || runcase main 0 1 "$Q" --what std --seed 12345 --slots 2 --mb 128
    mkdir -p "$RAW/controls"
    for k in bitmap nlink size; do
        python3 -I "$HERE/corrupt.py" "$WORK/main/ufs1-be.img" "$WORK/main/ctl-$k.img" $k "$WORK/main/model.manifest.inodes"
        dx sh -c "cd /work/main && /work/build/fsck_ffs -n -f ctl-$k.img > ctl-$k.fsck 2>&1; echo exit \$? >> ctl-$k.fsck"
        cp "$WORK/main/ctl-$k.fsck" "$RAW/controls/$k.fsck"
        echo "control $k: $(tail -1 "$RAW/controls/$k.fsck"), $(grep -c -E 'INCORRECT|WRONG|BAD|MISSING|COUNT|SIZE' "$RAW/controls/$k.fsck") complaint lines" | tee -a "$RAW/summary.txt"
    done
    rm -f "$WORK"/main/ctl-*.img
fi
if has q3suite; then
    # the part-3 test suite of the allocator, on the allocator as it is now
    rm -rf "$WORK/q3"; mkdir -p "$WORK/q3"
    cp -r "$Q3"/. "$WORK/q3/"
    (cd "$WORK/q3" && make test) > "$RAW/q3-suite.txt" 2>&1 || echo "q3 suite FAILED" | tee -a "$RAW/summary.txt"
    tail -4 "$RAW/q3-suite.txt" | tee -a "$RAW/summary.txt"
fi
if has coverage; then
    rm -rf "$WORK/cov"; mkdir -p "$WORK/cov/o"
    (cd "$WORK/cov" && gcc -std=gnu99 -O0 -g --coverage -I "$Q3" -o q4cov "$Q4/q4check.c" "$Q4/ffsbe.c" "$Q4/ffstrunc.c" \
        "$Q3/ffsalloc.c" "$Q3/ffsbal.c" "$Q3/ffscg.c" "$Q3/ffsmkfs.c" 2>&1 | head -5
     while read -r args; do
        [ -z "$args" ] && continue
        ./q4cov --out o $args > /dev/null 2>&1 || true
     done < "$HERE/matrix.txt"
     ./q4cov --out o --what std --seed 12345 --slots 2 --mb 128 > /dev/null 2>&1 || true
     gcov -b -o . q4cov-ffsalloc.gcda q4cov-ffsbal.gcda q4cov-ffscg.gcda q4cov-ffsmkfs.gcda q4cov-ffstrunc.gcda 2>/dev/null \
        | grep -E "^File|Lines executed|Branches executed" | grep -v "/usr/" \
        | sed "s#$Q3/#q3-size/#; s#$Q4/#q4-allocator-check/#" > "$RAW/coverage.txt"
     for f in ffsalloc ffsbal ffscg ffsmkfs; do
        echo "== $f.c: lines never executed" >> "$RAW/coverage.txt"
        grep -n '#####' $f.c.gcov | sed 's/^[0-9]*:[ ]*#####:[ ]*//' >> "$RAW/coverage.txt"
     done
     rm -rf o)
    head -12 "$RAW/coverage.txt"
fi
if has sizes; then
    if command -v cc370 >/dev/null 2>&1; then
        rm -rf "$WORK/q3cc"; mkdir -p "$WORK/q3cc"
        sh "$Q3/build-cc370.sh" "$WORK/q3cc" > "$RAW/cc370-build.txt" 2>&1 || echo "cc370 build FAILED" | tee -a "$RAW/summary.txt"
        cp "$WORK/q3cc/levels.txt" "$WORK/q3cc/structsizes.txt" "$WORK/q3cc/sizes.md" "$RAW/" 2>/dev/null || true
        grep -E "section total|^\| .ffs_balloc. \| [0-9]+ \| ffs_balloc" "$RAW/sizes.md" | head -8
    else
        echo "cc370 not found: sizes not measured" | tee -a "$RAW/summary.txt"
    fi
fi
# the summary: one line per run from what is in raw/, then the controls and the part-3 suite
{
    python3 -I "$HERE/tally.py" "$RAW"
    echo
    for k in bitmap nlink size; do
        [ -f "$RAW/controls/$k.fsck" ] && echo "control $k: fsck_ffs $(tail -1 "$RAW/controls/$k.fsck")"
    done
    [ -f "$RAW/q3-suite.txt" ] && echo "part-3 suite: $(grep -E 'checks, [0-9]+ failed' "$RAW/q3-suite.txt" | tr '\n' ';')"
} > "$RAW/summary.txt"
echo "done; summary in $RAW/summary.txt"
