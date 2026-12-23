#!/bin/bash
# mount64.sh [--no-swap]
#
# STC test for 64 mounts, format 1 and 2 mixed (#291).  The host test
# (test/host/tstufs64.c) runs the real file layer over RAM volumes; this one
# runs the real server and measures what the plan asks to be measured:
#
#   1. A root (format 1) and 63 data sets are formatted by UFSFMT in one job, the
#      odd ones format 2 (2 MB, groups of 1 MB), the even ones format 1.
#   2. With UFSD stopped, TSTUFSMS (test/mvs/tstufsms.c) calls the server's own
#      mount function for the root and the 63 data sets in a batch step, and
#      prints the free private area, the used part of the TIOT and the length of
#      a DEB before, after the root and after 1, 8, 16, 32, 48 and 63 mounts
#      (the lines MS FREE, MS TIOT, MS DEB).
#   3. UFSD is started with a parmlib of the root and 63 MOUNT statements and
#      CGBUF(4), so that the group cache has fewer buffers than the 32 format 2
#      mounts.  The console must say UFSD040I 64 FILESYSTEM(S) MOUNTED, and no
#      UFSD error or warning.
#   4. TSTUFSMX (test/mvs/tstufsmx.c) writes a file and a directory on every
#      mount and reads every file back as its own.
#   5. F UFSD,MOUNT LIST names 64 file systems.
#   6. UFSD is stopped, started again, and TSTUFSMX reads the files back: what
#      the 4 group buffers wrote is on the disks.
#
# UFSD177W (the root has no /etc/passwd and /etc/group, #288) is said at every
# start and is not counted as a warning here.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/mount64.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/mountchk.sh does.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/mount64.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

N=63
hlq=IBMUSER.UFS64        # the names TSTUFSMS mounts
parmlib=SYS2.PARMLIB
dsns=()

cleanup() {
    echo "== cleanup"
    for d in "${dsns[@]}"; do delete_ds "$d"; done
    for m in M64B; do
        curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -X DELETE "$mvsmf/restfiles/ds/$parmlib($m)" || true
    done
    rm -rf "$tmp"
}
trap cleanup EXIT

# The console log of this run is longer than the 4000 lines console() fetches by
# default: count from a window that holds all of it.
count() { console "" 40000 | grep -a -c -F -- "$1"; }

put_member() {   # put_member NAME FILE
    curl -s -o /dev/null -w "   $parmlib($1): HTTP %{http_code}\n" -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
        -H "Content-Type: text/plain" --data-binary @"$2" -X PUT "$mvsmf/restfiles/ds/$parmlib($1)"
}

# start_ufsd MEMBER   start the started task with that parmlib member
start_ufsd() {
    local n
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD,M=$1" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 120 || die "UFSD did not come up with $1"
}

# stop_ufsd   stop it and wait for the end
stop_ufsd() {
    local n
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 120 || die "UFSD did not stop"
    sleep 5
}

# ---- the parmlib members ---------------------------------------------------

{
    echo "ROOT     DSN($hlq.ROOT) CGBUF(4)"
    for ((i = 1; i <= N; i++)); do
        printf 'MOUNT    DSN(%s.D%02d) PATH(/m%02d) MODE(RW)\n' "$hlq" "$i" "$i"
    done
} > "$tmp/m64b"
echo "== the parmlib member"
put_member M64B "$tmp/m64b"

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
console "" | grep -a -E "UFSD00[01]I" | tail -2

# ---- 1. the disks ----------------------------------------------------------

echo "== allocate and format the root and $N data sets (odd: format 2, even: format 1)"
h=(-H "X-CSRF-ZOSMF-HEADER: 1")
alloc() {   # alloc DSN TRACKS
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$mvsmf/restfiles/ds/$1" || true
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
         -d "{\"dsorg\":\"PS\",\"alcunit\":\"TRK\",\"primary\":$2,\"secondary\":0,\"recfm\":\"U\",\"lrecl\":4096,\"blksize\":4096}" \
         "$mvsmf/restfiles/ds/$1"
}
dsns+=("$hlq.ROOT")
alloc "$hlq.ROOT" 320
for ((i = 1; i <= N; i++)); do
    d=$(printf '%s.D%02d' "$hlq" "$i")
    dsns+=("$d")
    alloc "$d" 128
