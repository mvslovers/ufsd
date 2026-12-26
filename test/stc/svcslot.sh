#!/bin/bash
# svcslot.sh [--no-swap]
#
# STC test of plan-2.0 C.2 and C.10: UFSD takes an SVC slot at start and the
# slot comes back after
#
#   a stop         /P UFSD, with callers hammering the SVC
#   a cancel       /C UFSD, the same (the ESTAE runs with S222)
#   an abend       the server abends in its own task (TSTUFSAB corrupts a
#                  pointer in the anchor and asks for a file open); the
#                  caller parked on that very request is woken
#   an orphan      that still holds the slot, as a server leaves it that goes
#                  without its ESTAE (this system has no FORCE): TSTUFSAB
#                  ORPHAN makes the state from a cancelled UFSD; the next
#                  start's reclaim gives the slot back
#   a changed      entry that no longer names the routine (TSTUFSAB UNHOOK):
#   entry          the abend path says the slot was NOT given back (UFSD097W)
#                  and the next start's reclaim says UFSD175W
#
# Each time the SVC table is read back by TSTUFSSV PARM='PEEK 238' -- a batch
# job, unauthorized, problem state, so what it reads is what any program sees
# -- and compared with the entry UFSD found in the slot (UFSD167I, "ENTRY
# WAS"): the invalid-SVC routine's address, not zero.  The callers are
# TSTUFSSV PARM='HAMMER n' jobs: they PING through the SVC until the routine
# turns them away, and must end with return code 0 (told "UFSD is going
# away"), not with an abend.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/svcslot.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, then puts TSTUFSSV and TSTUFSAB into the test library with `mbt test
# --mvs` (IBMUSER.UFSD.V2R0M0D.TESTLIB; TESTLIB=dsn names another one).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
for a in "$@"; do
    case "$a" in
        --no-swap) swap=0 ;;
        *) echo "svcslot.sh: unknown option $a" >&2; exit 2 ;;
    esac
done

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/svcslot.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

testlib=${TESTLIB:-$MBT_TARGET_HLQ.UFSD.V2R0M0D.TESTLIB}
svc=238
nhammer=5                  # one per initiator that takes class A, once 4 to 6 are started

# program NAME PGM PARM [JOBNAME]   a one-step job file in $tmp/NAME.jcl
program() {
    cat > "$tmp/$1.jcl" <<JCL
//${4:-$1}  JOB (ACCT),'SVC SLOT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S1       EXEC PGM=$2,PARM='$3'
//STEPLIB  DD  DISP=SHR,DSN=$testlib
//SYSPRINT DD  SYSOUT=*
//STDOUT   DD  SYSOUT=*
//
JCL
}

# peek NAME   what the SVC table holds at $svc, "w0 w1" (job run, spool read)
peek() {
    program "$1" TSTUFSSV "PEEK $svc" PEEK
    run_job "$1" "$tmp/$1.jcl" >/dev/null
    job_ok "$1" || { echo "peek job failed: $(cat "$tmp/$1.job")"; echo "?"; return; }
    cat "$tmp"/"$1".*.txt | grep -a "TSTUFSSV PEEK SVC $svc ENTRY" |
        sed 's/.*ENTRY //' | tr -d '\r' | head -1
}

stop_ufsd() {
    local n
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 90 || die "UFSD did not stop"
    sleep 3
}

# ended_count   how often the console says the started task UFSD ended
ended_count() { count 'HASP395 UFSD     ENDED'; }

cancel_ufsd() {
    local n e
    n=$(count "UFSD097W ABEND SHUTDOWN")
    e=$(ended_count)
    console "/C UFSD" 1 >/dev/null
    wait_for "UFSD097W ABEND SHUTDOWN" $((n + 1)) 90 || die "UFSD did not end on /C"
    wait_for 'HASP395 UFSD     ENDED' $((e + 1)) 120 || die "the address space of UFSD did not end"
    sleep 3
}

start_ufsd() {
    local n
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 120 || die "UFSD did not come up"
}

# hammer_start   submit $nhammer HAMMER jobs, leave them running
hammer_start() {
    local i
    hjobs=()
    for ((i = 1; i <= nhammer; i++)); do
        program "hm$i" TSTUFSSV "HAMMER 3000000" "HM$i"
        hjobs+=("$(submit_job "$tmp/hm$i.jcl")")
    done
    sleep 10                                      # they are in the loop by now
}

