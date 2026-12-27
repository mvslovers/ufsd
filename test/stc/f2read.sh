#!/bin/bash
# f2read.sh [--no-swap]
#
# STC test for reading format 2 (4.4BSD UFS1) disks (plan-2.0 step B, #233, #316).
# The host test (test/host/tstufsf2.c) reads images from RAM; this one reads the
# same trees from real BDAM data sets through the running server:
#
#   1. three images are loaded byte for byte into RECFM=U BLKSIZE=4096 data sets;
#      two that makefs wrote, with their names in EBCDIC,
#         test/host/data/ufs1-test.ebcdic.img.gz    8 MB, one cylinder group
#         test/host/data/ufs1-multi.ebcdic.img.gz   40 MB, two cylinder groups
#      and one that `ufsd-utils convert` made from a format 1 image
#         test/host/data/ufs1-conv.img.gz           20 MB, two cylinder groups
#   2. they are mounted by operator command on /F2A (asked for read/write: the
#      server says UFSD164I and mounts it read-only), /F2B and /F2C
#   3. TSTUFSLS (test/mvs/tstufsls.c) lists and reads all three through libufs;
#      its output is compared with test/host/data/ufs1-test.manifest (/F2A, /F2B)
#      and ufs1-conv.manifest (/F2C) (f2cmp.py): same tree, modes, owners, sizes
#      and crc32 of every file, and the target of every link
#   4. the data sets are read back and must equal the images: nothing wrote
#   5. no UFSD error message on the console meanwhile
#
# F2READ_ASCIIDOTS=1 loads the converted image with "." and ".." as ASCII, as
# ufsd-utils wrote them before ufsd-utils#34 (ufsd#275); the run must then fail,
# and it does: that is how to see that the test would catch the defect.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2read.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as sesbind.sh does.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
data=$here/../host/data
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/f2read.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access "IBMUSER.UFS1.*"

dsa=IBMUSER.UFS1.T$(date +%H%M%S)A
dsb=IBMUSER.UFS1.T$(date +%H%M%S)B
dsc=IBMUSER.UFS1.T$(date +%H%M%S)C

cleanup() {
    echo "== cleanup"
    console "/F UFSD,UNMOUNT PATH=/F2A" 1 >/dev/null
    console "/F UFSD,UNMOUNT PATH=/F2B" 1 >/dev/null
    console "/F UFSD,UNMOUNT PATH=/F2C" 1 >/dev/null
    sleep 4
    delete_ds "$dsa"
    delete_ds "$dsb"
    delete_ds "$dsc"
    rm -rf "$tmp"
}
trap cleanup EXIT

for f in ufs1-test ufs1-multi; do
    [ -f "$data/$f.ebcdic.img.gz" ] || die "$data/$f.ebcdic.img.gz is missing"
    gzip -dc "$data/$f.ebcdic.img.gz" > "$tmp/$f.img"
done
[ -f "$data/ufs1-conv.img.gz" ] || die "$data/ufs1-conv.img.gz is missing"
gzip -dc "$data/ufs1-conv.img.gz" > "$tmp/ufs1-conv.img"
if [ "${F2READ_ASCIIDOTS:-}" = 1 ]; then
    echo "== F2READ_ASCIIDOTS: the converted image has ASCII . and .. (this run must fail)"
    python3 -I "$here/../host/data/ebcdicdots.py" --ascii "$tmp/ufs1-conv.img" || die "ebcdicdots.py failed"
fi
sha_a=$(sha256sum < "$tmp/ufs1-test.img" | cut -d" " -f1)
sha_b=$(sha256sum < "$tmp/ufs1-multi.img" | cut -d" " -f1)
sha_c=$(sha256sum < "$tmp/ufs1-conv.img" | cut -d" " -f1)

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
console "" | grep -a -E "UFSD00[01]I" | tail -2
e0=$(console "" | grep -a -c -E "UFSD[0-9]{3}E|ABEND")

