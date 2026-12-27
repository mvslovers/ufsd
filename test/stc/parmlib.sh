#!/bin/bash
# parmlib.sh [--no-swap]
#
# STC test of the two places UFSD reads a data set without stdio (#339):
# DD:UFSDPRM (ufsd#cfi.c, BSAM) and the load of UFSDSVC (ufsd#svc.c).
#
#   1. The same member as FB 80, F 80, VB 255, V 255, U and VB 1000 with a
#      comment that ends past column 511, and as a concatenation of two FB
#      data sets (the first with the larger block size): each start says UFSD040I 2 FILESYSTEM(S) MOUNTED and exactly
#      one UFSD104W, for the one unknown statement.
#      U with a block of exactly the block size and with BLKSIZE=32760 reads
#      the same.  A U block longer than the block size is UFSD106E: one byte
#      longer, and in a concatenation U 80 + U 800, where it would cut the
#      OWNER off a MOUNT.
#   2. An empty member and DD DUMMY: UFSD105W.  A member that is not there:
#      UFSD100W.  A read error (a concatenation with the smaller block size
#      first, so that a block of the second data set does not fit): UFSD106E.
#      Each time the start ends, UFSD061E, no abend.
#   3. UFSDSVC not in STEPLIB: UFSD027E, the start ends, and the next start
#      finds no CSA or SSCT to reclaim.
#   4. UFSDSVC in the link list only: UFSD027E, the start is still refused.
#   5. No STEPLIB at all, UFSD and UFSDSVC in the link list: UFSD starts and
#      refuses to load the routine (UFSD027E): LOAD with no DCB would have
#      taken it from the link list.
#
# Throwaway container only: it writes SYS2.LINKLIB and SYS2.PROCLIB.  The
# environment is the one `mvsce-target up` / `mvsce-target status NAME`
# prints; nothing is read from ~/.mbt/targets.toml.  Run it from the
# repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/parmlib.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD and copies the modules from
# UFSD.DEV.LINKLIB into the library the started task runs from.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/parmlib.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access IBMUSER.UFSPRM.ROOT IBMUSER.UFSPRM.DATA

q=IBMUSER.UFSPRM
linklib=SYS2.LINKLIB          # in the link list of MVS/CE and TK5
h=(-H "X-CSRF-ZOSMF-HEADER: 1")

rest() { curl -s -u "$mauth" "${h[@]}" "$@"; }

alloc_pds() {   # alloc_pds DSN RECFM LRECL BLKSIZE
    delete_ds "$1"
    rest -o /dev/null -H "Content-Type: application/json" -X POST \
        -d "{\"dsorg\":\"PO\",\"dirblk\":2,\"alcunit\":\"TRK\",\"primary\":1,\"secondary\":1,\"recfm\":\"$2\",\"lrecl\":$3,\"blksize\":$4}" \
        "$mvsmf/restfiles/ds/$1"
}

put_member() {   # put_member DSN MEMBER FILE
    local rc
    rc=$(rest -o /dev/null -w "%{http_code}" -H "Content-Type: text/plain" \
         --data-binary @"$3" -X PUT "$mvsmf/restfiles/ds/$1($2)")
    case "$rc" in 2??) ;; *) die "cannot write $1($2): HTTP $rc" ;; esac
}

# hasp NAME   the line JES writes when the started task NAME ends
hasp() { printf 'HASP395 %-8s ENDED' "$1"; }

# snapshot   remember where the console log ends now
snapshot() { mark=$(console "" | wc -l); }

# got PATTERN...   how many lines after the snapshot hold one of the patterns
got() {
    local p args=()
    for p in "$@"; do args+=(-e "$p"); done
    console "" | tail -n +$((mark + 1)) | grep -a -c -F "${args[@]}"
}

# stop NAME   P NAME of a server started here, and wait for its end
stop() {
    local n
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P $1" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 90 || die "$1 did not stop"
    sleep 3
}

