#!/bin/bash
# flock.sh [--no-swap]
#
# STC test for whole-file locks (FLOCK, #290) that needs more than one job.
# What one job can do alone (two sessions: conflict, unlock, close of the file,
# close of the session) is TSTUFSLK without a parameter, run by `mbt test
# --mvs`.  Here the jobs of TSTUFSLK (test/mvs/tstufslk.c) are submitted
# together, two at a time in two initiators:
#
#   A  FOR holds the lock 20 s    WAIT asks for it while FOR holds it and gets it
#      then unlocks               when FOR unlocks: OK, after at least 2 s
#   B  HOLD holds the lock and    TRY (no wait) is refused while HOLD runs
#      is then cancelled          (UFSD_RC_WOULDBLOCK, 96); WAIT parks behind
#                                 HOLD; after /C HOLD, WAIT is granted the lock
#                                 without an operator command (the server looks
#                                 at the owners while a request is parked)
#   C  LOCKEND takes the lock     a TRY after the job is gone is granted
#      and ends without unlock
#      or close
#   D  no abend but the cancel (S222) and no UFSD error message meanwhile
#   F  a call that waits and whose job is cancelled: the server drops the call,
#      gives its request block back and the in-flight count it held (STATS)
#   G  a call that waits, its job is cancelled, and the holder gives the lock up
#      before the server has looked at the owners: the server must not grant the
#      lock to, or post, the job that has ended (its ECB is storage that is gone).
#      The script keeps the server's 5-second look away by sending it a command
#      every 2 seconds (each wake of the main loop starts the timer again), so
#      the unlock falls between the cancel and the look.  The server then drops
#      the call, answers, and STATS is back to what it was (31/1 -> 32/0)
#   E  UFSD stopped while a call waits: the stop is clean (no client left in
#      flight), the waiting call returns an error and the server starts again
#      (run before D, so that D also covers it)
#
# A server that does not release the locks of a job that has ended fails B
# (WAIT is never granted: the script gives up after 90 s) and C.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/flock.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/mountchk.sh does.  It puts TSTUFSLK into the test library
# (`mbt test --mvs --only TSTUFSLK`, which also runs the one-job tests).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/flock.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

# ---- helpers ----------------------------------------------------------

# job_jcl NAME PARM   the JCL of one TSTUFSLK job
job_jcl() {
    cat <<JCL
//$1 JOB (ACCT),'FLOCK',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=TSTUFSLK,PARM='$2',REGION=8M
//STEPLIB  DD DSN=$testlib,DISP=SHR
//         DD DSN=UFSD.DEV.LINKLIB,DISP=SHR
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//SYSUDUMP DD SYSOUT=*
//
JCL
}

# submit NAME PARM    submit without waiting; prints "JOBNAME JOBID"
submit() {
    local resp
    job_jcl "$1" "$2" > "$tmp/$1.jcl"
    resp=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
           --data-binary @"$tmp/$1.jcl" -X PUT "$mvsmf/restjobs/jobs") || return 1
    python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d["jobname"], d["jobid"])' "$resp"
}

# job_state NAME ID   "STATUS RETCODE" of a job
job_state() {
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2" |
        python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))'
}

# wait_output NAME ID SECONDS   until the job is on the output queue
wait_output() {
    local i st
    for ((i = 0; i < $3; i++)); do
        st=$(job_state "$1" "$2")
        case "$st" in OUTPUT*) return 0 ;; esac
        sleep 1
    done
    return 1
}

# fetch NAME ID   the SYSPRINT lines of a job that has ended -> $tmp/NAME.out, its state -> $tmp/NAME.rc
fetch() {
    : > "$tmp/$1.out"
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"])' |
    while read -r id dd; do
        [ "$dd" = SYSPRINT ] || continue
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$1/$2/files/$id/records" >> "$tmp/$1.out"
    done
    job_state "$1" "$2" > "$tmp/$1.rc"
    echo "   $1 $2: $(cat "$tmp/$1.rc")"
}

# run NAME PARM    one job, to its end
run() {
    local ids
    ids=$(submit "$1" "$2") || die "could not submit $1"
    set -- $1 $2 $ids
    wait_output "$3" "$4" 150 || die "$3 did not end"
    fetch "$3" "$4"
}

# out_value FILE KEY   the value of "KEY=value" on a "TSTUFSLK ..." line of a job's output
out_value() { sed -n "s/.* $2=\(-*[0-9]*\).*/\1/p" "$1" | head -1; }

