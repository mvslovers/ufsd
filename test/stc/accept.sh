#!/bin/bash
# accept.sh [--no-root] [--no-host] [--keep DIR] [SCRIPT...]
#
# The whole acceptance of a build on MVS, from a clean container to a verdict
# (#323): the host tests, the format 2 root, `mbt test --mvs` (batch and TSO) and
# every started task script of test/stc.  Each step is run to the end, whatever the
# one before said, and the verdict is the table at the end.
#
#   1. host        mbt test, and the checkers of tools/ that CI runs
#   2. f2root      test/stc/f2root.sh: swap the build in, format every UFS disk of
#                  the container as format 2 (skipped with --no-root: the
#                  container then keeps the format 1 disks of its image, which is
#                  how to see what the same build does there)
#   3. mbt-mvs     mbt test --mvs --target env
#   4. the scripts of test/stc, in the order of SCRIPTS below, each of them
#      starting from a server that was just started (their own swap_in: the
#      refusal counts and the trace of a script must not carry over to the
#      next); SCRIPT... names the ones to run instead (without the .sh)
#
# Throwaway container only.  The environment is the one `mvsce-target up NAME` /
# `mvsce-target status NAME` prints (stclib.sh refuses to run without it).
# Run it from the repository root:
#
#   eval "$(mvsce-target up NAME)"
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/accept.sh
#   mvsce-target down NAME
#
# Every step's output goes to a file in DIR (--keep DIR; default a new directory
# in $TMPDIR, removed at the end); the table gives the exit code and the
# PASS/FAIL lines (assertions, for the mbt steps) of each step.  It takes about
# 70 minutes on a loaded 4-CPU host.
#
# Exit code: 0 every step passed, 1 a step failed, 2 the setup failed.

set -uo pipefail

SCRIPTS="sesbind sesjob sesprune svcslot abandon flock identity perm mount64 parmlib f2read f2write f2fmt f2check refuse"

root=1; host=1; keep=""; only=()
while [ $# -gt 0 ]; do
    case "$1" in
        --no-root) root=0 ;;
        --no-host) host=0 ;;
        --keep)    keep=${2:?--keep needs a directory}; shift ;;
        -*)        echo "usage: accept.sh [--no-root] [--no-host] [--keep DIR] [SCRIPT...]" >&2; exit 2 ;;
        *)         only+=("${1%.sh}") ;;
    esac
    shift
done

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
cd "$repo" || exit 2
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
if [ -n "$keep" ]; then out=$keep; mkdir -p "$out" || exit 2
else out=$(mktemp -d "${TMPDIR:-/tmp}/accept.XXXXXX"); trap 'rm -rf "$out"' EXIT; fi
[ "${#only[@]}" -gt 0 ] && SCRIPTS="${only[*]}"

names=(); codes=(); passes=(); fails=()
# step NAME CMD...   run CMD, output to $out/NAME.txt, remember the exit code
step() {
    local name=$1 rc p f
    shift
    echo "== $name: $*"
    "$@" > "$out/$name.txt" 2>&1
    rc=$?
    p=$(grep -a -c -E '^PASS|^   PASS' "$out/$name.txt")
    f=$(grep -a -c -E '^FAIL|^   FAIL' "$out/$name.txt")
    # mbt prints assertion totals: "assertions: 1824 PASS, 0 FAIL" (host) or
    # "assertions (batch+tso): 1824 PASS, 0 FAIL" (MVS)
    if [ "$p" = 0 ] && [ "$f" = 0 ]; then
        p=$(sed -n 's/.*assertions[^:]*: \([0-9]*\) PASS, \([0-9]*\) FAIL.*/\1/p' "$out/$name.txt" | tail -1)
        f=$(sed -n 's/.*assertions[^:]*: \([0-9]*\) PASS, \([0-9]*\) FAIL.*/\2/p' "$out/$name.txt" | tail -1)
        p=${p:-0}; f=${f:-0}
    fi
    echo "   exit $rc, $p PASS, $f FAIL"
    names+=("$name"); codes+=("$rc"); passes+=("$p"); fails+=("$f")
}

if [ "$host" = 1 ]; then
    step host-test mbt test
    step check-module-data python3 tools/check-module-data.py
    step check-storage-layer python3 tools/check-storage-layer.py
    step check-svc-mirror python3 tools/check-svc-mirror.py
fi

if [ "$root" = 1 ]; then
    step f2root "$here/f2root.sh"
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi

step mbt-test-mvs mbt test --mvs --target env
for s in $SCRIPTS; do
    [ -x "$here/$s.sh" ] || die "$s.sh is not in $here"
    case "$s" in
        refuse) step "$s" "$here/$s.sh" --reads-format-2 ;;   # this server reads format 2
        *)      step "$s" "$here/$s.sh" ;;
    esac
done

echo
echo "== acceptance on $MVSCE_TARGET_NAME ($([ "$root" = 1 ] && echo 'format 2 disks' || echo 'the disks of the image'))"
printf '   %-22s %5s %6s %6s\n' STEP EXIT PASS FAIL
bad=0
for i in "${!names[@]}"; do
    printf '   %-22s %5s %6s %6s\n' "${names[$i]}" "${codes[$i]}" "${passes[$i]}" "${fails[$i]}"
    [ "${codes[$i]}" = 0 ] || bad=1
done
[ -n "$keep" ] && echo "   output in $out"
[ "$bad" = 0 ] && echo "accept: all steps passed" || echo "accept: FAILED"
exit "$bad"
