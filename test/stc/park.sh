#!/bin/bash
# park.sh
#
# STC test of #492: a caller that parks after the ESTAE has cleared ACTIVE and
# walked the request pool leaves the SVC routine without a later start.
#
# The window is a few instructions wide, so the script builds the routine with a
# delay in it: a copy of the source tree gets an STIMER WAIT of fifteen seconds
# put into asm/ufsdsvc.asm, and that module runs for the length of the test.
# The delay is in no file of the repository and in no module anybody ships; the
# module of the tree is put back at the end, also when a check fails.
#
#   before   the delay is between the ACTIVE test and PARKED: the caller parks
#            after /C UFSD has looked at the pool.  Without the second look of
#            the routine it waits until the next start
#   after    the delay is between the push on the queue and the second look:
#            the wake of the ESTAE finds the block PARKED, claims it and posts,
#            and the routine loses its CS and takes that POST
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2root.sh
#   test/stc/park.sh
#   mvsce-target down NAME
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/park.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env


# deploy_routine TREE   build UFSDSVC in TREE, put it into the STC library and
# start UFSD with it
deploy_routine() {
    (cd "$1" && mbt build --all && mbt deploy --target env --module UFSDSVC) \
        > "$tmp/deploy.txt" 2>&1 || { cat "$tmp/deploy.txt"; die "build or deploy in $1 failed"; }
    swap_in
}

restore() {
    if [ -n "${delayed:-}" ]; then
        delayed=
        echo "== the module of the tree back"
        deploy_routine "$repo"
    fi
    rm -rf "$tmp"
}
trap restore EXIT

# variant NAME AWK-PROGRAM   a copy of the tree with the delay put in
variant() {
    local tree=$tmp/$1
    mkdir "$tree" || die "mkdir $tree"
    (cd "$repo" && tar -cf - --exclude=./.git --exclude=./build --exclude=./dist .) |
        (cd "$tree" && tar -xf -) || die "copy of the tree failed"
    awk -v d="$delay" "$2" "$repo/asm/ufsdsvc.asm" > "$tree/asm/ufsdsvc.asm"
    [ "$(grep -c 'STIMER WAIT' "$tree/asm/ufsdsvc.asm")" = 1 ] ||
        die "$1: the delay did not go in; has the routine changed?"
    echo "$tree"
}

# caller NAME   one PING through the SVC, submitted and left running
caller() {
    cat > "$tmp/$1.jcl" <<JCL
//$1 JOB (ACCT),'PARK',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S1       EXEC PGM=TSTUFSSV,PARM='HAMMER 1'
//STEPLIB  DD  DISP=SHR,DSN=$testlib
//SYSPRINT DD  SYSOUT=*
//STDOUT   DD  SYSOUT=*
//
JCL
    submit_job "$tmp/$1.jcl"
}

# in_flight   wait until STATS says one call is in the routine
in_flight() {
    local i n
    for ((i = 0; i < 10; i++)); do
        n=$(count "UFSD016I IN FLIGHT:")
        console "/F UFSD,STATS" 1 >/dev/null
        wait_for "UFSD016I IN FLIGHT:" $((n + 1)) 10 || return 1
        [ "$(console "" | awk '/UFSD016I/ { f = $NF } END { print f }')" = 1 ] && return 0
        sleep 1
    done
    return 1
}

# asleep JOBNAME   the job runs and has had the time to reach the delay.  Not by
# STATS: a MODIFY wakes the server, which then answers what is on the queue
asleep() {
    wait_for "IEF403I $1 - STARTED" 1 60 || return 1
    sleep 5
}

# run_case NAME AWK JOBNAME HOW   the delayed routine, one caller, /C UFSD while
# it is in the delay (HOW waits for that), and the caller must end while UFSD is
# down
run_case() {
    local name=$1 tree ids n e e2
    echo "== $name: build the routine with the delay"
    tree=$(variant "$name" "$2") || exit 2
    delayed=1
    deploy_routine "$tree"

    ids=$(caller "$3") || die "submit failed"
    $4 "$3" || die "$name: the caller did not get into the routine"

    n=$(count "UFSD097W ABEND SHUTDOWN")
    e=$(count 'HASP395 UFSD     ENDED')
    console "/C UFSD" 1 >/dev/null
    wait_for "UFSD097W ABEND SHUTDOWN" $((n + 1)) 90 || die "UFSD did not end on /C"
    wait_for 'HASP395 UFSD     ENDED' $((e + 1)) 120 || die "the address space of UFSD did not end"

    RUN_JOB_WAIT=30 wait_job "$name" $ids >/dev/null
    if grep -q OUTPUT "$tmp/$name.job"; then
        cat "$tmp/$name".*.txt | grep -a "TSTUFSSV HAMMER"
        check "$name: the caller ended while UFSD was down, told (CC 0)" 1 \
              "$(grep -c 'CC 0000' "$tmp/$name.job")"
        stc_start
    else
        check "$name: the caller ended while UFSD was down" 1 0
        stc_start                       # the reclaim releases it
        wait_job "$name" $ids
        console "" | grep -a "UFSD171I" | command tail -n 1
    fi
}

echo "== the container and the starting point"
console "/\$S I4" 1 >/dev/null
# the caller is TSTUFSSV; the name of the test library follows the version, so
# it is taken from the run that puts it there
(cd "$repo" && mbt test --mvs --target env -only TSTUFSSV > "$tmp/mbt-test.txt" 2>&1) ||
    { cat "$tmp/mbt-test.txt"; die "TSTUFSSV does not pass"; }
testlib=$(sed -n 's/^\[mbt\] Test library: *\([^ ]*\).*/\1/p' "$tmp/mbt-test.txt" | head -n 1)
[ -n "$testlib" ] || die "no test library named by mbt test"

# The delay is an STIMER in the SVC routine, with no lock held.
delay="         STIMER WAIT,BINTVL==F'1500'  TEST ONLY"

run_case before '{ print } /^QUEUE    DS    0H/ { print d }' PARKBEF in_flight

# Between the push and the second look: the lock is given up for the delay.
if grep -q '^PARKCHK ' "$repo/asm/ufsdsvc.asm"; then
    run_case after '/^PARKCHK / { print "         BAL   R10,UNLOCK"; print d
                                  print "         BAL   R10,LOCK" }
                    { print }' PARKAFT asleep
else
    echo "== after: the routine has no second look, skipped"
fi

if [ "$fail" = 0 ]; then
    echo "== all checks passed"
else
    echo "== a check FAILED"
fi
exit "$fail"
