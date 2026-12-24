#!/bin/bash
# sesjob.sh [--no-swap]
#
# STC test for the binding of a session to the job (#313).  A session belongs
# to the job that opened it, as well as to the address space: an initiator
# keeps its address space from job to job, so a job that runs after another in
# the same initiator has the same ASCB and ASID.  TSTUFSSO
# (test/mvs/tstufsso.c) is both jobs:
#
#   LEFT       opens a session and a file, prints the token and the fd, and ends
#              without closing either
#   STOLEN     the next job in the same initiator, with no session of its own:
#              it presents that token and fd -- STATFS, SETUSER, FWRITE, FREAD,
#              FCLOSE, SESS_CLOSE
#
#   A  the requests of STOLEN  STATFS, SETUSER, FWRITE and FREAD are each
#                              answered 16 (UFSD_RC_BADSESS)
#   B  the session             still listed, its file still open; FCLOSE and
#                              SESS_CLOSE did nothing
#   C  the trace               a UFSD_T_BADREPT entry (F=00F3, RC=0005) says the
#                              refusals of one address space were repeated
#   D  SESSIONS PRUNE          releases the session of the job that is gone
#   E  no UFSD error message and no abend on the console meanwhile
#
# A server that compares the address space only fails A and B.  Run both
# builds and keep the output: the one that fails and the one that passes are the
# evidence.
#
# One initiator runs every job (the script drains the other), so the two jobs
# meet in the same address space, the case that matters.
#
# Throwaway container only; the environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints.  From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/sesjob.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/sesbind.sh does.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[[ "${1:-}" == "--no-swap" ]] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sesjob.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

BADSESS=16

# ---- helpers ----------------------------------------------------------

# job_jcl NAME PARM   the JCL of one TSTUFSSO job
job_jcl() {
    local name=$1 parm=$2

    cat <<JCL
//$name JOB (ACCT),'SESJOB',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=TSTUFSSO,PARM='$parm',REGION=8M
//STEPLIB  DD DSN=$testlib,DISP=SHR
//         DD DSN=UFSD.DEV.LINKLIB,DISP=SHR
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//SYSUDUMP DD SYSOUT=*
//
JCL
}

# run NAME PARM    one job, to its end; the SYSPRINT lines are in $tmp/NAME.out,
# "STATUS RETCODE" in $tmp/NAME.rc
run() {
    local name=$1 parm=$2 resp jobname jobid st i
    job_jcl "$name" "$parm" > "$tmp/$name.jcl"
    resp=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
           --data-binary @"$tmp/$name.jcl" -X PUT "$mvsmf/restjobs/jobs") || die "could not submit $name"
    jobname=$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["jobname"])' "$resp") || die "no job name for $name"
    jobid=$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["jobid"])' "$resp") || die "no job id for $name"
    for ((i = 0; i < 150; i++)); do
        st=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jobname/$jobid" |
             python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))')
        case "$st" in OUTPUT*) break ;; *) ;; esac
        sleep 1
    done
    case "$st" in OUTPUT*) ;; *) die "$jobname did not end" ;; esac
    : > "$tmp/$name.out"
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jobname/$jobid/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"])' |
    while read -r id dd; do
        [[ "$dd" == SYSPRINT ]] || continue
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$jobname/$jobid/files/$id/records" >> "$tmp/$name.out"
    done
    echo "$st" > "$tmp/$name.rc"
    echo "   $jobname $jobid: $st"
    sed 's/^/   | /' "$tmp/$name.out"
}

# out_value FILE KEY   the value of "KEY=value" in a job's output
out_value() {
    local file=$1 key=$2

    sed -n "s/.*[ ]$key=\([0-9A-Za-z]*\).*/\1/p" "$file" | head -1
}

# abends   how many console lines name an abend
abends() { console "" | grep -a -c "ABEND"; }

# sessions   F UFSD,SESSIONS; the list goes to stderr, the number to stdout
sessions() {
    local n0
    n0=$(count "UFSD050I")
    console "/F UFSD,SESSIONS" 1 >/dev/null
    wait_for "UFSD050I" $((n0 + 1)) 20 || die "no answer to SESSIONS"
    sleep 1
    console "" | awk '/UFSD050I/ { buf = $0; next } buf != "" && /UFSD051I/ { buf = buf "\n" $0 } END { print buf }' > "$tmp/sessions.txt"
    sed 's/^/   /' "$tmp/sessions.txt" >&2
    head -1 "$tmp/sessions.txt" | sed -n 's/.*ACTIVE SESSIONS: \([0-9]*\).*/\1/p'
}

