#!/bin/bash
# stopguard.sh [--no-swap]
#
# STC test of #577 and #604: a start or UFSDCLNP entered while UFSD is stopping
# leaves the common storage alone, and a stop that was cancelled blocks neither.  A normal stop clears ACTIVE first and then goes on
# closing disks, draining and freeing; TSTUFSAB PARM='DELAY n' is a client
# that holds the drain up for n seconds, so that there is something to hit.
#
#   during     S UFSD and S UFSDCLNP while the stop drains: both say UFSD189W
#              and free nothing, the stop ends with UFSD099I, the next start
#              finds nothing to reclaim
#   kept       the client stays longer than the drain waits: UFSD098W, and the
#              next start reclaims
#   killed     the server is cancelled in the middle of its stop: the flag of
#              the stop is left, the address space is gone, the next start
#              reclaims
#   cancelled  a running server is cancelled: UFSDCLNP cleans up
#   reused     the server is cancelled in the middle of its stop and another
#              started task gets its ASCB block: S UFSD, and in a second pass
#              S UFSDCLNP, reclaim while that task runs.  The task says which
#              ASCB it has; a run in which it is not the server's old one
#              proves nothing and ends with exit code 2 (#604)
#
# It adds the procedure SYS2.PROCLIB(UFSIDLE) and removes it again.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2root.sh
#   test/stc/stopguard.sh --no-swap
#   mvsce-target down NAME
#
# The library of the test modules is <HLQ>.UFSD.<VRM of mbt.toml>.TESTLIB
# (TESTLIB=dsn names another one); the script puts TSTUFSAB there with `mbt test
# --mvs`.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/stopguard.XXXXXX")
idleproc=
trap '[ -n "$idleproc" ] && delete_ds "$idleproc"; rm -rf "$tmp"' EXIT
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

stc_testlib

# ---- helpers ----------------------------------------------------------

# after MARK PATTERN   how often PATTERN was said since mark MARK
declare -A mark
marks="UFSD002E UFSD004I UFSD096I UFSD098E UFSD098I UFSD098W UFSD099I
       UFSD144I UFSD145I UFSD149I UFSD152W UFSD157W UFSD189W"
note() { local m; for m in $marks; do mark[$m]=$(count "$m "); done; }
since() { echo $(( $(count "$1 ") - ${mark[$1]} )); }
await() { wait_for "$1 " $(( ${mark[$1]} + ${2:-1} )) "${3:-60}" || echo "   (no $1)"; }

# hold SECONDS   a client that keeps the drain waiting that long
hold() {
    cat > "$tmp/hold.jcl" <<JCL
//UFSHOLD  JOB (ACCT),'STOPGUARD',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=TSTUFSAB,PARM='DELAY $1'
//STEPLIB  DD DSN=$testlib,DISP=SHR
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//
JCL
    local n
    n=$(count "TSTUFSAB DELAY ARMED")
    submit_job "$tmp/hold.jcl" >/dev/null || die "submit of the holding job failed"
    wait_for "TSTUFSAB DELAY ARMED" $((n + 1)) 90 || die "the holding job did not arm"
}

# refused_before_free   how many UFSD189W of this section the console log holds
# in front of the stop's UFSD095I.  The order in the log, not the time at which
# the script gets to look.
refused_before_free() {
    console "" | awk -v old="${mark[UFSD189W]}" '
        /UFSD189W / { n++ }
        /UFSD095I / { before = n }
        END { print before - old }'
}

released() {
    wait_for "TSTUFSAB DELAY RELEASED" "$1" 120 || die "the holding job did not end"
}

# ---- setup ------------------------------------------------------------

[ "$swap" = 1 ] && swap_in

echo "== the test modules"
(cd "$here/../.." && mbt test --mvs --target env -only TSTUFSAB \
    > "$tmp/mbt-test.txt" 2>&1) || die "TSTUFSAB not in $testlib"
stc_stop
stc_start

# ---- a start and UFSDCLNP while the stop drains -----------------------

echo "== during: S UFSD and S UFSDCLNP while the stop drains"
r=$(count "TSTUFSAB DELAY RELEASED")
hold 7
note
console "/P UFSD" 1 >/dev/null
await UFSD098I
console "/S UFSD" 1 >/dev/null
await UFSD189W 1 30
console "/S UFSDCLNP" 1 >/dev/null
await UFSD157W 1 30
await UFSD099I
released $((r + 1))
check "both came before the stop gave up the SSCT" 2 "$(refused_before_free)"
check "both were refused (UFSD189W)" 2 "$(since UFSD189W)"
check "the start gave up (UFSD002E)" 1 "$(since UFSD002E)"
check "UFSDCLNP gave up (UFSD157W)" 1 "$(since UFSD157W)"
check "neither touched the SSCT (UFSD145I)" 0 "$(since UFSD145I)"
check "the stop freed the CSA itself (UFSD096I)" 1 "$(since UFSD096I)"
check "no abend (UFSD098E)" 0 "$(since UFSD098E)"
note
stc_start
check "the next start had nothing to reclaim (UFSD004I)" 0 "$(since UFSD004I)"

# ---- the stop keeps the CSA --------------------------------------------

echo "== kept: the client stays longer than the drain waits"
r=$(count "TSTUFSAB DELAY RELEASED")
hold 20
note
console "/P UFSD" 1 >/dev/null
await UFSD098W
await UFSD099I
check "the stop kept the CSA (UFSD098W)" 1 "$(since UFSD098W)"
stc_start
check "the next start reclaimed it (UFSD004I)" 1 "$(since UFSD004I)"
check "and was not refused (UFSD189W)" 0 "$(since UFSD189W)"
released $((r + 1))

