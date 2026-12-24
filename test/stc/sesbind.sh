#!/bin/bash
# sesbind.sh [--no-swap]
#
# STC test for the binding of a session to its address space (#309).  A session
# belongs to the address space that opened it: a request that carries the right
# token from another address space is answered UFSD_RC_BADSESS and changes
# nothing.  TSTUFSSO (test/mvs/tstufsso.c) is both jobs:
#
#   OWN        opens a session and a file, waits about 100 seconds, then
#              writes to the file again, and prints its size and the owner
#              the session has
#   FOREIGN    runs meanwhile in another initiator, with the token of OWN
#              (read from SESSIONS) and the fd of its file: STATFS, SETUSER,
#              FWRITE, FREAD, FCLOSE and SESS_CLOSE
#
#   A  the foreign requests    each answered 16 (UFSD_RC_BADSESS)
#   B  the owning job          its file is the size it wrote, the fd was not
#                              closed, the session was not closed and the
#                              owner is still IBMUSER (its file belongs to uid 1000,
#                              what /etc/passwd of the container says); the session is gone
#                              after the job's own close
#   C  no UFSD error message and no abend on the console meanwhile
#
# A server that looks at the token only fails A and B.  Run both builds and
# keep the output: the one that fails and the one that passes are the evidence.
#
# Two address spaces are two initiators: the script starts initiator 2 and
# leaves the drain of sesprune.sh alone.
#
# Throwaway container only; the environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints.  From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/sesbind.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/sesprune.sh does.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sesbind.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

BADSESS=16
FD=0

# ---- helpers ----------------------------------------------------------

# job_jcl NAME PARM   the JCL of one TSTUFSSO job
job_jcl() {
    cat <<JCL
//$1 JOB (ACCT),'SESBIND',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=TSTUFSSO,PARM='$2',REGION=8M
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

# collect JOBNAME JOBID FILE   the SYSPRINT lines of a job into FILE
collect() {
    : > "$3"
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$1/$2/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"])' |
    while read -r id dd; do
        [ "$dd" = SYSPRINT ] || continue
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$1/$2/files/$id/records" >> "$3"
    done
}

# out_value FILE KEY   the value of "KEY=value" in a job's output
out_value() { sed -n "s/.*[ ]$2=\([0-9A-Za-z]*\).*/\1/p" "$1" | head -1; }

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

# ---- the build under test ------------------------------------------------

if [ "$swap" = 1 ]; then
    swap_in
fi
echo "== running build"
console "" | grep -a "UFSD001I" | tail -1 | sed 's/^/   /'

echo "== TSTUFSSO into the test library"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSSO --target env > "$tmp/mbt.txt" 2>&1 || { tail -15 "$tmp/mbt.txt"; die "mbt test failed"; }
testlib=$(sed -n 's/.*Test library: *\([A-Z0-9.]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
[ -n "$testlib" ] || die "no test library in the mbt output"
echo "   $testlib"

echo "== two initiators run the two jobs"
console '/$SI2' 1 >/dev/null
sleep 3
console '/$DI' 1 >/dev/null
sleep 2
console "" | grep -a 'INIT  [12] ' | tail -2 | sed 's/^/   /'

e0=$(console "" | grep -a -c -E 'UFSD[0-9]{3}E'); a0=$(abends)

echo "== the owning job"
ids=$(submit SESOWN OWN) || die "could not submit SESOWN"
set -- $ids
ojob=$1; oid=$2
tok=""
for ((i = 0; i < 40; i++)); do
    n=$(sessions 2>/dev/null)
    if [ "$n" = 1 ]; then
        tok=$(sed -n 's/.*UFSD051I.*TOKEN=\([0-9A-F]*\).*/\1/p' "$tmp/sessions.txt" | head -1)
        break
    fi
    sleep 2
done
[ -n "$tok" ] || die "SESOWN has no session"
echo "   the session of SESOWN: token $tok"

echo "== A: the foreign job presents that token and fd $FD"
ids=$(submit SESFRN "FOREIGN,$tok,$FD") || die "could not submit SESFRN"
set -- $ids
fjob=$1; fid=$2
wait_output "$fjob" "$fid" 120 || die "SESFRN did not end"
collect "$fjob" "$fid" "$tmp/SESFRN.out"
sed 's/^/   /' "$tmp/SESFRN.out"
check "the foreign job ended with CC 0000" "OUTPUT CC 0000" "$(job_state "$fjob" "$fid")"
for op in statfs setuser fwrite fread; do
    check "$op with the other session's token" "$BADSESS" "$(out_value "$tmp/SESFRN.out" $op)"
done

echo "== B: the owning job"
wait_output "$ojob" "$oid" 200 || die "SESOWN did not end"
collect "$ojob" "$oid" "$tmp/SESOWN.out"
sed 's/^/   /' "$tmp/SESOWN.out"
check "the owning job ended with CC 0000" "OUTPUT CC 0000" "$(job_state "$ojob" "$oid")"
check "the fd it opened is the one the foreign job used" "$FD" "$(out_value "$tmp/SESOWN.out" FD)"
check "its session was not closed, its fd not closed, nothing written to its file: it wrote 100 + 100 bytes" 200 "$(out_value "$tmp/SESOWN.out" OWNSIZE)"
check "its last request was answered" 0 "$(out_value "$tmp/SESOWN.out" OWNRC)"
# a format 2 disk stores the uid: IBMUSER is 1000 in the /etc/passwd UFSFMT writes
check "the owner of its session is unchanged (its file is uid 1000's)" 1000 "$(out_value "$tmp/SESOWN.out" OWNER)"
n=$(sessions)
check "no session left after its own close" 0 "$n"

echo "== C: the console"
check "no abend" 0 "$(( $(abends) - a0 ))"
check "no UFSD error message" 0 "$(( $(console "" | grep -a -c -E 'UFSD[0-9]{3}E') - e0 ))"

[ "$fail" = 0 ] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
