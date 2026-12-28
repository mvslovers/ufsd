#!/bin/bash
# f2write.sh [--no-swap]
#
# STC test for writing format 2 (4.4BSD UFS1) disks (plan-2.0 step B, #235).  The
# host test (test/host/tstufsw2.c) writes images in RAM and lets fsck_ffs judge
# them; this one writes real BDAM data sets through the running server and lets
# fsck_ffs judge what it downloads, unchanged:
#
#   1. two images that makefs wrote, with their names in EBCDIC and without
#      cluster maps, are loaded byte for byte into RECFM=U BLKSIZE=4096 data sets
#         test/host/data/ufs1-wtest.ebcdic.img.gz    8 MB, one cylinder group
#         test/host/data/ufs1-wmulti.ebcdic.img.gz   40 MB, two cylinder groups
#   2. they are mounted by operator command on /F2A and /F2B, read/write
#      (no UFSD164I: the server writes them)
#   3. TSTUFSWR (test/mvs/tstufswr.c) creates, grows, truncates, renames and
#      removes files and directories on both, fills them until "no space", gives
#      half back, and reads everything back
#   4. both are unmounted (the superblock says clean), the data sets are
#      downloaded, "." and ".." are turned into the ASCII entries fsck_ffs looks
#      for (ebcdicdots.py --ascii; every other name is opaque bytes to it) and
#      `fsck_ffs -n -f` must end with exit 0 and print nothing but its banner;
#      `-y -f` run twice on a copy must change nothing
#   5. no UFSD error message on the console meanwhile
#
# fsck_ffs comes from FSCK_CMD (a command that takes the fsck_ffs arguments and a
# path) or, by default, from the Docker image FSCK_IMAGE (default ufsd-utils-tools:
# any image with NetBSD's fsck_ffs on its PATH).
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2write.sh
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
tmp=$(mktemp -d "${TMPDIR:-/tmp}/f2write.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access "IBMUSER.UFS1.*"

dsa=IBMUSER.UFS1.W$(date +%H%M%S)A
dsb=IBMUSER.UFS1.W$(date +%H%M%S)B

cleanup() {
    echo "== cleanup"
    console "/F UFSD,UNMOUNT PATH=/F2A" 1 >/dev/null
    console "/F UFSD,UNMOUNT PATH=/F2B" 1 >/dev/null
    sleep 4
    delete_ds "$dsa"
    delete_ds "$dsb"
    rm -rf "$tmp"
}
trap cleanup EXIT

fsck() {   # fsck FLAGS FILE: fsck_ffs on a file of $tmp
    if [ -n "${FSCK_CMD:-}" ]; then
        $FSCK_CMD "$1" -f "$tmp/$2"
    else
        docker run --rm -v "$tmp":/img "${FSCK_IMAGE:-ufsd-utils-tools}" fsck_ffs "$1" -f "/img/$2"
    fi
}

for f in ufs1-wtest ufs1-wmulti; do
    [ -f "$data/$f.ebcdic.img.gz" ] || die "$data/$f.ebcdic.img.gz is missing"
    gzip -dc "$data/$f.ebcdic.img.gz" > "$tmp/$f.img"
done

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
console "" | grep -a -E "UFSD00[01]I" | tail -2
e0=$(console "" | grep -a -c -E "UFSD[0-9]{3}E|ABEND")

echo "== load the images"
put_image "$tmp/ufs1-wtest.img" "$dsa"
put_image "$tmp/ufs1-wmulti.img" "$dsb"

echo "== mount read/write"
w0=$(count "UFSD164I")
m0=$(count "UFSD060I MOUNTED $dsa ON /F2A")
console "/F UFSD,MOUNT DSN=$dsa,PATH=/F2A,MODE=RW" 1 >/dev/null
wait_for "UFSD060I MOUNTED $dsa ON /F2A" $((m0 + 1)) 60 || echo "   (no UFSD060I for /F2A)"
m0=$(count "UFSD060I MOUNTED $dsb ON /F2B")
console "/F UFSD,MOUNT DSN=$dsb,PATH=/F2B,MODE=RW" 1 >/dev/null
wait_for "UFSD060I MOUNTED $dsb ON /F2B" $((m0 + 1)) 60 || echo "   (no UFSD060I for /F2B)"
check "/F2A mounted (UFSD060I)" 1 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsa ON /F2A")"
check "/F2B mounted (UFSD060I)" 1 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsb ON /F2B")"
check "/F2A mounted read/write" 0 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsa ON /F2A (RO)")"
check "/F2B mounted read/write" 0 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsb ON /F2B (RO)")"
check "no UFSD164I (read-only fallback)" 0 "$(( $(count "UFSD164I") - w0 ))"

echo "== TSTUFSWR"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
MBT_TEST_TIMEOUT=${MBT_TEST_TIMEOUT:-900} mbt test --mvs --only TSTUFSWR --target env > "$tmp/mbt.txt" 2>&1
mrc=$?
sed -n '/TEST  *BATCH/,$p' "$tmp/mbt.txt"
[ "$mrc" = 0 ] || tail -15 "$tmp/mbt.txt"
job=$(sed -n 's/.*job \(MBTTEST JOB[0-9]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
check "TSTUFSWR passed in batch" 0 "$mrc"
if [ -n "$job" ]; then
    set -- $job
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin):
    if f["ddname"] == "SYSPRINT" and f.get("stepname") == "B01": print(f["id"])' > "$tmp/id"
    id=$(head -1 "$tmp/id")
    if [ -n "$id" ]; then
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files/$id/records" > "$tmp/listing.txt"
        grep -a -E "FAIL|passed|failed|TSTUFSWR" "$tmp/listing.txt" | sed 's/^/   /'
    fi
fi
# TSTUFSWR ends with 0 without doing anything when /F2A is not there
check "TSTUFSWR wrote /F2A and /F2B" 2 \
    "$(tr -d '\r' < "$tmp/listing.txt" 2>/dev/null | grep -a -c -E '^TSTUFSWR: /F2[AB] *$')"

echo "== unmount, download, fsck_ffs"
for p in "a $dsa /F2A" "b $dsb /F2B"; do
    set -- $p
    u0=$(count "UFSD064I UNMOUNTING $2 FROM $3")
    console "/F UFSD,UNMOUNT PATH=$3" 1 >/dev/null
    wait_for "UFSD064I UNMOUNTING $2 FROM $3" $((u0 + 1)) 60 || echo "   (no UFSD064I)"
done
sleep 4
n=0; bad=0
for p in "a $dsa" "b $dsb"; do
    set -- $p
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "X-IBM-Data-Type: binary" \
        "$mvsmf/restfiles/ds/$2" > "$tmp/back.$1.img"
    python3 -I "$data/ebcdicdots.py" --ascii "$tmp/back.$1.img" | sed 's/^/   /'
    out=$(fsck -n "back.$1.img" 2>&1); rc=$?
    msgs=$(printf '%s\n' "$out" | grep -a -v -e '^\*\* ' -e 'is not a character device' \
           -e '^CONTINUE' -e '^[0-9]* files, ' -e '^$' || true)
    printf '%s\n' "$out" | tail -2 | sed 's/^/   /'
    check "image $1: fsck_ffs -n -f exit code" 0 "$rc"
    check "image $1: fsck_ffs printed no message" "" "$msgs"
    cp "$tmp/back.$1.img" "$tmp/copy.$1.img"
    a=$(sha256sum < "$tmp/copy.$1.img" | cut -d" " -f1)
    fsck -y "copy.$1.img" >/dev/null 2>&1
    fsck -y "copy.$1.img" >/dev/null 2>&1
    check "image $1: fsck_ffs -y -f twice changes nothing" "$a" "$(sha256sum < "$tmp/copy.$1.img" | cut -d" " -f1)"
done

e1=$(console "" | grep -a -c -E "UFSD[0-9]{3}E|ABEND")
check "no UFSD error message and no abend on the console" 0 "$((e1 - e0))"

if [ "$fail" = 0 ]; then echo "RESULT f2write: PASSED"; else echo "RESULT f2write: FAILED"; fi
exit "$fail"
