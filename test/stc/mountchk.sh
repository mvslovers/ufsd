#!/bin/bash
# mountchk.sh [--no-swap]
#
# STC test for the mount-time free list check (#216).  The host test
# (test/host/tstufsmk.c) calls ufsd_sb_mount_check() itself, so it stays green
# when the call in ufsd_disk_mount_dyn() (src/ufsd#ini.c) is dropped.  This one
# goes through the running server: it formats a new disk -- UFSFMT leaves the
# free list without the end mark -- mounts it through the operator command, and
# counts what the console says.
#
#   1. MOUNT ... (read-only)        no UFSD158I: a read-only mount never scans
#   2. UNMOUNT
#   3. MOUNT ... MODE=RW            exactly one UFSD158I: the list is rebuilt
#   4. UNMOUNT                      the superblock goes back, now with the mark
#   5. MOUNT ... MODE=RW            no further UFSD158I: the mark is on the volume
#   6. UNMOUNT
#
# A server built without the call fails step 3.  Run both builds and keep the
# output: the one that fails and the one that passes are the evidence.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints (MBT_TARGET_*, MVSCE_TARGET_NAME); nothing
# is read from ~/.mbt/targets.toml, so no real system can be reached by
# accident.  Deploy the build under test first:
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/mountchk.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules
# from UFSD.DEV.LINKLIB into the library the started task runs from
# (MVSLOVER.UFSD.LOADLIB), and starts it again.  It prints the startup banner
# (version and commit of the build that runs).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

die() { echo "mountchk: $*" >&2; exit 2; }

[ -n "${MVSCE_TARGET_NAME:-}" ] ||
    die "MVSCE_TARGET_NAME is not set: run it in the environment of a throwaway container"
for v in MBT_TARGET_MVSMF_URL MBT_TARGET_MVSMF_USER MBT_TARGET_MVSMF_PASSWORD \
         MBT_TARGET_HERCULES_URL MBT_TARGET_HERCULES_USER MBT_TARGET_HERCULES_PASSWORD; do
    [ -n "${!v:-}" ] || die "$v is not set"
done

mvsmf="$MBT_TARGET_MVSMF_URL/zosmf"
mauth="$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD"
hauth="$MBT_TARGET_HERCULES_USER:$MBT_TARGET_HERCULES_PASSWORD"
loadlib=MVSLOVER.UFSD.LOADLIB
dsn="IBMUSER.UFSMK.T$(date +%H%M%S)"
path=/MKCHK      # the console folds the command to upper case
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/mountchk.XXXXXX")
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

# ---- jobs -------------------------------------------------------------

# run_job NAME FILE   submit, wait for the output, print "CC nnnn"; the spool
# goes to $tmp/NAME.*
run_job() {
    local name=$1 jcl=$2 resp jobname jobid st
    resp=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
           --data-binary @"$jcl" -X PUT "$mvsmf/restjobs/jobs") || return 1
    jobname=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobname"])') || return 1
    jobid=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobid"])') || return 1
    for ((i = 0; i < 120; i++)); do
        st=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jobname/$jobid" |
             python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))')
        case "$st" in OUTPUT*) break ;; esac
        sleep 2
    done
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jobname/$jobid/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"], f.get("stepname","-"))' |
    while read -r id dd step; do
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$jobname/$jobid/files/$id/records" > "$tmp/$name.$id.$step.$dd.txt"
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

# ---- swap in the build under test --------------------------------------

if [ "$swap" = 1 ]; then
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
    echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib, start UFSD"
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 60 || die "UFSD did not stop"
    sleep 3
    run_job swap "$tmp/swap.jcl" >/dev/null
    job_ok swap || die "the copy job failed: $(cat "$tmp/swap.job")"
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up"
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
console "" | grep -a -E "UFSD00[01]I" | tail -2

# ---- the disk ----------------------------------------------------------

# FORCE: a deleted disk leaves its boot block behind, and the new data set
# may be given the same tracks; UFSFMT would call it a filesystem (UFSFMT05E).
cat > "$tmp/format.jcl" <<EOF
//UFSMKFMT JOB (ACCT),'MKCHK',CLASS=A,MSGCLASS=H
//ALLOC    EXEC PGM=IEFBR14
//DISKFILE DD  DSN=$dsn,DISP=(NEW,CATLG),UNIT=SYSDA,
//             SPACE=(4096,64),DCB=(DSORG=PS,RECFM=U,BLKSIZE=4096)
//FORMAT   EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=$loadlib
//DISKFILE DD  DISP=OLD,DSN=$dsn
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
   FORMAT   1
   BLKSIZE  4096
   BLKSIZE  4096
   FORCE
/*
//
EOF
cat > "$tmp/delete.jcl" <<EOF
//UFSMKDEL JOB (ACCT),'MKCHK',CLASS=A,MSGCLASS=H
//DEL      EXEC PGM=IEFBR14
//DISKFILE DD  DSN=$dsn,DISP=(OLD,DELETE)
//
EOF

cleanup() {
    echo "== cleanup"
    console "/F UFSD,UNMOUNT PATH=$path" 1 >/dev/null
    sleep 3
    run_job delete "$tmp/delete.jcl" >/dev/null
    job_ok delete || echo "cleanup: could not delete $dsn: $(cat "$tmp/delete.job")"
}
trap 'cleanup; rm -rf "$tmp"' EXIT

echo "== format $dsn"
run_job format "$tmp/format.jcl" >/dev/null
job_ok format || { cat "$tmp"/format.*.txt; die "format job failed: $(cat "$tmp/format.job")"; }
echo "   $(cat "$tmp/format.job")"

# ---- the mounts ----------------------------------------------------------

# mount_step "text" "MODE" WANT158   mount, wait for UFSD060I, unmount
mount_step() {
    local text=$1 modeopt=$2 want=$3 m0 m1 u0
    m0=$(count "UFSD060I MOUNTED $dsn ON $path")
    u0=$(count "UFSD064I UNMOUNTING $dsn FROM $path")
    console "/F UFSD,MOUNT DSN=$dsn,PATH=$path$modeopt" 1 >/dev/null
    wait_for "UFSD060I MOUNTED $dsn ON $path" $((m0 + 1)) 60
    m1=$(count "UFSD060I MOUNTED $dsn ON $path")
    check "$text: mounted" $((m0 + 1)) "$m1"
    # UFSD158I comes before UFSD060I, so the log is complete once 060I is in.
    check "$text: UFSD158I for the disk (total so far)" "$want" \
        "$(console "" | grep -a "UFSD158I" | grep -a -c -F "DSN=$dsn")"
    console "/F UFSD,UNMOUNT PATH=$path" 1 >/dev/null
    wait_for "UFSD064I UNMOUNTING $dsn FROM $path" $((u0 + 1)) 30 || echo "   (no UFSD064I)"
    sleep 2
}

echo "== 1 read-only mount"
mount_step "read-only mount"        ""         0
echo "== 2 read/write mount"
mount_step "first read/write mount" ",MODE=RW" 1
echo "== 3 read/write mount again"
mount_step "second read/write mount" ",MODE=RW" 1

echo "== console lines of the disk"
console "" | grep -a -F -e "$dsn" | sed 's/^/   /'

if [ "$fail" = 0 ]; then echo "RESULT mountchk: PASSED"; else echo "RESULT mountchk: FAILED"; fi
trap - EXIT
cleanup
rm -rf "$tmp"
exit "$fail"
