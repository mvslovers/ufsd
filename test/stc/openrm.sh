#!/bin/bash
# openrm.sh [--no-swap]
#
# STC test for a removed file that is still open when the server goes (#589).
# The script formats a root and a second data set (format 2) and starts UFSD
# with a parmlib member of its own that mounts the second one on /OPENRM (the
# console folds to upper case, so the mount point is written that way).  It runs
# TSTUFSRO, which writes a file with indirect blocks there, opens it, removes it
# and keeps the handle.  Then, in two runs:
#
#   stop      P UFSD, then S UFSD
#   unmount   F UFSD,UNMOUNT, then a new MOUNT
#
# In each, UFSFSCK CHECK on the data set must end with return code 0, and after
# the restart or the new MOUNT F UFSD,STATS must count the free blocks and
# inodes it counted before the file was made.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/openrm.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from.  UFSFSCK runs
# from UFSD.DEV.LINKLIB.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/openrm.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access IBMUSER.OPENRM.ROOT IBMUSER.OPENRM.DISK

root=IBMUSER.OPENRM.ROOT
disk=IBMUSER.OPENRM.DISK
parmlib=SYS2.PARMLIB
member=OPN589
h=(-H "X-CSRF-ZOSMF-HEADER: 1")

cleanup() {
    echo "== cleanup"
    if [ -n "${started:-}" ]; then
        console "/P UFSD" 1 >/dev/null
        sleep 10
    fi
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$mvsmf/restfiles/ds/$parmlib($member)" || true
    delete_ds "$root"
    delete_ds "$disk"
    rm -rf "$tmp"
}
trap cleanup EXIT

# op COMMAND PATTERN  F UFSD,COMMAND and wait for one more line with PATTERN
op() {
    local n
    n=$(count "$2")
    console "/F UFSD,$1" 1 >/dev/null
    wait_for "$2" $((n + 1)) 30 || die "no $2 after $1"
}

# free_of   the free counts of /OPENRM, from F UFSD,STATS
free_of() {
    op "STATS" "UFSD018I MOUNT /OPENRM"
    console "" | grep -a -F "UFSD018I MOUNT /OPENRM" | tail -1 | grep -a -o 'FREEBLK=.*'
}

# start_ufsd   S UFSD with the member of this script
start_ufsd() {
    local n
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD,M=$member" 1 >/dev/null
    started=1
    wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up"
    sleep 3
}

# fsck NAME   UFSFSCK CHECK on the data set; prints its report
fsck() {
    cat > "$tmp/$1.jcl" <<JCL
//OPENCHK  JOB (ACCT),'UFSFSCK',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//CHECK    EXEC PGM=UFSFSCK
//STEPLIB  DD  DISP=SHR,DSN=UFSD.DEV.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=$disk
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   CHECK
/*
//
JCL
    run_job "$1" "$tmp/$1.jcl" >/dev/null
    grep -a -h 'UFSFSC' "$tmp/$1".*.SYSPRINT.txt | sed 's/^/   /'
}

stc_stop
if [ "$swap" = 1 ]; then
    echo "== copy UFSD.DEV.LINKLIB -> $loadlib"
    stc_copy
fi

echo "== two data sets, format 2, and $parmlib($member)"
{
    echo "//OPENFMT  JOB (ACCT),'FORMAT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    n=0
    for ds in "$root" "$disk"; do
        delete_ds "$ds"
        curl -s -o /dev/null -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
             -d '{"dsorg":"PS","alcunit":"TRK","primary":100,"secondary":0,"recfm":"U","lrecl":4096,"blksize":4096}' \
             "$mvsmf/restfiles/ds/$ds"
        n=$((n + 1))
        cat <<JCL
//F$n       EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=$loadlib
//DISKFILE DD  DISP=OLD,DSN=$ds
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   FORCE
   OWNER IBMUSER
   GROUP ADMIN
/*
JCL
    done
    echo "//"
} > "$tmp/fmt.jcl"
run_job fmt "$tmp/fmt.jcl" >/dev/null
job_ok fmt || die "the format job failed: $(cat "$tmp/fmt.job")"
printf 'ROOT     DSN(%s)\nMOUNT    DSN(%s)  PATH(/OPENRM)  MODE(RW)\n' \
       "$root" "$disk" > "$tmp/member"
curl -s -o /dev/null -w "   $parmlib($member): HTTP %{http_code}\n" -u "$mauth" "${h[@]}" \
     -H "Content-Type: text/plain" --data-binary @"$tmp/member" -X PUT "$mvsmf/restfiles/ds/$parmlib($member)"

mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
echo "== start UFSD"
start_ufsd

for case in stop unmount; do
    echo "== $case: TSTUFSRO holds a removed file on /OPENRM"
    before=$(free_of)
    echo "   before the file:    $before"
    held=$(count "TSTUFSRO HOLDING")
    mbt test --mvs --only TSTUFSRO --target env > "$tmp/$case.mbt" 2>&1 &
    pid=$!
    wait_for "TSTUFSRO HOLDING" $((held + 1)) 180 ||
        { cat "$tmp/$case.mbt"; die "TSTUFSRO did not hold"; }
    echo "   file held, removed: $(free_of)"
    written=$(count "UFSD131I SUPERBLOCK WRITTEN FOR DSN=$disk")
    notclean=$(count "UFSD182W $disk")
    if [ "$case" = stop ]; then
        echo "== P UFSD"
        stc_stop
    else
        echo "== F UFSD,UNMOUNT"
        op "UNMOUNT PATH=/OPENRM" "UFSD064I"
    fi
    wait "$pid"
    rc=$?
    grep -a -E 'TSTUFSRO|FAIL|passed' "$tmp/$case.mbt" | sed 's/^/   /'
    check "$case: TSTUFSRO" 0 "$rc"
    check "$case: UFSD131I for the data set" $((written + 1)) \
          "$(count "UFSD131I SUPERBLOCK WRITTEN FOR DSN=$disk")"
    check "$case: no UFSD182W" "$notclean" "$(count "UFSD182W $disk")"

    echo "== $case: UFSFSCK"
    fsck "$case"
    check "$case: UFSFSCK return code" "CC 0000" "$(grep -o 'CC [0-9]*' "$tmp/$case.job")"

    if [ "$case" = stop ]; then
        echo "== S UFSD"
        start_ufsd
    else
        echo "== F UFSD,MOUNT"
        op "MOUNT DSN=$disk,PATH=/OPENRM,MODE=RW" "UFSD060I"
    fi
    after=$(free_of)
    echo "   after:              $after"
    check "$case: free counts as before the file" "$before" "$after"
done

exit $fail
