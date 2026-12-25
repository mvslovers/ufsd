#!/bin/bash
# dupmount.sh [--no-swap]
#
# STC test for the second mount of one data set (#411).  The host test
# (test/mvs/tstufsmp.c) calls ufsd_mount_dsn_busy() itself, so it stays green
# when the call in ufsd_disk_mount_dyn() (src/ufsd#ini.c) is dropped.  This one
# goes through the running server: it formats a new disk, defines a catalog
# alias for it, and mounts the two names through the operator command and
# through the MOUNT statements of a configuration member.
#
#   operator command
#     1. /DUPA read/write, then /DUPB read/write       refused (UFSD184E)
#     2. /DUPB read-only                               refused
#     3. /DUPB read/write by the alias                 refused
#     4. /DUPA still writes and reads
#     5. UNMOUNT, /DUPA read-only                      mounted
#     6. /DUPB read/write                              refused
#     7. a batch job still reads the data set (DISP=SHR)
#     8. /DUPB read/write by the alias                 refused
#     9. /DUPB read-only                               mounted
#    10. the root data set read-only                   refused
#    11. both unmounted, read/write again              mounted
#   configuration member
#    12. four MOUNT statements: the first stays, the three after it are
#        refused and UFSD comes up
#
# Step 7 comes before step 8 on purpose.  A read/write request by the alias is
# refused only after its DISP=OLD allocation, and the data set then stays
# exclusive to UFSD until /DUPA is unmounted.
#
# A server built without the check fails steps 1-3, 6-8, 10 and 12.  Run both
# builds and keep the output.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints (MBT_TARGET_*, MVSCE_TARGET_NAME); nothing
# is read from ~/.mbt/targets.toml, so no real system can be reached by
# accident.  Deploy the build under test first:
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/dupmount.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules
# from UFSD.DEV.LINKLIB into the library the started task runs from
# (MVSLOVER.UFSD.LOADLIB), and starts it again.  It prints the startup banner
# (version and commit of the build that runs).  It restarts UFSD for step 12
# and once more, with the default member, at the end.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

die() { echo "dupmount: $*" >&2; exit 2; }

[ -n "${MVSCE_TARGET_NAME:-}" ] ||
    die "MVSCE_TARGET_NAME is not set: run it in the environment of a throwaway container"
for v in MBT_TARGET_MVSMF_URL MBT_TARGET_MVSMF_USER MBT_TARGET_MVSMF_PASSWORD \
         MBT_TARGET_HERCULES_URL MBT_TARGET_HERCULES_USER MBT_TARGET_HERCULES_PASSWORD \
         MBT_TARGET_HLQ; do
    [ -n "${!v:-}" ] || die "$v is not set"
done

mvsmf="$MBT_TARGET_MVSMF_URL/zosmf"
mauth="$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD"
hauth="$MBT_TARGET_HERCULES_USER:$MBT_TARGET_HERCULES_PASSWORD"
loadlib=MVSLOVER.UFSD.LOADLIB
parmlib=SYS2.PARMLIB
member=UFSDPRMD
stamp=$(date +%H%M%S)
# Short names: the MODIFY buffer holds 63 characters, and what is cut off the
# end is MODE=RW.  The console folds the paths to upper case.
dsn="$MBT_TARGET_HLQ.UFSDUP.T$stamp"
alias="$MBT_TARGET_HLQ.UFSDUP.A$stamp"
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/dupmount.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# ---- console ----------------------------------------------------------

# console "COMMAND"   send an operator command (no command: only fetch)
console() {
    local cmd
    cmd=$(python3 -c 'import sys,urllib.parse; print(urllib.parse.quote(sys.argv[1]))' "${1:-}")
    curl -s -u "$hauth" \
        "$MBT_TARGET_HERCULES_URL/cgi-bin/tasks/syslog?command=$cmd&msgcount=${2:-4000}" |
        sed 's/<[^>]*>//g' | grep -a -v '^\s*$'
}

# count PATTERN       how often the console log holds a line with PATTERN
count() { console "" | grep -a -c -F -- "$1"; }

