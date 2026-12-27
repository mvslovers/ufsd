#!/bin/bash
# f2fmt.sh [--no-swap]
#
# STC test for UFSFMT writing format 2 (plan-2.0 step B.5, #237).  The host test
# (test/host/tstufsfm.c) formats RAM volumes; this one runs the real UFSFMT
# load module as a batch job against real BDAM data sets and then reads the
# result back three ways:
#
#   1. the job's listing and return code, for each of
#        default      no statements: format 2, 4096/1024, 16 MB groups
#        options      UID, GID, FRAGSIZE, GROUPSIZE, INODES
#        format 1     FORMAT 1, OWNER, GROUP: the V7 layout as before
#        refusals     FRAGSIZE 300, GROUPSIZE 32, UID on format 1, a bad number:
#                     return code 8, a message, and the data set is byte for byte
#                     what it was
#        existing     a second format without FORCE is refused, with FORCE it
#                     is written
#   2. the data set downloaded: the superblock, the root inode, and with
#      fsck_ffs (if there is one: FSCK=command, or the docker image
#      ufsd-utils-tools) a check that the image is clean
#   3. mounted by operator command on /F2N and read by TSTUFSFN
#      (test/mvs/tstufsfn.c): the root lists ".", ".." and "etc" and nothing else,
#      /etc/passwd and /etc/group are the minimal pair (#288), the owner is what
#      UID and GID said, and STATFS says what UFSFMT reported
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2fmt.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given the script stops UFSD, copies the modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/f2read.sh does.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[[ "${1:-}" = "--no-swap" ]] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/f2fmt.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access "IBMUSER.UFSFM.*"

stamp=$(date +%H%M%S)
dsns=()

cleanup() {
    echo "== cleanup"
    console "/F UFSD,UNMOUNT PATH=/F2N" 1 >/dev/null
    sleep 4
    for d in "${dsns[@]}"; do delete_ds "$d"; done
    rm -rf "$tmp"
}
trap cleanup EXIT

# fsck_ffs: FSCK, a local one, or the docker image of ufsd-utils
fsck_cmd=""
if [[ -n "${FSCK:-}" ]]; then fsck_cmd=$FSCK
elif command -v fsck_ffs >/dev/null 2>&1; then fsck_cmd=fsck_ffs
elif command -v docker >/dev/null 2>&1 && docker image inspect ufsd-utils-tools >/dev/null 2>&1; then
    fsck_cmd="docker"
fi
run_fsck() {   # run_fsck IMAGE   prints the output, returns fsck_ffs's exit code
    if [[ "$fsck_cmd" = docker ]]; then
        docker run --rm -v "$(dirname "$1")":/work ufsd-utils-tools fsck_ffs -n -f "/work/$(basename "$1")"
    else
        $fsck_cmd -n -f "$1"
    fi
}

if [[ "$swap" = 1 ]]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
e0=$(console "" | grep -a -c -E "UFSD[0-9]{3}E|ABEND")

# alloc DSN BLOCKS   a RECFM=U BLKSIZE=4096 data set of at least BLOCKS blocks.  A
# data set allocated where a deleted one lay still holds its blocks, a format
# 2 disk of an earlier run in this container: every first format below says
# FORCE, and says so in the listing (UFSFMT05W) when there was one.
alloc() {
    local dsn=$1 blocks=$2 tracks base
    local h=(-H "X-CSRF-ZOSMF-HEADER: 1")
    tracks=$(( (blocks + 3) / 4 ))
    base=$mvsmf/restfiles/ds/$dsn
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$base" || true
    curl -s -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
         -d "{\"dsorg\":\"PS\",\"alcunit\":\"TRK\",\"primary\":$tracks,\"secondary\":0,\"recfm\":\"U\",\"lrecl\":4096,\"blksize\":4096}" \
         -w "   allocate $dsn: $tracks tracks, HTTP %{http_code}\n" "$base"
}