# start_ready LABEL START   S START must come up, mount two file systems and
# say one UFSD104W; then it is stopped again
start_ready() {
    local label=$1 n
    snapshot
    n=$(count "UFSD001I UFSD ")
    console "/S $2" 1 >/dev/null
    if ! wait_for "UFSD001I UFSD " $((n + 1)) 90; then
        check "$label: UFSD comes up" 1 0
        console "" | grep -a -E "UFSD[0-9]{3}" | tail -8
        return
    fi
    sleep 2
    check "$label: 2 file systems mounted" 1 "$(got 'UFSD040I 2 FILESYSTEM(S) MOUNTED')"
    check "$label: UFSD104W for the one unknown statement" 1 "$(got UFSD104W)"
    check "$label: no UFSD100W, UFSD105W, UFSD061E" 0 \
        "$(got UFSD100W UFSD105W UFSD061E)"
    stop "${2%%,*}"
}

# start_ends LABEL START MSG   S START must say MSG and end without abend
start_ends() {
    local label=$1 msg=$3 end e
    end=$(hasp "${2%%,*}")
    snapshot
    e=$(count "$end")
    console "/S $2" 1 >/dev/null
    if ! wait_for "$end" $((e + 1)) 90; then
        check "$label: the start ends" 1 0
        console "" | grep -a -E "UFSD[0-9]{3}" | tail -8
        return
    fi
    sleep 2
    check "$label: $msg" 1 "$(got "$msg")"
    check "$label: UFSD did not come up, no abend" 0 "$(got 'UFSD001I UFSD ' IEA995I)"
}

# ---- the data sets ------------------------------------------------------------

cat > "$tmp/base" <<EOF
/* parmlib.sh */
ROOT     DSN($q.ROOT)
MOUNT    DSN($q.DATA)   PATH(/data)   MODE(RW)

FROBNICATE
EOF

cleanup() {
    echo "== cleanup"
    for d in ROOT DATA FB F VB V VBL U CC1 CC2 CC3 CC4 W U1 U2; do delete_ds "$q.$d"; done
    delete_ds "$linklib(UFSD)"
    delete_ds "$linklib(UFSDSVC)"
    delete_ds "SYS2.PROCLIB(UFSDCC)"
    delete_ds "SYS2.PROCLIB(UFSDCCR)"
    delete_ds "SYS2.PROCLIB(UFSDNOSL)"
    for m in UFSDUU UFSDU100 UFSDU99 UFSDUMAX; do
        delete_ds "SYS2.PROCLIB($m)"
    done
    rm -rf "$tmp"
}
trap cleanup EXIT