# ---- the server is cancelled in the middle of its stop -----------------

echo "== killed: C UFSD while the stop drains"
r=$(count "TSTUFSAB DELAY RELEASED")
hold 25
note
e=$(count "IEF450I UFSD ")
console "/P UFSD" 1 >/dev/null
await UFSD098I
sleep 2
console "/C UFSD" 1 >/dev/null
wait_for "IEF450I UFSD " $((e + 1)) 60 || die "UFSD did not end on /C"
check "the stop did not end (UFSD099I)" 0 "$(since UFSD099I)"
sleep 3
stc_start
check "the next start reclaimed the CSA (UFSD004I)" 1 "$(since UFSD004I)"
check "and was not refused (UFSD189W)" 0 "$(since UFSD189W)"
released $((r + 1))

# ---- a running server is cancelled -------------------------------------

echo "== cancelled: C UFSD, then UFSDCLNP"
note
e=$(count "IEF450I UFSD ")
console "/C UFSD" 1 >/dev/null
wait_for "IEF450I UFSD " $((e + 1)) 60 || die "UFSD did not end on /C"
sleep 3
console "/S UFSDCLNP" 1 >/dev/null
await UFSD149I
check "UFSDCLNP cleaned up (UFSD149I)" 1 "$(since UFSD149I)"
check "with nothing left in flight (UFSD152W)" 0 "$(since UFSD152W)"
stc_start
check "the start after it had nothing to reclaim (UFSD004I)" 0 "$(since UFSD004I)"

# ---- ... and another started task gets its ASCB block -------------------

idleproc="SYS2.PROCLIB(UFSIDLE)"
cat > "$tmp/ufsidle" <<JCL
//UFSIDLE  PROC
//IDLE     EXEC PGM=TSTUFSAB,PARM='IDLE 90'
//STEPLIB  DD  DISP=SHR,DSN=$testlib
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
JCL
rc=$(curl -s -o /dev/null -w "%{http_code}" -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
     -H "Content-Type: text/plain" --data-binary @"$tmp/ufsidle" \
     -X PUT "$mvsmf/restfiles/ds/$idleproc")
case "$rc" in 2??) ;; *) die "cannot write $idleproc: HTTP $rc" ;; esac

# ascb PATTERN   the ASCB address of the last console line with PATTERN
ascb() { console "" | grep -a -F -- "$1" | tail -1 | sed -n 's/.*ASCB \([0-9A-F]\{8\}\).*/\1/p'; }

for cmd in UFSD UFSDCLNP; do
    echo "== reused: C UFSD while the stop drains, another task, then S $cmd"
    # A server started when nothing else of this script runs has the block
    # that is handed out first once it has ended.
    stc_stop
    sleep 5
    stc_start
    r=$(count "TSTUFSAB DELAY RELEASED")
    hold 25
    server=$(ascb "TSTUFSAB DELAY ARMED")   # the holding job names it
    [ -n "$server" ] || die "no ASCB of the server"
    note
    e=$(count "IEF450I UFSD ")
    console "/P UFSD" 1 >/dev/null
    await UFSD098I
    sleep 2
    console "/C UFSD" 1 >/dev/null
    wait_for "IEF450I UFSD " $((e + 1)) 60 || die "UFSD did not end on /C"
    check "the stop did not end (UFSD099I)" 0 "$(since UFSD099I)"
    # The holding job ends first: while it runs, its storage takes pieces
    # out of the area the server's ASCB block was freed from.
    released $((r + 1))
    sleep 3
    done_=$(count "HASP395 UFSIDLE  ENDED")
    # Blocks freed earlier may be handed out first: start the task again,
    # each instance keeps its block, until one has the server's.
    for ((n = 1; n <= 8; n++)); do
        i=$(count "TSTUFSAB IDLE IN ASCB")
        console "/S UFSIDLE" 1 >/dev/null
        wait_for "TSTUFSAB IDLE IN ASCB" $((i + 1)) 60 || die "UFSIDLE did not start"
        other=$(ascb "TSTUFSAB IDLE IN ASCB")
        echo "   server ASCB $server, UFSIDLE ASCB $other"
        [ "$server" = "$other" ] && break
    done
    [ "$server" = "$other" ] || die "no UFSIDLE got the server's ASCB block"
    note
    if [ "$cmd" = UFSD ]; then
        stc_start
        check "S UFSD reclaimed the CSA (UFSD004I)" 1 "$(since UFSD004I)"
    else
        console "/S UFSDCLNP" 1 >/dev/null
        await UFSD149I
        check "UFSDCLNP cleaned up (UFSD149I)" 1 "$(since UFSD149I)"
    fi
    check "while the other task still ran" "$done_" "$(count "HASP395 UFSIDLE  ENDED")"
    check "and was not refused (UFSD189W)" 0 "$(since UFSD189W)"
    check "the SVC number was given back already (UFSD144I)" 0 "$(since UFSD144I)"
    [ "$cmd" = UFSD ] || stc_start
    wait_for "HASP395 UFSIDLE  ENDED" $((done_ + n)) 150 || die "UFSIDLE did not end"
done

if [ "$fail" = 0 ]; then
    echo "== all checks passed"
else
    echo "== a check FAILED"
fi
exit "$fail"