# wait_for PATTERN N SECONDS   until the log holds at least N such lines
wait_for() {
    local pat=$1 n=$2 t=$3 i
    for ((i = 0; i < t; i++)); do
        [ "$(count "$pat")" -ge "$n" ] && return 0
        sleep 1
    done
    return 1
}

# ---- mvsMF ------------------------------------------------------------

mf() { curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$@"; }

# run_job NAME FILE   submit, wait for the output, print "CC nnnn"; the spool
# goes to $tmp/NAME.*
run_job() {
    local name=$1 jcl=$2 resp jobname jobid st=""
    resp=$(mf -H "Content-Type: text/plain" --data-binary @"$jcl" -X PUT "$mvsmf/restjobs/jobs") || return 1
    jobname=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobname"])') || return 1
    jobid=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobid"])') || return 1
    for ((i = 0; i < 60; i++)); do
        st=$(mf "$mvsmf/restjobs/jobs/$jobname/$jobid" |
             python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))')
        case "$st" in OUTPUT*) break ;; esac
        sleep 2
    done
    mf "$mvsmf/restjobs/jobs/$jobname/$jobid/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"], f.get("stepname","-"))' |
    while read -r id dd step; do
        mf "$mvsmf/restjobs/jobs/$jobname/$jobid/files/$id/records" > "$tmp/$name.$id.$step.$dd.txt"
    done
    echo "$jobname $jobid $st" | tee "$tmp/$name.job"
}

# job_ok NAME   the last job ended with CC 0000
job_ok() { grep -q 'CC 0000' "$tmp/$1.job"; }

check() {   # check "text" WANT GOT
    if [ "$2" = "$3" ]; then
        echo "PASS  $1 (want $2, got $3)"
    else
        echo "FAIL  $1 (want $2, got $3)"
        fail=1
    fi
}

# restart "START COMMAND"   stop UFSD, run $between, start it again
restart() {
    local n
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 60 || die "UFSD did not stop"
    sleep 3
    [ -z "${between:-}" ] || $between
    n=$(count "UFSD001I UFSD ")
    console "$1" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up"
}

# ---- swap in the build under test --------------------------------------