# hammer_end TAG   wait for them.  Each must have ended told "UFSD is going
# away" (CC 0).  CC 4 is a caller the dispatcher held back between its look at
# the anchor and its SVC while the slot was given back (the invalid-SVC abend
# of the system, in its own task): the window every dynamic SVC has, counted
# and said, not failed.  Anything else is a failure.
hammer_end() {
    local i j calls cc worked=0 window=0
    i=0
    for j in "${hjobs[@]}"; do
        i=$((i + 1))
        rm -f "$tmp"/hm$i.*.txt
        wait_job "hm$i" $j >/dev/null
        calls=$(cat "$tmp"/hm$i.*.txt | grep -a "TSTUFSSV HAMMER:" | head -1)
        echo "   hammer $i: $calls"
        cc=$(sed -n 's/.* CC \([0-9]*\).*/\1/p' "$tmp/hm$i.job")
        case "$cc" in
            0000) ;;
            0004) window=$((window + 1)) ;;
            *) check "$1: hammer $i ended with CC 0 (told) or CC 4 (the window)" 0000 "${cc:-ABEND}" ;;
        esac
        [ "$(echo "$calls" | awk '{ print ($3+0 >= 100) }')" = 1 ] && worked=$((worked + 1))
    done
    check "$1: at least one caller was at work when UFSD went" 1 "$((worked >= 1))"
    [ "$window" -gt 0 ] && echo "   note: $window caller(s) were held back between the look at the anchor and the SVC"
    return 0
}

errors() { console "" | grep -a -c -E "UFSD[0-9]{3}E|IEA995I|ABEND|S0C|S0D"; }

echo "== the container, the library and the starting point"
for i in 4 5 6; do console "/\$S I$i" 1 >/dev/null; done   # more initiators: more callers at once
[ "$swap" = 1 ] && swap_in
# The test library holds only what the last `mbt test --mvs` put there.  Put the
# two programs of this script there, which also runs them once against the server
# that was just started: TSTUFSSV in full, TSTUFSAB without PARM, i.e. doing nothing.
echo "== TSTUFSSV and TSTUFSAB into the test library (and TSTUFSSV against the server)"
(cd "$here/../.." && mbt test --mvs --target env -only TSTUFSSV -only TSTUFSAB \
    > "$tmp/mbt-test.txt" 2>&1)
check "TSTUFSSV passes unauthorized against the server that was just started" 0 "$?"
grep -a "TSTUFSSV \|TSTUFSAB \|assertions" "$tmp/mbt-test.txt"
console "" | grep -a "UFSD001I UFSD " | tail -1
efree=$(console "" | grep -a "UFSD167I SVC $svc TAKEN" | tail -1 | sed 's/.*ENTRY WAS \([0-9A-F]*\) \([0-9A-F]*\),.*/\1 \2/')
routine=$(console "" | grep -a "UFSD167I SVC $svc TAKEN" | tail -1 | sed 's/.*ROUTINE AT \([0-9A-F]*\).*/\1/')
echo "   entry was $efree; the routine is at $routine"
[ -n "$efree" ] || die "UFSD167I not on the console: the server under test does not take an SVC"

echo "== taken"
got=$(peek peek0)
echo "   slot reads: $got"
check "the slot names the routine, type 3 (C0)" "$routine C0000000" "$got"
check "UFSD found the invalid-SVC entry, not zero" 1 "$(echo "$efree" | grep -q '^00000000' && echo 0 || echo 1)"

echo "== stop, with callers in the SVC"
e0=$(errors)
hammer_start
stop_ufsd
hammer_end stop
got=$(peek peek1)
echo "   slot reads: $got"
check "after the stop the slot holds what it held before" "$efree" "$got"
check "the console reads the entry back" 1 \
      "$(count "UFSD169I SVC $svc GIVEN BACK, ENTRY READS $efree" | awk '{ print ($1 >= 1) }')"
check "the clean stop frees the CSA (UFSD096I)" 1 "$(count 'UFSD096I CSA FREED' | awk '{ print ($1 >= 1) }')"
echo "   console: $(console '' | grep -a 'UFSD171I' | tail -1)"
check "no abend and no error message on the console" 0 "$(( $(errors) - e0 ))"

echo "== start again: taken"
start_ufsd
got=$(peek peek2)
echo "   slot reads: $got"
check "taken again" "C0000000" "$(echo "$got" | awk '{ print $2 }')"
routine=$(console "" | grep -a "UFSD167I SVC $svc TAKEN" | tail -1 | sed 's/.*ROUTINE AT \([0-9A-F]*\).*/\1/')
check "the slot names the new routine" "$routine" "$(echo "$got" | awk '{ print $1 }')"

echo "== cancel (/C UFSD: S222, the ESTAE), with callers in the SVC"
e0=$(errors)
hammer_start
cancel_ufsd
hammer_end cancel
got=$(peek peek3)
echo "   slot reads: $got"
check "after the cancel the slot holds what it held before" "$efree" "$got"
check "the last message of the abend path says the slot was given back" 1 \
      "$(console '' | grep -a 'UFSD097W' | tail -1 | grep -c "SVC $svc GIVEN BACK")"