[ "$swap" = 1 ] && { echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib"; stc_stop; stc_copy; }
stc_stop

echo "== two disks of format 2"
for d in ROOT DATA; do
    delete_ds "$q.$d"
    rest -o /dev/null -H "Content-Type: application/json" -X POST \
        -d '{"dsorg":"PS","alcunit":"TRK","primary":128,"secondary":0,"recfm":"U","lrecl":4096,"blksize":4096}' \
        "$mvsmf/restfiles/ds/$q.$d"
done
{
    echo "//PRMFMT   JOB (ACCT),'FORMAT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    for d in ROOT DATA; do
        printf '//%-8s EXEC PGM=UFSFMT\n' "$d"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
        echo "//DISKFILE DD  DISP=OLD,DSN=$q.$d"
        echo "//SYSPRINT DD  SYSOUT=*"
        echo "//SYSTERM  DD  SYSOUT=*"
        echo "//SYSIN    DD  *"
        echo "   FORCE"
        echo "   GROUPSIZE 1"
        echo "/*"
    done
    echo "//"
} > "$tmp/fmt.jcl"
run_job fmt "$tmp/fmt.jcl" >/dev/null
job_ok fmt || die "the format job failed: $(cat "$tmp/fmt.job") $(cat "$tmp"/fmt.*.SYSTERM.txt)"

echo "== the member in each record format"
alloc_pds "$q.FB"  FB 80 3120
alloc_pds "$q.F"   F  80 80
alloc_pds "$q.VB"  VB 251 255
alloc_pds "$q.V"   V  251 255
alloc_pds "$q.U"   U  0 80
for d in FB F VB V; do put_member "$q.$d" P "$tmp/base"; done

# U: IEBGENER writes each 80 byte record of the FB member as a block
cat > "$tmp/u.jcl" <<JCL
//PRMU     JOB (ACCT),'U MEMBER',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//GEN      EXEC PGM=IEBGENER
//SYSPRINT DD  SYSOUT=*
//SYSIN    DD  DUMMY
//SYSUT1   DD  DISP=SHR,DSN=$q.FB(P)
//SYSUT2   DD  DISP=SHR,DSN=$q.U(P),
//             DCB=(RECFM=U,BLKSIZE=80)
//
JCL
run_job u "$tmp/u.jcl" >/dev/null
job_ok u || die "the U member job failed: $(cat "$tmp/u.job")"

# VB 1000: a comment whose end is in column 600, ahead of the statements.
# Read as fgets() read it, the rest of the line is a line of its own and
# ends the comment.
alloc_pds "$q.VBL" VB 1000 1004
{ printf '/*%598s*/\n' ''; cat "$tmp/base"; } > "$tmp/long"
put_member "$q.VBL" P "$tmp/long"

# a concatenation: the ROOT in the first data set, the rest in the second.
# The first has the larger block size, as BSAM asks of like data sets.
alloc_pds "$q.CC1" FB 80 3120
alloc_pds "$q.CC2" FB 80 800
head -2 "$tmp/base" > "$tmp/cc1"
tail -n +3 "$tmp/base" > "$tmp/cc2"
put_member "$q.CC1" P "$tmp/cc1"
put_member "$q.CC2" P "$tmp/cc2"

# The other way round for the read error: the first data set has the block size
# 800, the block of the second one is longer than that.
alloc_pds "$q.CC3" FB 80 800
alloc_pds "$q.CC4" FB 80 3120
{ for i in $(seq 1 15); do echo "/* filler $i */"; done; cat "$tmp/cc2"; } \
    > "$tmp/cc4"
put_member "$q.CC3" P "$tmp/cc1"
put_member "$q.CC4" P "$tmp/cc4"

# U blocks longer than 80: the records of an FB 100 member, the MOUNT with its
# OWNER past column 80.  Ahead of them in U1 the ROOT in blocks of 80.
alloc_pds "$q.W"  FB 100 100
alloc_pds "$q.U1" U  0 80
alloc_pds "$q.U2" U  0 800
printf '%-80s%s\n%s\n' "MOUNT    DSN($q.DATA)   PATH(/data)   MODE(RW)" \
    "OWNER(IBMUSER)" "FROBNICATE" > "$tmp/wide"
put_member "$q.W" P "$tmp/wide"
cat > "$tmp/uu.jcl" <<JCL
//PRMUU    JOB (ACCT),'U MEMBERS',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//GEN1     EXEC PGM=IEBGENER
//SYSPRINT DD  SYSOUT=*
//SYSIN    DD  DUMMY
//SYSUT1   DD  DISP=SHR,DSN=$q.CC1(P)
//SYSUT2   DD  DISP=SHR,DSN=$q.U1(P),
//             DCB=(RECFM=U,BLKSIZE=80)
//GEN2     EXEC PGM=IEBGENER
//SYSPRINT DD  SYSOUT=*
//SYSIN    DD  DUMMY
//SYSUT1   DD  DISP=SHR,DSN=$q.W(P)
//SYSUT2   DD  DISP=SHR,DSN=$q.U2(P),
//             DCB=(RECFM=U,BLKSIZE=800)
//
JCL
run_job uu "$tmp/uu.jcl" >/dev/null
job_ok uu || die "the U member job failed: $(cat "$tmp/uu.job")"

u_proc() {   # u_proc NAME DD-OPERANDS...   each one data set of UFSDPRM
    local name=$1 dd=UFSDPRM d
    shift
    {
        echo "//$name PROC"
        echo "//UFSD     EXEC PGM=UFSD,REGION=4M,TIME=1440"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
        for d in "$@"; do
            printf '//%-8s DD  DISP=SHR,%s\n' "$dd" "$d"
            dd=
        done
        echo "//SYSUDUMP DD  SYSOUT=*"
    } > "$tmp/$name"
    put_member SYS2.PROCLIB "$name" "$tmp/$name"
}
# The block size of the DD overrides the one of the data set.
u_proc UFSDUU   "DSN=$q.U1(P)" "DSN=$q.U2(P)"
u_proc UFSDU100 "DSN=$q.U1(P),DCB=BLKSIZE=100" "DSN=$q.U2(P)"
u_proc UFSDU99  "DSN=$q.U1(P),DCB=BLKSIZE=99" "DSN=$q.U2(P)"
u_proc UFSDUMAX "DSN=$q.U1(P),DCB=BLKSIZE=32760" "DSN=$q.U2(P)"

concat_proc() {   # concat_proc NAME DSN1 DSN2
    cat > "$tmp/$1" <<EOF
//$1 PROC
//UFSD     EXEC PGM=UFSD,REGION=4M,TIME=1440
//STEPLIB  DD  DISP=SHR,DSN=$loadlib
//UFSDPRM  DD  DISP=SHR,DSN=$2(P)
//         DD  DISP=SHR,DSN=$3(P)
//SYSUDUMP DD  SYSOUT=*
EOF
    put_member SYS2.PROCLIB "$1" "$tmp/$1"
}
concat_proc UFSDCC  "$q.CC1" "$q.CC2"
concat_proc UFSDCCR "$q.CC3" "$q.CC4"

echo "== 1. the record formats"
for d in FB F VB V U VBL; do
    start_ready "$d" "UFSD,M=P,D='$q.$d'"
done
start_ready "concatenation" UFSDCC
start_ready "U, a block of the block size" UFSDU100
start_ready "U, BLKSIZE=32760" UFSDUMAX

echo "== 2. nothing to read"
: > "$tmp/empty"
put_member "$q.FB" EMPTY "$tmp/empty"
start_ends "empty member" "UFSD,M=EMPTY,D='$q.FB'" UFSD105W
start_ends "DD DUMMY" "UFSD,M=P,D='NULLFILE'" UFSD105W
start_ends "no such member" "UFSD,M=NOSUCH,D='$q.FB'" UFSD100W
start_ends "read error" UFSDCCR UFSD106E
start_ends "U, a block one byte too long" UFSDU99 UFSD106E
start_ends "U 80 + U 800" UFSDUU UFSD106E

echo "== 3. UFSDSVC not in STEPLIB"
put_member "$q.FB" P "$tmp/base"
delete_ds "$loadlib(UFSDSVC)"
# This path of the start cleans up without a message of its own; that the CSA
# and the SSCT are gone is what the next start shows: nothing to reclaim.
start_ends "no UFSDSVC" "UFSD,M=P,D='$q.FB'" UFSD027E

echo "== 4. UFSDSVC in the link list only"
cat > "$tmp/lnk.jcl" <<JCL
//PRMLNK   JOB (ACCT),'LINKLIST',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//COPY     EXEC PGM=IEBCOPY
//SYSPRINT DD  SYSOUT=*
//IN       DD  DSN=UFSD.DEV.LINKLIB,DISP=SHR
//OUT      DD  DSN=$linklib,DISP=SHR
//SYSIN    DD  *
  COPY INDD=((IN,R)),OUTDD=OUT
  SELECT MEMBER=(UFSD,UFSDSVC)
/*
//
JCL
run_job lnk "$tmp/lnk.jcl" >/dev/null
job_ok lnk || die "the copy into $linklib failed: $(cat "$tmp/lnk.job")"
start_ends "link list only" "UFSD,M=P,D='$q.FB'" UFSD027E
check "the failed start before left nothing to reclaim (no UFSD004I, 155W, 002E)" \
    0 "$(got UFSD004I UFSD155W UFSD002E)"

echo "== 5. no STEPLIB, UFSD and UFSDSVC in the link list"
cat > "$tmp/nosl" <<EOF
//UFSDNOSL PROC
//UFSD     EXEC PGM=UFSD,REGION=4M,TIME=1440
//UFSDPRM  DD  DISP=SHR,DSN=$q.FB(P)
//SYSUDUMP DD  SYSOUT=*
EOF
put_member SYS2.PROCLIB UFSDNOSL "$tmp/nosl"
snapshot
e=$(count 'HASP395 UFSDNOSL ENDED')
console "/S UFSDNOSL" 1 >/dev/null
wait_for 'HASP395 UFSDNOSL ENDED' $((e + 1)) 90 || console "" | tail -5
sleep 2
check "no STEPLIB: UFSD027E" 1 "$(got UFSD027E)"
check "no STEPLIB: it did not come up, no abend" 0 "$(got 'UFSD001I UFSD ' IEA995I)"

# back to the library the started task runs from
[ "$swap" = 1 ] && stc_copy

if [ "$fail" = 0 ]; then echo "== all checks passed"; else echo "== a check FAILED"; fi
exit "$fail"