# last_line PATTERN   the last console line with PATTERN
last_line() { console "" | grep -a -F -- "$1" | tail -1; }

# abends   how many console lines name an abend other than S222, the cancel
abends() { console "" | grep -a "ABEND" | grep -a -v -c "S222"; }

# sessions   F UFSD,SESSIONS; the list goes to $tmp/sessions.txt, the number to stdout
sessions() {
    local n0
    n0=$(count "UFSD050I")
    console "/F UFSD,SESSIONS" 1 >/dev/null
    wait_for "UFSD050I" $((n0 + 1)) 20 || die "no answer to SESSIONS"
    sleep 1
    console "" | awk '/UFSD050I/ { buf = $0; next } buf != "" && /UFSD051I/ { buf = buf "\n" $0 } END { print buf }' > "$tmp/sessions.txt"
    head -1 "$tmp/sessions.txt" | sed -n 's/.*ACTIVE SESSIONS: \([0-9]*\).*/\1/p'
}

# prune   F UFSD,SESSIONS PRUNE; prints the number the total says
prune() {
    local n0
    n0=$(count "UFSD053I")
    console "/F UFSD,SESSIONS PRUNE" 1 >/dev/null
    wait_for "UFSD053I" $((n0 + 1)) 20 || die "no answer to SESSIONS PRUNE"
    sleep 1
    last_line "UFSD053I" | sed -n 's/.*PRUNE: \([0-9]*\) STALE.*/\1/p'
}

# stats   F UFSD,STATS; prints "free-request-blocks in-flight"
stats() {
    local n0
    n0=$(count "UFSD011I")
    console "/F UFSD,STATS" 1 >/dev/null
    wait_for "UFSD011I" $((n0 + 1)) 20 || die "no answer to STATS"
    sleep 1
    echo "$(last_line "UFSD011I" | sed -n 's/.*REQS: *\([0-9]*\)\/.*/\1/p') $(last_line "UFSD016I" | sed -n 's/.*FLIGHT: *\([0-9]*\).*/\1/p')"
}

# pump_until PATTERN N SECONDS   until the log holds N lines with PATTERN, and
# meanwhile wake the server with a command every 2 s, so that its look at the
# owners (every 5 s while a call is parked) does not come
pump_until() {
    local pat=$1 n=$2 t=$3 i
    for ((i = 0; i < t; i += 2)); do
        [ "$(count "$pat")" -ge "$n" ] && return 0
        console "/F UFSD,STATS" 1 >/dev/null
        sleep 2
    done
    return 1
}

# wait_holding SECONDS   until a session holds an open file (FDS=1/..)
wait_holding() {
    local i
    for ((i = 0; i < $1; i += 2)); do
        sessions >/dev/null
        grep -q "FDS=1/" "$tmp/sessions.txt" && return 0
        sleep 2
    done
    return 1
}

# ---- the build under test ------------------------------------------------

if [ "$swap" = 1 ]; then
    swap_in
fi
echo "== running build"
console "" | grep -a "UFSD001I" | tail -1 | sed 's/^/   /'