# list_check LABEL MPA MPB MPC   run TSTUFSLS, compare its listing with the manifests,
# and check what the root directory shows for the three mount points (MPA, MPB,
# MPC: "absent", or the line TSTUFSLS prints after "MP F2A "; "absent" also
# allows the line of a disk mounted on a mount point that is already there)
list_check() {
    local label=$1 mpa=$2 mpb=$3 mpc=$4 job id
    echo "== TSTUFSLS ($label)"
    mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
    mbt test --mvs --only TSTUFSLS --target env > "$tmp/mbt.txt" 2>&1
    local mrc=$?
    sed -n '/TEST  *BATCH/,$p' "$tmp/mbt.txt"
    job=$(sed -n 's/.*job \(MBTTEST JOB[0-9]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
    check "$label: TSTUFSLS passed in batch and under TSO" 0 "$mrc"
    [ -n "$job" ] || die "no job id in the mbt output"
    set -- $job
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin):
    if f["ddname"] == "SYSPRINT" and f.get("stepname") == "B01": print(f["id"])' > "$tmp/id"
    id=$(head -1 "$tmp/id")
    [ -n "$id" ] || die "no SYSPRINT of step B01 in $job"
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files/$id/records" > "$tmp/listing.txt"
    grep -a -E "FAIL|passed|failed" "$tmp/listing.txt" | sed 's/^/   /'
    python3 -I "$here/f2cmp.py" "$data/ufs1-test.manifest" "$tmp/listing.txt" /F2A /F2B
    check "$label: the listing equals the manifest on /F2A and /F2B" 0 "$?"
    python3 -I "$here/f2cmp.py" "$data/ufs1-conv.manifest" "$tmp/listing.txt" /F2C
    check "$label: the listing equals the manifest on /F2C, the converted disk" 0 "$?"
    local ga gb gc
    ga=$(sed -n 's/^MP F2A //p' "$tmp/listing.txt" | tr -d '\r')
    gb=$(sed -n 's/^MP F2B //p' "$tmp/listing.txt" | tr -d '\r')
    gc=$(sed -n 's/^MP F2C //p' "$tmp/listing.txt" | tr -d '\r')
    # An operator mount makes no mount point.  A container that has seen a
    # start-up mount of these paths has the directories on its root disk for
    # good, and the root directory then shows the disk mounted on them.
    [ "$mpa" = "absent" ] && [ "$ga" != "absent" ] && mpa=$ga
    [ "$mpb" = "absent" ] && [ "$gb" != "absent" ] && mpb=$gb
    [ "$mpc" = "absent" ] && [ "$gc" != "absent" ] && mpc=$gc
    check "$label: the root directory shows /F2A as" "$mpa" "$ga"
    check "$label: the root directory shows /F2B as" "$mpb" "$gb"
    check "$label: the root directory shows /F2C as" "$mpc" "$gc"
}

echo "== load the images"
put_image "$tmp/ufs1-test.img" "$dsa"
put_image "$tmp/ufs1-multi.img" "$dsb"
put_image "$tmp/ufs1-conv.img" "$dsc"

echo "== mount"
m0=$(count "UFSD060I MOUNTED $dsa ON /F2A")
w0=$(count "UFSD164I $dsa: FORMAT 2 DISK MOUNTED READ-ONLY")
console "/F UFSD,MOUNT DSN=$dsa,PATH=/F2A,MODE=RW" 1 >/dev/null
wait_for "UFSD060I MOUNTED $dsa ON /F2A" $((m0 + 1)) 60 || echo "   (no UFSD060I for /F2A)"
check "read/write asked for: UFSD164I, mounted (RO)" 1 \
    "$(( $(count "UFSD164I $dsa: FORMAT 2 DISK MOUNTED READ-ONLY") - w0 ))"
check "/F2A mounted read-only" 1 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsa ON /F2A (RO)")"
console "/F UFSD,MOUNT DSN=$dsb,PATH=/F2B" 1 >/dev/null
wait_for "UFSD060I MOUNTED $dsb ON /F2B" 1 60 || echo "   (no UFSD060I for /F2B)"
check "/F2B mounted read-only" 1 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsb ON /F2B (RO)")"
console "/F UFSD,MOUNT DSN=$dsc,PATH=/F2C" 1 >/dev/null
wait_for "UFSD060I MOUNTED $dsc ON /F2C" 1 60 || echo "   (no UFSD060I for /F2C)"
check "/F2C mounted read-only" 1 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsc ON /F2C (RO)")"
# every mount is format 2 now: count the lines of the three (/F2A, /F2B, /F2C)
f2lines() { console "" | grep -a -F "FORMAT=2" | grep -a -c -F "/F2"; }
l0=$(f2lines)
console "/F UFSD,MOUNT LIST" 1 >/dev/null
sleep 3
check "MOUNT LIST says FORMAT=2 for all three" 3 "$(( $(f2lines) - l0 ))"