done
{
    echo "//UFS64FMT JOB (ACCT),'FORMAT 64',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    echo "//R00      EXEC PGM=UFSFMT"
    echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
    echo "//DISKFILE DD  DISP=OLD,DSN=$hlq.ROOT"
    echo "//SYSPRINT DD  SYSOUT=*"
    echo "//SYSTERM  DD  SYSOUT=*"
    echo "//SYSIN    DD  *"
    echo "   FORCE"
    echo "   FORMAT 1"
    echo "   OWNER IBMUSER"
    echo "   GROUP ADMIN"
    echo "/*"
    for ((i = 1; i <= N; i++)); do
        d=$(printf '%s.D%02d' "$hlq" "$i")
        printf '//F%02d      EXEC PGM=UFSFMT\n' "$i"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
        echo "//DISKFILE DD  DISP=OLD,DSN=$d"
        echo "//SYSPRINT DD  SYSOUT=*"
        echo "//SYSTERM  DD  SYSOUT=*"
        echo "//SYSIN    DD  *"
        echo "   FORCE"
        if [ $((i % 2)) = 1 ]; then
            echo "   GROUPSIZE 1"
        else
            echo "   FORMAT 1"
            echo "   OWNER IBMUSER"
            echo "   GROUP ADMIN"
        fi
        echo "/*"
    done
    echo "//"
} > "$tmp/fmt.jcl"
RUN_JOB_WAIT=600 run_job fmt "$tmp/fmt.jcl" >/dev/null
cat "$tmp/fmt.job"
check "the format job ended with CC 0000" 1 "$(grep -c 'CC 0000' "$tmp/fmt.job")"
check "no UFSFMT error message" 0 "$(cat "$tmp"/fmt.*.SYSTERM.txt 2>/dev/null | grep -a -c 'UFSFMT[0-9]*E')"

# ---- 2. the private area under 64 mounts, in a batch step ---------------------

echo "== TSTUFSMS: the server's mount function, 64 times, UFSD stopped"
stop_ufsd
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
MBT_TEST_TIMEOUT=${MBT_TEST_TIMEOUT:-900} mbt test --mvs --only TSTUFSMS --target env > "$tmp/ms.mbt.txt" 2>&1
mrc=$?
sed -n '/TEST  *BATCH/,$p' "$tmp/ms.mbt.txt"
[ "$mrc" = 0 ] || tail -15 "$tmp/ms.mbt.txt"
check "TSTUFSMS passed in batch" 0 "$mrc"
job=$(sed -n 's/.*job \(MBTTEST JOB[0-9]*\).*/\1/p' "$tmp/ms.mbt.txt" | head -1)
: > "$tmp/ms.txt"
if [ -n "$job" ]; then
    set -- $job
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin):
    if f["ddname"] == "SYSPRINT" and f.get("stepname") == "B01": print(f["id"])' > "$tmp/id"
    id=$(head -1 "$tmp/id")
    [ -n "$id" ] && curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
        "$mvsmf/restjobs/jobs/$1/$2/files/$id/records" > "$tmp/ms.txt"
fi
grep -a -E "^MS |FAIL|passed|failed" "$tmp/ms.txt" | tr -d '\r' | sed 's/^/   /'
f0=$(sed -n 's/^MS FREE 0 //p' "$tmp/ms.txt" | tr -d '\r')
f64=$(sed -n 's/^MS FREE 64 //p' "$tmp/ms.txt" | tr -d '\r')
f1=$(sed -n 's/^MS FREE 1 //p' "$tmp/ms.txt" | tr -d '\r')
fe=$(sed -n 's/^MS FREE 65535 //p' "$tmp/ms.txt" | tr -d '\r')
t1=$(sed -n 's/^MS TIOT 1 //p' "$tmp/ms.txt" | tr -d '\r')
t64=$(sed -n 's/^MS TIOT 64 //p' "$tmp/ms.txt" | tr -d '\r')
deb=$(sed -n 's/^MS DEB //p' "$tmp/ms.txt" | tr -d '\r')
if [ -n "$f0" ] && [ -n "$f64" ] && [ -n "$f1" ]; then
    echo "   private area free: before $f0, after the root $f1, after 64 mounts $f64, after the unmount ${fe:-?}"
    echo "   the 63 mounts took $((f1 - f64)) bytes of the private area ($(( (f1 - f64 + 62) / 63 )) each);"
    echo "   TIOT in use: $t1 -> $t64 ($((t64 - t1)) bytes for 63); a DEB: ${deb:-?} bytes (x 63 = $((deb * 63)))"
else
    check "TSTUFSMS printed its figures" 1 0
fi

e0=$(console "" 40000 | grep -a -E "UFSD[0-9]{3}E|UFSD1[0-9]{2}W|ABEND" | grep -a -v -c "UFSD177W")

# ---- 3. 64 mounts ----------------------------------------------------------