echo "== TSTUFSLK into the test library; the one-job tests run there"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSLK --target env > "$tmp/mbt.txt" 2>&1
grep -E "TSTUFSLK|assertions" "$tmp/mbt.txt" | sed 's/^/   /'
check "the one-job tests of TSTUFSLK passed (no failed assertion)" 1 "$(grep -c -E ' 0 FAIL' "$tmp/mbt.txt")"
testlib=$(sed -n 's/.*Test library: *\([A-Z0-9.]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
[ -n "$testlib" ] || { tail -15 "$tmp/mbt.txt"; die "no test library in the mbt output"; }
echo "   $testlib"

echo "== initiators"
console "/D A,L" 1 >/dev/null
sleep 2
console "" | grep -a -E 'INIT +[0-9]+ ' | tail -4 | sed 's/^/   /'

e0=$(console "" | grep -a -c -E 'UFSD[0-9]{3}E'); a0=$(abends)
c0=$(count "UFSD052I")

echo "== A: a request that waits is granted when the lock is released"
ids=$(submit FLKFOR FOR) || die "could not submit FLKFOR"
set -- $ids
fjob=$1; fid=$2
wait_holding 90 || die "FLKFOR never held the lock"
n=$(sessions)
echo "   FLKFOR holds the lock ($n session(s))"
ids=$(submit FLKWAIT WAIT) || die "could not submit FLKWAIT"
set -- $ids
wjob=$1; wid=$2
wait_output "$fjob" "$fid" 120 || die "FLKFOR did not end"
wait_output "$wjob" "$wid" 120 || die "FLKWAIT did not end"
fetch "$fjob" "$fid"
fetch "$wjob" "$wid"
check "FLKFOR unlocked: UNLOCK=0" 0 "$(out_value "$tmp/FLKFOR.out" UNLOCK)"
check "FLKWAIT was granted the lock: WAIT=0" 0 "$(out_value "$tmp/FLKWAIT.out" WAIT)"
s=$(out_value "$tmp/FLKWAIT.out" SECONDS)
echo "   FLKWAIT waited ${s:-?} s"
check "FLKWAIT really waited (at least 2 s)" yes "$([ -n "$s" ] && [ "$s" -ge 2 ] && echo yes || echo no)"
n=$(sessions)
check "no session left" 0 "$n"

echo "== B: a lock held by a job that is cancelled"
ids=$(submit FLKHOLD HOLD) || die "could not submit FLKHOLD"
set -- $ids
hjob=$1; hid=$2
wait_holding 90 || die "FLKHOLD never held the lock"
run FLKTRY TRY
check "TRY without waiting is refused: WOULDBLOCK (96)" 96 "$(out_value "$tmp/FLKTRY.out" TRY)"
ids=$(submit FLKWAIT WAIT) || die "could not submit FLKWAIT"
set -- $ids
wjob=$1; wid=$2
for ((i = 0; i < 90; i += 2)); do
    [ "$(sessions)" = 2 ] && break
    sleep 2
done
n=$(sessions)
check "FLKHOLD and FLKWAIT have a session" 2 "$n"
sleep 5
st=$(job_state "$wjob" "$wid")
case "$st" in OUTPUT*) st=ended ;; *) st=waiting ;; esac
check "FLKWAIT is still waiting while FLKHOLD runs" waiting "$st"
t0=$(date +%s)
c1=$(count "IEF450I FLKHOLD")
console "/C FLKHOLD" 1 >/dev/null
wait_for "IEF450I FLKHOLD" $((c1 + 1)) 60 || echo "   (no IEF450I for FLKHOLD)"
wait_output "$wjob" "$wid" 90 || die "FLKWAIT was never granted the lock after FLKHOLD was cancelled"
t1=$(date +%s)
echo "   FLKWAIT granted $((t1 - t0)) s after the cancel"
fetch "$wjob" "$wid"
check "FLKWAIT was granted the lock: WAIT=0" 0 "$(out_value "$tmp/FLKWAIT.out" WAIT)"
check "within 40 s of the cancel" yes "$([ $((t1 - t0)) -le 40 ] && echo yes || echo no)"
last_line "UFSD052I" | sed 's/^/   /'
check "the session of the cancelled job was released by the server" 1 "$(( $(count "UFSD052I") - c0 > 0 ? 1 : 0 ))"
n=$(sessions)
check "no session left" 0 "$n"

echo "== C: a job that ends without unlock or close"
run FLKEND LOCKEND
check "the job ended with CC 0000" "OUTPUT CC 0000" "$(cat "$tmp/FLKEND.rc")"
run FLKTRY TRY
check "a lock is granted after the job is gone: TRY=0" 0 "$(out_value "$tmp/FLKTRY.out" TRY)"
n=$(sessions)
check "no session left" 0 "$n"

echo "== E: the server stops while a request is parked"
ids=$(submit FLKHOLD HOLD) || die "could not submit FLKHOLD"
set -- $ids
hjob=$1; hid=$2
wait_holding 90 || die "FLKHOLD never held the lock"
ids=$(submit FLKWAIT WAIT) || die "could not submit FLKWAIT"
set -- $ids
wjob=$1; wid=$2
for ((i = 0; i < 90; i += 2)); do
    [ "$(sessions)" = 2 ] && break
    sleep 2
done
n=$(sessions)
check "FLKHOLD and FLKWAIT have a session" 2 "$n"
n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
w0=$(count "UFSD098W")
console "/P UFSD" 1 >/dev/null
wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 90 || die "UFSD did not stop with a request parked"
check "no client still in flight at the end (no UFSD098W)" 0 "$(( $(count "UFSD098W") - w0 ))"
wait_output "$wjob" "$wid" 90 || die "FLKWAIT did not leave the router"
fetch "$wjob" "$wid"
check "the parked call returned an error, not a lock" 1 "$([ "$(out_value "$tmp/FLKWAIT.out" WAIT)" != 0 ] && echo 1 || echo 0)"
c1=$(count "IEF450I FLKHOLD")
console "/C FLKHOLD" 1 >/dev/null
wait_for "IEF450I FLKHOLD" $((c1 + 1)) 60 || echo "   (no IEF450I for FLKHOLD)"
n=$(count "UFSD001I UFSD ")
console "/S UFSD" 1 >/dev/null
wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up again"