copy_modules() {
    cat > "$tmp/swap.jcl" <<EOF
//UFSSWAP  JOB (ACCT),'SWAP UFSD',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//COPY     EXEC PGM=IEBCOPY
//SYSPRINT DD  SYSOUT=*
//IN       DD  DSN=UFSD.DEV.LINKLIB,DISP=SHR
//OUT      DD  DSN=$loadlib,DISP=OLD
//SYSIN    DD  *
  COPY INDD=((IN,R)),OUTDD=OUT
  SELECT MEMBER=UFSD
  SELECT MEMBER=UFSDSSIR
  SELECT MEMBER=UFSDCLNP
  SELECT MEMBER=UFSFMT
/*
//
EOF
    run_job swap "$tmp/swap.jcl" >/dev/null
    job_ok swap || die "the copy job failed: $(cat "$tmp/swap.job")"
}

if [ "$swap" = 1 ]; then
    echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib, start UFSD"
    between=copy_modules restart "/S UFSD"
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
console "" | grep -a -E "UFSD00[01]I" | tail -2

# The root data set, as the start reported it.
root=$(console "" | grep -a -F " ON / (ROOT)" | tail -1 | sed 's/.*UFSD060I MOUNTED \([^ ]*\) .*/\1/')
[ -n "$root" ] || die "no UFSD060I line for the root"

# ---- the disk and its alias ---------------------------------------------

# FORCE: a deleted disk leaves its boot block behind, and the new data set
# may be given the same tracks; UFSFMT would call it a filesystem (UFSFMT05E).
cat > "$tmp/format.jcl" <<EOF
//UFSDPFMT JOB (ACCT),'DUPMOUNT',CLASS=A,MSGCLASS=H
//ALLOC    EXEC PGM=IEFBR14
//DISKFILE DD  DSN=$dsn,DISP=(NEW,CATLG),UNIT=SYSDA,
//             SPACE=(4096,64),DCB=(DSORG=PS,RECFM=U,BLKSIZE=4096)
//FORMAT   EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=$loadlib
//DISKFILE DD  DISP=OLD,DSN=$dsn
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   BLKSIZE  4096
   FORCE
/*
//ALIAS    EXEC PGM=IDCAMS
//SYSPRINT DD  SYSOUT=*
//SYSIN    DD  *
  DEFINE ALIAS (NAME($alias) -
                RELATE($dsn))
/*
//
EOF
cat > "$tmp/read.jcl" <<EOF
//UFSDPRD  JOB (ACCT),'DUPMOUNT',CLASS=A,MSGCLASS=H
//READ     EXEC PGM=IEFBR14
//DISKFILE DD  DSN=$dsn,DISP=SHR
//
EOF
# The catalog drops the alias together with the data set.
cat > "$tmp/delete.jcl" <<EOF
//UFSDPDEL JOB (ACCT),'DUPMOUNT',CLASS=A,MSGCLASS=H
//DISK     EXEC PGM=IEFBR14
//DISKFILE DD  DSN=$dsn,DISP=(OLD,DELETE)
//
EOF

unmount() {   # unmount PATH   (UFSD133E when nothing is mounted there)
    local n
    n=$(($(count "UFSD064I UNMOUNTING ") + $(count "UFSD133E UNMOUNT: ")))
    console "/F UFSD,UNMOUNT PATH=$1" 1 >/dev/null
    for ((i = 0; i < 30; i++)); do
        [ $(($(count "UFSD064I UNMOUNTING ") + $(count "UFSD133E UNMOUNT: "))) -gt "$n" ] && break
        sleep 1
    done
    sleep 2
}

cleanup() {
    echo "== cleanup"
    unmount /DUPB
    unmount /DUPA
    n=$(count "UFSD001I UFSD ")
    between="" restart "/S UFSD"
    mf -X DELETE "$mvsmf/restfiles/ds/$parmlib($member)" >/dev/null
    run_job delete "$tmp/delete.jcl" >/dev/null
    job_ok delete || echo "cleanup: could not delete $dsn: $(cat "$tmp/delete.job")"
}
trap 'cleanup; rm -rf "$tmp"' EXIT

echo "== format $dsn, alias $alias"
run_job format "$tmp/format.jcl" >/dev/null
job_ok format || { cat "$tmp"/format.*.txt; die "format job failed: $(cat "$tmp/format.job")"; }
echo "   $(cat "$tmp/format.job")"

# ---- operator command ----------------------------------------------------

# mounted "text" DSN PATH MODEOPT     the mount must succeed
mounted() {
    local text=$1 d=$2 p=$3 opt=$4 n
    n=$(count "UFSD060I MOUNTED $dsn ON $p")
    console "/F UFSD,MOUNT DSN=$d,PATH=$p$opt" 1 >/dev/null
    wait_for "UFSD060I MOUNTED $dsn ON $p" $((n + 1)) 30
    check "$text: mounted" $((n + 1)) "$(count "UFSD060I MOUNTED $dsn ON $p")"
}

# refused "text" DSN MODEOPT NAMED PATH    the mount on /DUPB must be refused,
# naming the data set NAMED and the existing mount PATH
refused() {
    local text=$1 d=$2 opt=$3 named=$4 p=$5 msg e0 m0
    msg="UFSD184E MOUNT: $named ALREADY MOUNTED ON $p"
    e0=$(count "$msg")
    m0=$(count " ON /DUPB (")
    console "/F UFSD,MOUNT DSN=$d,PATH=/DUPB$opt" 1 >/dev/null
    for ((i = 0; i < 30; i++)); do
        [ "$(count "$msg")" -gt "$e0" ] && break
        [ "$(count " ON /DUPB (")" -gt "$m0" ] && break
        sleep 1
    done
    check "$text: UFSD184E" $((e0 + 1)) "$(count "$msg")"
    check "$text: nothing mounted on /DUPB" "$m0" "$(count " ON /DUPB (")"
    [ "$(count " ON /DUPB (")" -gt "$m0" ] && unmount /DUPB
}

# rw_works "text" FILE    write FILE on /DUPA through mvsMF and read it back
rw_works() {
    local body="dupmount $stamp $2" got
    mf -o /dev/null -X PUT -H "Content-Type: text/plain" --data-binary "$body" \
        "$mvsmf/restfiles/fs/DUPA/$2"
    got=$(mf "$mvsmf/restfiles/fs/DUPA/$2")
    check "$1" "$body" "$got"
}

echo "== 1-4 existing mount read/write"
mounted "/DUPA read/write" "$dsn" /DUPA ",MODE=RW"
rw_works "/DUPA writes and reads" before
refused "second mount read/write"            "$dsn"   ",MODE=RW" "$dsn" /DUPA
refused "second mount read-only"             "$dsn"   ""         "$dsn" /DUPA
refused "second mount read/write, by alias"  "$alias" ",MODE=RW" "$dsn" /DUPA
rw_works "/DUPA still writes and reads" after

echo "== 5-9 existing mount read-only"
unmount /DUPA
mounted "/DUPA read-only after UNMOUNT" "$dsn" /DUPA ""
refused "second mount read/write"            "$dsn"   ",MODE=RW" "$dsn" /DUPA
run_job read "$tmp/read.jcl" >/dev/null
check "a batch job allocates the data set DISP=SHR" yes \
    "$(job_ok read && echo yes || echo "no: $(cat "$tmp/read.job")")"
refused "second mount read/write, by alias"  "$alias" ",MODE=RW" "$dsn" /DUPA
mounted "second mount read-only" "$dsn" /DUPB ""

echo "== 10 the root data set"
unmount /DUPB
refused "root data set read-only" "$root" "" "$root" /

echo "== 11 read/write again after UNMOUNT"
unmount /DUPB
unmount /DUPA
mounted "/DUPA read/write after UNMOUNT" "$dsn" /DUPA ",MODE=RW"
unmount /DUPA

# ---- configuration member -------------------------------------------------

echo "== 12 MOUNT statements of $parmlib($member)"
rootline=$(mf "$mvsmf/restfiles/ds/$parmlib(UFSDPRM0)" | grep -a '^ *ROOT ' | head -1)
[ -n "$rootline" ] || die "no ROOT statement in $parmlib(UFSDPRM0)"
cat > "$tmp/member" <<EOF
$rootline
MOUNT    DSN($dsn) PATH(/dup1) MODE(RW)
MOUNT    DSN($dsn) PATH(/dup2) MODE(RW)
MOUNT    DSN($dsn) PATH(/dup3) MODE(RO)
MOUNT    DSN($alias) PATH(/dup4) MODE(RW)
EOF
mf -o /dev/null -X PUT -H "Content-Type: text/plain" --data-binary @"$tmp/member" \
    "$mvsmf/restfiles/ds/$parmlib($member)"
e0=$(count "UFSD184E MOUNT: $dsn ALREADY MOUNTED ON /dup1")
w0=$(count "UFSD123W CANNOT MOUNT DSN=")
restart "/S UFSD,M=$member"
check "UFSD184E for /dup2, /dup3, /dup4" $((e0 + 3)) \
    "$(count "UFSD184E MOUNT: $dsn ALREADY MOUNTED ON /dup1")"
check "UFSD123W after each refusal" $((w0 + 3)) "$(count "UFSD123W CANNOT MOUNT DSN=")"
# The last start: everything after its UFSD000I.
start=$(console "" | awk '/UFSD000I UFSD /{buf=""} {buf=buf $0 "\n"} END{printf "%s", buf}')
check "UFSD comes up with the root and one mount" 1 \
    "$(echo "$start" | grep -a -c -F "UFSD040I 2 FILESYSTEM(S) MOUNTED")"
echo "$start" | grep -a -E "UFSD(000I|040I|001I|060I|123W|184E)" | sed 's/^/   /'

echo "== console lines of the disk (operator command)"
console "" | grep -a -F "$dsn" | grep -a -v -F "/dup" | sed 's/^/   /'

if [ "$fail" = 0 ]; then echo "RESULT dupmount: PASSED"; else echo "RESULT dupmount: FAILED"; fi
trap - EXIT
cleanup
rm -rf "$tmp"
exit "$fail"