# prune   F UFSD,SESSIONS PRUNE; prints the number the total says
prune() {
    local n0
    n0=$(count "UFSD053I")
    console "/F UFSD,SESSIONS PRUNE" 1 >/dev/null
    wait_for "UFSD053I" $((n0 + 1)) 20 || die "no answer to SESSIONS PRUNE"
    sleep 1
    console "" | grep -a -F "UFSD053I" | tail -1 | sed 's/^/   /' >&2
    console "" | grep -a -F "UFSD053I" | tail -1 | sed -n 's/.*PRUNE: \([0-9]*\) STALE.*/\1/p'
}

# rept ASID   F UFSD,TRACE DUMP; prints how many repeated-refusal entries (F=00F3)
# the dump holds for the address space.  The trace ring is not cleared by a
# restart of UFSD, so a run counts what it adds.
rept() {
    local asid=$1 n0
    n0=$(count "UFSD080I TRACE DUMP")
    console "/F UFSD,TRACE DUMP" 1 >/dev/null
    wait_for "UFSD080I TRACE DUMP" $((n0 + 1)) 20 || die "no answer to TRACE DUMP"
    sleep 2
    console "" | awk '/UFSD080I/ { n = 0; next } /UFSD081I/ && /F=00F3 RC=0005 SESS=0000'"$asid"'/ { n++ } END { print n + 0 }'
}

# ---- the build under test ------------------------------------------------

if [[ "$swap" == 1 ]]; then
    swap_in
fi
echo "== running build"
console "" | grep -a "UFSD001I" | tail -1 | sed 's/^/   /'

echo "== TSTUFSSO into the test library"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSSO --target env > "$tmp/mbt.txt" 2>&1 || { tail -15 "$tmp/mbt.txt"; die "mbt test failed"; }
testlib=$(sed -n 's/.*Test library: *\([A-Z0-9.]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
[[ -n "$testlib" ]] || die "no test library in the mbt output"
echo "   $testlib"

echo "== one initiator runs every job"
console '/$PI2' 1 >/dev/null
sleep 3
console '/$DI' 1 >/dev/null
sleep 2
console "" | grep -a 'INIT  [12] ' | tail -2 | sed 's/^/   /'

e0=$(console "" | grep -a -c -E 'UFSD[0-9]{3}E'); a0=$(abends)
n=$(sessions)
check "no session before the test" 0 "$n"
console "/F UFSD,TRACE ON" 1 >/dev/null
sleep 2

echo "== the job that leaves its session"
run SESLEFT LEFT
check "the job ended with CC 0000" "OUTPUT CC 0000" "$(cat "$tmp/SESLEFT.rc")"
tok=$(out_value "$tmp/SESLEFT.out" TOKEN)
fd=$(out_value "$tmp/SESLEFT.out" FD)
[[ -n "$tok" && -n "$fd" ]] || die "SESLEFT printed no token and fd"
n=$(sessions)
check "its session is listed" 1 "$n"
check "with its file open" 1 "$(sed -n 's/.*FDS=\([0-9]*\)\/.*/\1/p' "$tmp/sessions.txt" | tail -1)"
asid=$(sed -n 's/.*ASID=\([0-9A-F]*\) .*/\1/p' "$tmp/sessions.txt" | tail -1)

r0=$(rept "$asid")

echo "== A: the next job in the initiator presents that token and fd $fd"
run SESSTOL "STOLEN,$tok,$fd"
check "the job ended with CC 0000" "OUTPUT CC 0000" "$(cat "$tmp/SESSTOL.rc")"
for op in statfs setuser fwrite fread; do
    check "$op with the other job's token" "$BADSESS" "$(out_value "$tmp/SESSTOL.out" $op)"
done

echo "== B: the session of the job that left"
n=$(sessions)
check "still listed" 1 "$n"
check "its file still open" 1 "$(sed -n 's/.*FDS=\([0-9]*\)\/.*/\1/p' "$tmp/sessions.txt" | tail -1)"
check "from the same address space" "$asid" "$(sed -n 's/.*ASID=\([0-9A-F]*\) .*/\1/p' "$tmp/sessions.txt" | tail -1)"

echo "== C: the trace"
r1=$(rept "$asid")
check "a repeated-refusal entry for the address space" 1 "$(( r1 - r0 > 0 ? 1 : 0 ))"

echo "== D: SESSIONS PRUNE"
n=$(prune)
check "released the session of the job that is gone" 1 "$n"
n=$(sessions)
check "no session left" 0 "$n"

echo "== E: the console"
check "no abend" 0 "$(( $(abends) - a0 ))"
check "no UFSD error message" 0 "$(( $(console "" | grep -a -c -E 'UFSD[0-9]{3}E') - e0 ))"

[[ "$fail" == 0 ]] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