# fmt NAME DSN "statements..."   run UFSFMT with the given SYSIN lines (separated by |)
fmt() {
    local name=$1 dsn=$2 sysin=$3
    {
        echo "//UFSFMT   JOB (ACCT),'FORMAT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
        echo "//FORMAT   EXEC PGM=UFSFMT"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
        echo "//DISKFILE DD  DISP=OLD,DSN=$dsn"
        echo "//SYSPRINT DD  SYSOUT=*"
        echo "//SYSTERM  DD  SYSOUT=*"
        if [[ -n "$sysin" ]]; then
            echo "//SYSIN    DD  *"
            echo "$sysin" | tr '|' '\n' | sed 's/^/   /'
            echo "/*"
        else
            echo "//SYSIN    DD  DUMMY"
        fi
        echo "//"
    } > "$tmp/$name.jcl"
    run_job "$name" "$tmp/$name.jcl" >/dev/null
}
sysprint() { cat "$tmp/$1".*.FORMAT.SYSPRINT.txt 2>/dev/null; }
systerm()  { cat "$tmp/$1".*.FORMAT.SYSTERM.txt 2>/dev/null; }
cc()       { sed -n 's/.*CC \([0-9]*\).*/\1/p' "$tmp/$1.job" | head -1; }

# getds DSN FILE   the data set, byte for byte
getds() {
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "X-IBM-Data-Type: binary" \
        "$mvsmf/restfiles/ds/$1" > "$2"
}
sha() { sha256sum < "$1" | cut -d" " -f1; }
# be32 FILE OFFSET
be32() { od -An -tu1 -j "$2" -N4 "$1" | awk '{print $1*16777216+$2*65536+$3*256+$4}'; }

# fsck_check LABEL IMAGE   the image, dots as ASCII, under fsck_ffs
fsck_check() {
    if [[ -z "$fsck_cmd" ]]; then echo "   (no fsck_ffs: $1 not checked)"; return; fi
    python3 -I "$here/f2ascii.py" "$2" "$2.ascii" || { check "$1: f2ascii" 0 1; return; }
    run_fsck "$2.ascii" > "$tmp/fsck.txt" 2>&1
    local rc=$?
    check "$1: fsck_ffs -n -f exit code" 0 "$rc"
    check "$1: fsck_ffs says nothing but its phases" 0 \
        "$(grep -a -v -E '^\*\* |^[0-9]+ files, |^$|not a character device|CONTINUE' "$tmp/fsck.txt" | wc -l)"
}

mount_check() {   # mount_check LABEL DSN
    local label=$1 dsn=$2 m0
    m0=$(count "UFSD060I MOUNTED $dsn ON /F2N")
    console "/F UFSD,MOUNT DSN=$dsn,PATH=/F2N" 1 >/dev/null
    wait_for "UFSD060I MOUNTED $dsn ON /F2N" $((m0 + 1)) 60 || echo "   (no UFSD060I)"
    check "$label: mounted read-only" 1 "$(console "" | grep -a -c -F "UFSD060I MOUNTED $dsn ON /F2N (RO)")"
}

echo "== case 1: no statements"
ds1=IBMUSER.UFSFM.T${stamp}A; dsns+=("$ds1")
alloc "$ds1" 1024
fmt c1 "$ds1" "FORCE"
cat "$tmp/c1.job"
check "default: return code" 0000 "$(cc c1)"
sysprint c1 | grep -a -E "UFSFMT(18|26|83|84|85|86|87|88|89)I" | sed 's/^/   /'
check "default: the listing says format 2" 1 "$(sysprint c1 | grep -a -c -F 'UFSFMT87I   Format  . . . . . 2 (4.4BSD UFS1)')"
check "default: the block and fragment size" 1 "$(sysprint c1 | grep -a -c -E 'UFSFMT18I Format 2 .*block size 4096, fragment size 1024, group size 16 MB')"
check "default: the parmlib line asks for MODE(RO), which is what UFSD mounts" 1 \
    "$(sysprint c1 | grep -a -c -F 'UFSFMT91I   MOUNT    DSN('"$ds1"') PATH(/your/mount/point) MODE(RO)')"