echo "== UFSD with the root and $N MOUNT statements, CGBUF(4)"
m0=$(count "UFSD060I MOUNTED")
k0=$(count "UFSD040I 64 FILESYSTEM(S) MOUNTED")
w0=$(count "UFSD061E MOUNT: DISK TABLE FULL")
x0=$(count "UFSD123W")
y0=$(count "UFSD101W")
start_ufsd M64B
sleep 5
check "UFSD040I says 64 file systems" 1 "$(( $(count "UFSD040I 64 FILESYSTEM(S) MOUNTED") - k0 ))"
check "the root and $N mounts announced themselves" "$((N + 1))" "$(( $(count "UFSD060I MOUNTED") - m0 ))"
check "no mount failed (UFSD061E, UFSD123W) and no UFSD101W" 0 \
    "$(( $(count "UFSD061E MOUNT: DISK TABLE FULL") - w0 + $(count "UFSD123W") - x0 + $(count "UFSD101W") - y0 ))"
console "" 40000 | grep -a -E "UFSD040I|UFSD00[0-9]I" | tail -4 | sed 's/^/   /'

echo "== F UFSD,MOUNT LIST"
l0=$(count "UFSD068I")
console "/F UFSD,MOUNT LIST" 1 >/dev/null
wait_for "UFSD068I" $((l0 + 1)) 30 || echo "   (no UFSD068I)"
sleep 3
console "" 40000 | grep -a -F "UFSD068I" | tail -1 | sed 's/^/   /'

# ---- 4. TSTUFSMX -----------------------------------------------------------

run_mx() {   # run_mx LABEL
    mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
    MBT_TEST_TIMEOUT=${MBT_TEST_TIMEOUT:-900} mbt test --mvs --only TSTUFSMX --target env > "$tmp/mbt.txt" 2>&1
    local mrc=$? job id
    sed -n '/TEST  *BATCH/,$p' "$tmp/mbt.txt"
    [ "$mrc" = 0 ] || tail -15 "$tmp/mbt.txt"
    check "$1: TSTUFSMX passed in batch" 0 "$mrc"
    job=$(sed -n 's/.*job \(MBTTEST JOB[0-9]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
    : > "$tmp/mx.txt"
    if [ -n "$job" ]; then
        set -- $job
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
          python3 -c 'import json,sys
for f in json.load(sys.stdin):
    if f["ddname"] == "SYSPRINT" and f.get("stepname") == "B01": print(f["id"])' > "$tmp/id"
        id=$(head -1 "$tmp/id")
        [ -n "$id" ] && curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$1/$2/files/$id/records" > "$tmp/mx.txt"
        grep -a -E "^MX|FAIL|passed|failed" "$tmp/mx.txt" | tr -d '\r' | sed 's/^/   /'
    fi
    check "$1: format 1 mounts" 31 "$(sed -n 's/^MX FORMAT1 //p' "$tmp/mx.txt" | tr -d '\r')"
    check "$1: format 2 mounts" 32 "$(sed -n 's/^MX FORMAT2 //p' "$tmp/mx.txt" | tr -d '\r')"
    check "$1: files that read back as their own" "$N" "$(sed -n 's/^MX READBACK //p' "$tmp/mx.txt" | tr -d '\r')"
}
echo "== TSTUFSMX: write"
run_mx "write"
check "TSTUFSMX wrote (MODE WRITE)" 1 "$(grep -a -c '^MX MODE WRITE' "$tmp/mx.txt")"

echo "== STATS (the group cache)"
console "/F UFSD,STATS" 1 >/dev/null
sleep 4
console "" 200 | grep -a -E "UFSD0[0-9]{2}I" | tail -14 | sed 's/^/   /'

# ---- 5. stop, start again, read back ------------------------------------------

echo "== stop, start again with the same disks"
stop_ufsd
k0=$(count "UFSD040I 64 FILESYSTEM(S) MOUNTED")
start_ufsd M64B
sleep 5
check "second start: UFSD040I says 64 file systems" 1 "$(( $(count "UFSD040I 64 FILESYSTEM(S) MOUNTED") - k0 ))"
echo "== TSTUFSMX: verify"
run_mx "read back after a stop"
check "TSTUFSMX only read (MODE VERIFY)" 1 "$(grep -a -c '^MX MODE VERIFY' "$tmp/mx.txt")"
stop_ufsd

e1=$(console "" 40000 | grep -a -E "UFSD[0-9]{3}E|UFSD1[0-9]{2}W|ABEND" | grep -a -v -c "UFSD177W")
check "no UFSD error or warning message and no abend on the console" 0 "$((e1 - e0))"

start_ufsd UFSDPRM0
if [ "$fail" = 0 ]; then echo "RESULT mount64: PASSED"; else echo "RESULT mount64: FAILED"; fi
exit "$fail"
