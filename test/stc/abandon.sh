#!/bin/bash
# abandon.sh [--no-swap]
#
# STC test of #307: a job that is cancelled while it is in the SVC routine
# leaves nothing claimed.  Several jobs are cancelled at once, several times,
# and after each round the server must report 32 free request blocks, all 16
# buffers and nothing in flight:
#
#   parked   five jobs whose FLOCK waits behind a sixth that holds the lock
#            (TSTUFSCN WAIT and HOLD).  Afterwards the holder is cancelled
#            too and a new job is granted the lock at once: none of the
#            cancelled waiters got it
#   busy     three jobs that write and read a file in a loop (TSTUFSCN LOOP)
#            and three that PING (TSTUFSSV HAMMER), so that the cancel meets
#            calls at every point of the routine and of the server
#
# Then /P UFSD must be clean: CSA freed, no UFSD098W.  Before the rounds the
# one-job cases of TSTUFSCN run (a DETACHed subtask, storage freed by a second
# task).
#
# A server without the recovery fails TSTUFSCN, every busy round (blocks and
# count stay) and the stop (UFSD098W).  The parked rounds pass there too: the
# server's look at the session owners releases those blocks.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2root.sh
#   test/stc/abandon.sh --no-swap
#   mvsce-target down NAME
#
# A race that needs two CPUs wants MVSCE_NUMCPU=2 at `up`.  ROUNDS=n changes
# the number of rounds of each kind (3).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/abandon.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

testlib=${TESTLIB:-$MBT_TARGET_HLQ.UFSD.V2R0M0D.TESTLIB}
rounds=${ROUNDS:-3}

# ---- helpers ----------------------------------------------------------

# submit JOBNAME PGM PARM   submit without waiting; prints "JOBNAME JOBID"
submit() {
    cat > "$tmp/$1.jcl" <<JCL
//$1 JOB (ACCT),'ABANDON',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=$2,PARM='$3',REGION=8M
//STEPLIB  DD DSN=$testlib,DISP=SHR
//         DD DSN=UFSD.DEV.LINKLIB,DISP=SHR
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//
JCL
    submit_job "$tmp/$1.jcl" >/dev/null || die "submit of $1 failed"
}

# stats   "free_reqs free_bufs inflight" as F UFSD,STATS says
stats() {
    local n
    n=$(count "UFSD016I IN FLIGHT:")
    console "/F UFSD,STATS" 1 >/dev/null
    wait_for "UFSD016I IN FLIGHT:" $((n + 1)) 30 || { echo "? ? ?"; return; }
    console "" | awk '/UFSD011I/ { split($NF, a, "/"); r = a[1] }
                      /UFSD012I/ { split($NF, a, "/"); b = a[1] }
                      /UFSD016I/ { f = $NF }
                      END { print r, b, f }'
}

# settle WANT   STATS until it says WANT, at most ten times; prints the last
settle() {
    local got i
    for ((i = 0; i < 10; i++)); do
        got=$(stats)
        [ "$got" = "$1" ] && break
        sleep 2
    done
    echo "$got"
}

# inflight_is N   wait until N calls are in the routine
inflight_is() {
    local i
    for ((i = 0; i < 30; i++)); do
        [ "$(stats | awk '{ print $3 }')" = "$1" ] && return 0
        sleep 2
    done
    return 1
}

# cancel JOBNAME...   all at once; then wait until each has ended.  A command
# sent in quick succession is now and then not taken up by MVS/CE at all (no
# IEE301I; seen with jobs that never call UFSD too): it is sent again.  A job
# whose cancel was accepted and that does not end fails the run.
cancel() {
    local j i=0 try
    local -a ended=() taken=()
    for j in "$@"; do
        ended+=("$(count "IEF450I $j ")")
        taken+=("$(count "IEE301I $j ")")
    done
    for j in "$@"; do console "/C $j" 1 >/dev/null; done
    for j in "$@"; do
        for ((try = 0; try < 5; try++)); do
            wait_for "IEE301I $j " $((taken[i] + 1)) 15 && break
            echo "   (C $j was not taken up, sent again)"
            console "/C $j" 1 >/dev/null
        done
        wait_for "IEF450I $j " $((ended[i] + 1)) 60 || die "$j did not end on /C"
        i=$((i + 1))
    done
}