list_check "operator mount" "absent" "absent" "absent"

echo "== the data sets are what was loaded"
# The one asked for read/write is allocated exclusively (DISP=OLD): let it go
# before mvsMF reads it.
u0=$(count "UFSD064I UNMOUNTING $dsa FROM /F2A")
console "/F UFSD,UNMOUNT PATH=/F2A" 1 >/dev/null
wait_for "UFSD064I UNMOUNTING $dsa FROM /F2A" $((u0 + 1)) 30 || echo "   (no UFSD064I)"
u0=$(count "UFSD064I UNMOUNTING $dsb FROM /F2B")
console "/F UFSD,UNMOUNT PATH=/F2B" 1 >/dev/null
wait_for "UFSD064I UNMOUNTING $dsb FROM /F2B" $((u0 + 1)) 30 || echo "   (no UFSD064I)"
sleep 3
u0=$(count "UFSD064I UNMOUNTING $dsc FROM /F2C")
console "/F UFSD,UNMOUNT PATH=/F2C" 1 >/dev/null
wait_for "UFSD064I UNMOUNTING $dsc FROM /F2C" $((u0 + 1)) 30 || echo "   (no UFSD064I)"
sleep 3
for p in "a $dsa $sha_a" "b $dsb $sha_b" "c $dsc $sha_c"; do
    set -- $p
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "X-IBM-Data-Type: binary" \
        "$mvsmf/restfiles/ds/$2" > "$tmp/back.$1"
    check "image $1 unchanged after the run" "$3" "$(sha256sum < "$tmp/back.$1" | cut -d" " -f1)"
done

echo "== mounts from UFSDPRM"
# A mount at start-up makes its mount point on the root file system, which the
# root directory then shows as the root of the disk mounted on it.
curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restfiles/ds/SYS2.PARMLIB(UFSDPRM0)" > "$tmp/prm0"
{ cat "$tmp/prm0"
  echo "MOUNT    DSN($dsa)  PATH(/F2A)  MODE(RW)"
  echo "MOUNT    DSN($dsb)  PATH(/F2B)  MODE(RO)"
  echo "MOUNT    DSN($dsc)  PATH(/F2C)  MODE(RO)"
} > "$tmp/prmf"
curl -s -o /dev/null -w "   UFSDPRMF written, HTTP %{http_code}\n" -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
    -H "Content-Type: text/plain" -H "X-IBM-Data-Type: text" --data-binary @"$tmp/prmf" -X PUT \
    "$mvsmf/restfiles/ds/SYS2.PARMLIB(UFSDPRMF)"
restart_with() {
    local n
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 60 || die "UFSD did not stop"
    sleep 3
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD$1" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up"
}
restart_with ",M=UFSDPRMF"
console "" 60 | grep -a -E "UFSD(060|122|123|164|001)" | tail -12 | sed 's/^/   /'
check "the three disks mounted at start-up" 9 "$(console "" | grep -a -E "UFSD040I [0-9]+ FILESYSTEM" | tail -1 | sed 's/.*UFSD040I \([0-9]*\).*/\1/')"
list_check "start-up mount" "drwxrwxr-x 1000 100 2" "drwxrwxr-x 1000 100 2" "drwxr-xr-x 1001 200 2"
restart_with ""
curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -X DELETE "$mvsmf/restfiles/ds/SYS2.PARMLIB(UFSDPRMF)" || true

e1=$(console "" | grep -a -c -E "UFSD[0-9]{3}E|ABEND")
check "no UFSD error message and no abend on the console" 0 "$((e1 - e0))"

if [ "$fail" = 0 ]; then echo "RESULT f2read: PASSED"; else echo "RESULT f2read: FAILED"; fi
exit "$fail"