getds "$ds1" "$tmp/i1.img"
check "default: the superblock magic is at byte 9564" 72020 "$(be32 "$tmp/i1.img" 9564)"
check "default: the boot area is zero" 0 "$(head -c 8192 "$tmp/i1.img" | tr -d '\0' | wc -c)"
# the time of the root inode is the time of the job, seconds since 1970
rt=$(be32 "$tmp/i1.img" $(( $(be32 "$tmp/i1.img" 8208) * $(be32 "$tmp/i1.img" 8244) + 256 + 16 )))
now=$(date +%s)
check "default: the root inode has the time of the job (within a day of now)" 1 \
    "$(( rt > now - 86400 && rt < now + 86400 ))"
echo "   root time $rt, now $now"
fsck_check "default" "$tmp/i1.img"
mount_check "default" "$ds1"
echo "== TSTUFSFN (default)"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSFN --target env > "$tmp/mbt.txt" 2>&1
check "default: TSTUFSFN passed in batch and under TSO" 0 "$?"
sed -n '/TEST  *BATCH/,$p' "$tmp/mbt.txt"
job=$(sed -n 's/.*job \(MBTTEST JOB[0-9]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
set -- $job
curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
  python3 -c 'import json,sys
for f in json.load(sys.stdin):
    if f["ddname"] == "SYSPRINT" and f.get("stepname") == "B01": print(f["id"])' > "$tmp/id"
curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files/$(head -1 "$tmp/id")/records" > "$tmp/fn.txt"
grep -a -E "^FN|FAIL|passed|failed" "$tmp/fn.txt" | sed 's/^/   /'
want_free=$(sysprint c1 | sed -n 's/.*UFSFMT85I.*(\([0-9]*\) free blocks.*/\1/p')
got_free=$(sed -n 's/^FN STATFS [0-9]* [0-9]* \([0-9]*\) .*/\1/p' "$tmp/fn.txt" | tr -d '\r')
check "default: STATFS free blocks equal the UFSFMT report" "$want_free" "$got_free"
check "default: the root is owned by 0/0" "drwxr-xr-x 0 0" "$(sed -n 's/^FN ROOT //p' "$tmp/fn.txt" | tr -d '\r' | awk '{print $1, $2, $3}')"
u0=$(count "UFSD064I UNMOUNTING $ds1 FROM /F2N")
console "/F UFSD,UNMOUNT PATH=/F2N" 1 >/dev/null
wait_for "UFSD064I UNMOUNTING $ds1 FROM /F2N" $((u0 + 1)) 30 || echo "   (no UFSD064I)"
sleep 3

echo "== case 2: UID, GID, FRAGSIZE, GROUPSIZE, INODES"
ds2=IBMUSER.UFSFM.T${stamp}B; dsns+=("$ds2")
alloc "$ds2" 4096
fmt c2 "$ds2" "FORCE|UID 1000|GID 100|OWNER HERC01|GROUP STAFF|FRAGSIZE 2048|GROUPSIZE 8|INODES 2.0"
cat "$tmp/c2.job"
check "options: return code" 0000 "$(cc c2)"
sysprint c2 | grep -a -E "UFSFMT(18|72|83|84|88|89|86)I" | sed 's/^/   /'
check "options: fragment size in the listing" 1 "$(sysprint c2 | grep -a -c -E 'UFSFMT88I   Fragment size \. \. 2048')"
check "options: /etc is said, with the owner" 1 "$(sysprint c2 | grep -a -c -F 'UFSFMT72I /etc/passwd and /etc/group written: root and nobody, HERC01')"
check "options: owner in the listing" 1 "$(sysprint c2 | grep -a -c -F 'UFSFMT86I   Root owner  . . . uid 1000, gid 100')"
getds "$ds2" "$tmp/i2.img"
fsck_check "options" "$tmp/i2.img"
mount_check "options" "$ds2"
mbt test --mvs --only TSTUFSFN --target env > "$tmp/mbt.txt" 2>&1
check "options: TSTUFSFN passed" 0 "$?"
job=$(sed -n 's/.*job \(MBTTEST JOB[0-9]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
set -- $job
curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
  python3 -c 'import json,sys
for f in json.load(sys.stdin):
    if f["ddname"] == "SYSPRINT" and f.get("stepname") == "B01": print(f["id"])' > "$tmp/id"
curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files/$(head -1 "$tmp/id")/records" > "$tmp/fn.txt"
grep -a -E "^FN" "$tmp/fn.txt" | sed 's/^/   /'
check "options: the root is owned by 1000/100" "drwxr-xr-x 1000 100" "$(sed -n 's/^FN ROOT //p' "$tmp/fn.txt" | tr -d '\r' | awk '{print $1, $2, $3}')"
u0=$(count "UFSD064I UNMOUNTING $ds2 FROM /F2N")
console "/F UFSD,UNMOUNT PATH=/F2N" 1 >/dev/null
wait_for "UFSD064I UNMOUNTING $ds2 FROM /F2N" $((u0 + 1)) 30 || echo "   (no UFSD064I)"
sleep 3

echo "== case 3: FORMAT 1"
ds3=IBMUSER.UFSFM.T${stamp}C; dsns+=("$ds3")
alloc "$ds3" 1280
fmt c3 "$ds3" "FORCE|FORMAT 1|OWNER IBMUSER|GROUP ADMIN"
cat "$tmp/c3.job"
check "format 1: return code" 0000 "$(cc c3)"
check "format 1: the listing says format 1" 1 "$(sysprint c3 | grep -a -c -F 'UFSFMT87I   Format  . . . . . 1 (V7)')"
check "format 1: the start says it asked for it" 1 "$(sysprint c3 | grep -a -c -E 'UFSFMT18I Format 1 \(V7\), as FORMAT 1 asked')"
getds "$ds3" "$tmp/i3.img"
check "format 1: the boot block is there (type 2, complement)" "0 2 255 253" \
    "$(od -An -tu1 -N4 "$tmp/i3.img" | awk '{print $1, $2, $3, $4}')"
check "format 1: no format 2 magic" 0 "$(be32 "$tmp/i3.img" 9564)"

echo "== case 4: refusals leave the data set as it was"
before=$(sha "$tmp/i1.img")
refuse() {   # refuse NAME "statements" MESSAGE
    fmt "$1" "$ds1" "$2"
    check "refusal ($2): return code" 0008 "$(cc "$1")"
    check "refusal ($2): $3" 1 "$(systerm "$1" | grep -a -c -F "$3")"
    getds "$ds1" "$tmp/back.img"
    check "refusal ($2): the data set is unchanged" "$before" "$(sha "$tmp/back.img")"
}
refuse r1 "FORCE|FRAGSIZE 300" "UFSFMT102E"
refuse r2 "FORCE|GROUPSIZE 32" "UFSFMT105E"
refuse r4 "FORCE|FORMAT 1|UID 5" "UFSFMT104E UID IS A STATEMENT OF FORMAT 2"
refuse r5 "FORCE|UID 4294967296" "UFSFMT101E"
refuse r6 "FORCE|FORMAT 3" "UFSFMT100E"
refuse r7 "FORCE|INODES 50.0" "UFSFMT105E"
refuse r8 "FORCE|BLKSIZE 2048" "UFSFMT01E"

echo "== case 5: a format 2 disk is not overwritten without FORCE"
fmt e1 "$ds1" ""
check "existing: return code" 0008 "$(cc e1)"
check "existing: the message names format 2" 1 "$(systerm e1 | grep -a -c -F 'UFSFMT05E DATASET ALREADY CONTAINS A UFS370 FILESYSTEM OF FORMAT 2')"
getds "$ds1" "$tmp/back.img"
check "existing: the data set is unchanged" "$before" "$(sha "$tmp/back.img")"
fmt e2 "$ds1" "FORCE|UID 7|GID 8"
check "existing with FORCE: return code" 0000 "$(cc e2)"
check "existing with FORCE: the warning says format 2" 1 "$(systerm e2 | grep -a -c -F 'UFSFMT05W OVERWRITING AN EXISTING UFS370 FILESYSTEM OF FORMAT 2')"
getds "$ds1" "$tmp/back.img"
fsck_check "overwritten" "$tmp/back.img"

e1=$(console "" | grep -a -c -E "UFSD[0-9]{3}E|ABEND")
check "no UFSD error message and no abend on the console" 0 "$((e1 - e0))"

if [[ "$fail" = 0 ]]; then echo "RESULT f2fmt: PASSED"; else echo "RESULT f2fmt: FAILED"; fi
exit "$fail"