echo "== F: a call that waits, and its job is cancelled"
ids=$(submit FLKHOLD HOLD) || die "could not submit FLKHOLD"
set -- $ids
hjob=$1; hid=$2
wait_holding 90 || die "FLKHOLD never held the lock"
st0=$(stats)
echo "   free request blocks, in flight, before: $st0"
ids=$(submit FLKWAIT WAIT) || die "could not submit FLKWAIT"
set -- $ids
wjob=$1; wid=$2
for ((i = 0; i < 90; i += 2)); do
    [ "$(sessions)" = 2 ] && break
    sleep 2
done
st1=$(stats)
echo "   with the call parked: $st1"
check "the parked call holds one request block and is in flight" "$(( ${st0% *} - 1 )) $(( ${st0#* } + 1 ))" "$st1"
c0=$(count "UFSD052I")
c1=$(count "IEF450I FLKWAIT")
console "/C FLKWAIT" 1 >/dev/null
wait_for "IEF450I FLKWAIT" $((c1 + 1)) 60 || echo "   (no IEF450I for FLKWAIT)"
for ((i = 0; i < 40; i += 2)); do
    [ "$(sessions)" = 1 ] && break
    sleep 2
done
n=$(sessions)
check "the cancelled waiter's session was released, FLKHOLD's stays" 1 "$n"
check "the server said so (UFSD052I)" 1 "$(( $(count "UFSD052I") - c0 > 0 ? 1 : 0 ))"
st2=$(stats)
echo "   after: $st2"
check "the request block is back and the in-flight count is given back" "$st0" "$st2"
console "/C FLKHOLD" 1 >/dev/null
sleep 5
n=$(prune)
check "SESSIONS PRUNE released FLKHOLD's session" 1 "$n"

echo "== G: the waiter's job is cancelled, the holder unlocks before the server looks"
st0=$(stats)
echo "   free request blocks, in flight, before: $st0"
ids=$(submit FLKLATE LATE) || die "could not submit FLKLATE"
set -- $ids
ljob=$1; lid=$2
wait_holding 90 || die "FLKLATE never held the lock"
ids=$(submit FLKWAIT WAIT) || die "could not submit FLKWAIT"
set -- $ids
wjob=$1; wid=$2
for ((i = 0; i < 60; i += 2)); do
    [ "$(sessions)" = 2 ] && break
    sleep 2
done
n=$(sessions)
check "FLKLATE and FLKWAIT have a session" 2 "$n"
c0=$(count "UFSD052I")
c1=$(count "IEF450I FLKWAIT")
c2=$(count "IEF404I FLKLATE")
console "/C FLKWAIT" 1 >/dev/null
pump_until "IEF450I FLKWAIT" $((c1 + 1)) 60 || echo "   (no IEF450I for FLKWAIT)"
check "the waiter was cancelled" 1 "$(( $(count "IEF450I FLKWAIT") - c1 ))"
check "the holder still runs when the waiter has ended" 0 "$(( $(count "IEF404I FLKLATE") - c2 ))"
pump_until "IEF404I FLKLATE" $((c2 + 1)) 90 || echo "   (FLKLATE did not end)"
fetch "$ljob" "$lid"
check "FLKLATE unlocked: UNLOCK=0" 0 "$(out_value "$tmp/FLKLATE.out" UNLOCK)"
sleep 8
st1=$(stats)
echo "   after: $st1"
check "the server answers, the request block and the in-flight count are back" "$st0" "$st1"
for ((i = 0; i < 20; i += 2)); do
    [ "$(sessions)" = 0 ] && break
    sleep 2
done
n=$(sessions)
check "no session left" 0 "$n"
check "the server released the cancelled waiter's session (UFSD052I)" 1 "$(( $(count "UFSD052I") - c0 > 0 ? 1 : 0 ))"

echo "== D: the console"
check "no abend but the cancel (S222)" 0 "$(( $(abends) - a0 ))"
check "no UFSD error message" 0 "$(( $(console "" | grep -a -c -E 'UFSD[0-9]{3}E') - e0 ))"

[ "$fail" = 0 ] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