echo "== start after the cancel: the orphan is reclaimed"
r0=$(count "UFSD004I ORPHANED PREDECESSOR RECLAIMED")
start_ufsd
check "the start reclaims the CSA of the cancelled server (UFSD004I)" 1 \
      "$(( $(count 'UFSD004I ORPHANED PREDECESSOR RECLAIMED') - r0 ))"
got=$(peek peek4)
check "taken again" "C0000000" "$(echo "$got" | awk '{ print $2 }')"

echo "== abend of the server (TSTUFSAB corrupts a pointer in the anchor)"
n=$(count "UFSD097W ABEND SHUTDOWN")
e=$(ended_count)
program ab TSTUFSAB KILL AB
run_job ab "$tmp/ab.jcl" >/dev/null
cat "$tmp"/ab.*.txt | grep -a "TSTUFSAB"
check "the caller parked on the request in service is told UFSD is going away (CC 0)" 0 \
      "$(grep -q 'CC 0000' "$tmp/ab.job" && echo 0 || echo 1)"
wait_for "UFSD097W ABEND SHUTDOWN" $((n + 1)) 90 || echo "   (no UFSD097W for the abend)"
wait_for 'HASP395 UFSD     ENDED' $((e + 1)) 120 || die "the address space of UFSD did not end"
sleep 3
console "" | grep -a "UFSD098E\|UFSD097W\|IEF450I UFSD" | tail -3
got=$(peek peek5)
echo "   slot reads: $got"
check "after the abend the slot holds what it held before" "$efree" "$got"
check "the last message of the abend path says the slot was given back" 1 \
      "$(console '' | grep -a 'UFSD097W' | tail -1 | grep -c "SVC $svc GIVEN BACK")"
r0=$(count "UFSD004I ORPHANED PREDECESSOR RECLAIMED")
start_ufsd
check "the start reclaims the CSA of the abended server (UFSD004I)" 1 \
      "$(( $(count 'UFSD004I ORPHANED PREDECESSOR RECLAIMED') - r0 ))"

echo "== an orphan that still holds the slot (what a server leaves that goes without its ESTAE)"
cancel_ufsd
program or TSTUFSAB ORPHAN OR
run_job or "$tmp/or.jcl" >/dev/null
cat "$tmp"/or.*.txt | grep -a "TSTUFSAB ORPHAN"
got=$(peek peek6)
echo "   slot reads: $got"
check "the orphan holds the slot (the routine's address, type 3)" "$routine C0000000" "$got"
r0=$(count "RECLAIM: SVC $svc GIVEN BACK")
start_ufsd
check "the reclaim of the next start gives the slot back (UFSD144I)" 1 \
      "$(( $(count "RECLAIM: SVC $svc GIVEN BACK") - r0 ))"
check "and the take that follows finds the entry as it was (UFSD167I)" "$efree" \
      "$(console '' | grep -a "UFSD167I SVC $svc TAKEN" | tail -1 | sed 's/.*ENTRY WAS \([0-9A-F]*\) \([0-9A-F]*\),.*/\1 \2/' | tr -d '\r')"

echo "== an entry that no longer names the routine when UFSD goes"
program un TSTUFSAB UNHOOK UN
run_job un "$tmp/un.jcl" >/dev/null
cat "$tmp"/un.*.txt | grep -a "TSTUFSAB UNHOOK"
cancel_ufsd
console "" | grep -a "UFSD097W" | tail -1
check "the last message of the abend path says the slot was NOT given back" 1 \
      "$(console '' | grep -a 'UFSD097W' | tail -1 | grep -c "SVC $svc NOT GIVEN BACK")"
r0=$(count "UFSD175W RECLAIM: SVC $svc NOT GIVEN BACK")
start_ufsd
console "" | grep -a "UFSD175W" | tail -1
check "the reclaim of the next start says so too (UFSD175W)" 1 \
      "$(( $(count "UFSD175W RECLAIM: SVC $svc NOT GIVEN BACK") - r0 ))"
got=$(peek peek8)
check "and the slot, free again, is taken" "C0000000" "$(echo "$got" | awk '{ print $2 }')"

echo "== end: clean stop leaves the slot as found"
stop_ufsd
got=$(peek peek7)
echo "   slot reads: $got"
check "after the final stop the slot holds what it held at the first start" "$efree" "$got"
start_ufsd

if [ "$fail" = 0 ]; then
    echo "== all checks passed"
else
    echo "== a check FAILED"
fi
rm -rf "$tmp"
exit "$fail"