# started JOBNAME...   wait until each job runs
started() {
    local j
    for j in "$@"; do
        wait_for "IEF403I $j - STARTED" "${seen[$j]:-1}" 90 || die "$j did not start"
    done
}

# start_jobs PGM PARMPREFIX JOBNAME...
declare -A seen
start_jobs() {
    local pgm=$1 parm=$2 j
    shift 2
    for j in "$@"; do
        seen[$j]=$(( $(count "IEF403I $j - STARTED") + 1 ))
        submit "$j" "$pgm" "${parm//@/${j: -1}}"
    done
    started "$@"
}

# try_lock   1 = a new job is granted the lock at once
try_lock() {
    submit_job_wait TRYJOB TSTUFSCN TRY
    cat "$tmp"/TRYJOB.*.txt | grep -a -c "TSTUFSCN TRY=0"
}

submit_job_wait() {
    rm -f "$tmp/$1".*.txt
    cat > "$tmp/$1.jcl" <<JCL
//$1 JOB (ACCT),'ABANDON',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=$2,PARM='$3',REGION=8M
//STEPLIB  DD DSN=$testlib,DISP=SHR
//         DD DSN=UFSD.DEV.LINKLIB,DISP=SHR
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//
JCL
    run_job "$1" "$tmp/$1.jcl" >/dev/null
}

full="32 16 0"

# ---- setup ------------------------------------------------------------

echo "== the container, the library and the server"
# six jobs at once: initiator 3 takes class S as delivered, and initiator 2 is
# drained when sesjob.sh or sesprune.sh ran before (accept.sh)
console "/\$T I3,A" 1 >/dev/null
for i in 2 3 4 5 6; do console "/\$S I$i" 1 >/dev/null; done
[ "$swap" = 1 ] && swap_in

echo "== one job: a DETACHed subtask, storage freed by a second task (TSTUFSCN)"
(cd "$here/../.." && mbt test --mvs --target env -only TSTUFSCN -only TSTUFSSV \
    > "$tmp/mbt-test.txt" 2>&1)
check "TSTUFSCN and TSTUFSSV pass" 0 "$?"
grep -a "TSTUF\|assertions" "$tmp/mbt-test.txt"
grep -a -h "^  [ABC]:\|^  FAIL:" "$here/../../build/test-runner.spool" | head -40

echo "== a fresh server, so that what follows counts from nothing"
stc_stop
stc_start
check "the pools are full at the start (free blocks, buffers, in flight)" \
      "$full" "$(settle "$full")"

# ---- parked callers ---------------------------------------------------

for ((r = 1; r <= rounds; r++)); do
    echo "== parked, round $r: five jobs waiting in the routine are cancelled at once"
    start_jobs TSTUFSCN HOLD HOLDJOB
    start_jobs TSTUFSCN WAIT W1 W2 W3 W4 W5
    inflight_is 5 || echo "   (not all five waiting)"
    check "round $r: five calls are in the routine" 5 "$(stats | awk '{ print $3 }')"
    cancel W1 W2 W3 W4 W5
    check "round $r: everything is back (free blocks, buffers, in flight)" \
          "$full" "$(settle "$full")"
    cancel HOLDJOB
    check "round $r: the lock is free, none of the cancelled waiters got it" 1 \
          "$(try_lock)"
done

# ---- busy callers -----------------------------------------------------

for ((r = 1; r <= rounds; r++)); do
    echo "== busy, round $r: six jobs calling the SVC are cancelled at once"
    start_jobs TSTUFSCN "LOOP @" L1 L2 L3
    start_jobs TSTUFSSV "HAMMER 100000000" H1 H2 H3
    sleep 10
    cancel L1 L2 L3 H1 H2 H3
    check "round $r: everything is back (free blocks, buffers, in flight)" \
          "$full" "$(settle "$full")"
done

# ---- the stop ---------------------------------------------------------

echo "== /P UFSD"
w0=$(count "UFSD098W")
f0=$(count "UFSD096I CSA FREED")
stc_stop
check "the stop finds nobody in flight (no UFSD098W)" 0 "$(( $(count "UFSD098W") - w0 ))"
check "the stop frees the CSA (UFSD096I)" 1 "$(( $(count "UFSD096I CSA FREED") - f0 ))"
stc_start

if [ "$fail" = 0 ]; then
    echo "== all checks passed"
else
    echo "== a check FAILED"
fi
exit "$fail"
