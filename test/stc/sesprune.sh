#!/bin/bash
# sesprune.sh [--no-swap]
#
# STC test for the session of a batch job that is gone (#228).  A batch job runs
# in the address space of its initiator, and the initiator keeps that address
# space when the job ends, so the check "is the ASID of the session's owner still
# assigned?" says "alive" for a job that has ended -- cancelled, or ended
# normally without ufs_fclose()/ufsfree().  SESSIONS PRUNE then released nothing,
# and the blocks of a file that had lost its last name stayed held until UFSD
# was restarted.
#
# One initiator runs every job (the script drains the other), so the jobs below
# meet in the same address space, the case that matters.  TSTUFSSO
# (test/mvs/tstufsso.c) is the job: LEAK makes a file of about 40 KB, takes its
# name away and ends without closing; HOLD does the same and waits to be
# cancelled; FREE prints the free blocks of /u/ibmuser.
#
#   A  LEAK ends normally         the session is listed (FDS=1), SESSIONS PRUNE
#                                 releases it, the blocks come back
#   B  HOLD, then cancelled       while the job runs PRUNE releases nothing and
#                                 the session stays; after C SESHOLD it is
#                                 released and the blocks come back
#   C  LEAK, LEAK (same name)     the second job's session open releases the
#                                 first one's: one session is listed, not two;
#                                 PRUNE releases the second
#   D  no UFSD error message and no abend on the console meanwhile
#
# A server that only looks at the ASID fails A, B (after the cancel) and C.  Run
# both builds and keep the output: the one that fails and the one that passes
# are the evidence.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/sesprune.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/mountchk.sh does.  It puts TSTUFSSO into the test library
# (`mbt test --mvs --only TSTUFSSO`; the module is run once with SKIP).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sesprune.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

# ---- helpers ----------------------------------------------------------

# job_jcl NAME PARM   the JCL of one TSTUFSSO job
job_jcl() {
    cat <<JCL
//$1 JOB (ACCT),'SESPRUNE',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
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

# run NAME PARM    one job, to its end; the SYSPRINT lines are in $tmp/NAME.out
run() {
    local ids
    ids=$(submit "$1" "$2") || die "could not submit $1"
    set -- $1 $2 $ids
    wait_output "$3" "$4" 150 || die "$3 did not end"
    : > "$tmp/$1.out"
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$3/$4/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"])' |
    while read -r id dd; do
        [ "$dd" = SYSPRINT ] || continue
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$3/$4/files/$id/records" >> "$tmp/$1.out"
    done
    job_state "$3" "$4" > "$tmp/$1.rc"
    echo "   $3 $4: $(cat "$tmp/$1.rc")"
}

# out_value FILE KEY   the n of "TSTUFSSO KEY=n" in a job's output
out_value() { sed -n "s/.*TSTUFSSO $2=\([0-9]*\).*/\1/p" "$1" | head -1; }

# last_line PATTERN   the last console line with PATTERN
last_line() { console "" | grep -a -F -- "$1" | tail -1; }

# abends   how many console lines name an abend other than S222, the cancel
abends() { console "" | grep -a "ABEND" | grep -a -v -c "S222"; }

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
    last_line "UFSD053I" | sed 's/^/   /' >&2
    last_line "UFSD053I" | sed -n 's/.*PRUNE: \([0-9]*\) STALE.*/\1/p'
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

echo "== one initiator runs every job"
console '/$PI2' 1 >/dev/null
sleep 3
console '/$DI' 1 >/dev/null
sleep 2
console "" | grep -a 'INIT  [12] ' | tail -2 | sed 's/^/   /'

e0=$(console "" | grep -a -c -E 'UFSD[0-9]{3}E'); a0=$(abends)

echo "== A: a job ends without closing its session"
run SESFRE0 FREE
bfree0=$(out_value "$tmp/SESFRE0.out" FREE)
[ -n "$bfree0" ] || die "no free block count"
run SESLEAK LEAK
check "the job ended with CC 0000" "OUTPUT CC 0000" "$(cat "$tmp/SESLEAK.rc")"
used=$(out_value "$tmp/SESLEAK.out" USED)
echo "   the file held $used blocks of $bfree0 free"
[ -n "$used" ] && [ "$used" -gt 0 ] || die "the job did not make its file"
n=$(sessions)
check "the session of the ended job is listed" 1 "$n"
n=$(prune)
check "SESSIONS PRUNE released it" 1 "$n"
n=$(sessions)
check "no session left" 0 "$n"
run SESFRE1 FREE
check "the blocks of the file are free again" "$bfree0" "$(out_value "$tmp/SESFRE1.out" FREE)"

echo "== B: a job that is cancelled"
ids=$(submit SESHOLD HOLD) || die "could not submit SESHOLD"
set -- $ids
hjob=$1; hid=$2
for ((i = 0; i < 30; i++)); do
    [ "$(sessions 2>/dev/null)" = 1 ] && break
    sleep 2
done
n=$(sessions)
check "the running job has a session" 1 "$n"
n=$(prune)
check "SESSIONS PRUNE releases nothing while the job runs" 0 "$n"
n=$(sessions)
check "the session of the running job stays" 1 "$n"
c0=$(count "IEF450I SESHOLD")
console "/C SESHOLD" 1 >/dev/null
wait_for "IEF450I SESHOLD" $((c0 + 1)) 60 || echo "   (no IEF450I for SESHOLD)"
wait_output "$hjob" "$hid" 60 || die "SESHOLD did not end"
sleep 3
n=$(sessions)
check "the session of the cancelled job is still listed" 1 "$n"
n=$(prune)
check "SESSIONS PRUNE released it" 1 "$n"
run SESFRE2 FREE
check "the blocks of the file are free again" "$bfree0" "$(out_value "$tmp/SESFRE2.out" FREE)"

echo "== C: the same job name again in the same initiator"
run SESLEAK LEAK
run SESLEAK LEAK
n=$(sessions)
check "the second job's open released the first one's session" 1 "$n"
n=$(prune)
check "SESSIONS PRUNE released the second job's session" 1 "$n"
run SESFRE3 FREE
check "the blocks of both files are free again" "$bfree0" "$(out_value "$tmp/SESFRE3.out" FREE)"

echo "== D: the console"
check "no abend but the cancel (S222)" 0 "$(( $(abends) - a0 ))"
check "no UFSD error message" 0 "$(( $(console "" | grep -a -c -E 'UFSD[0-9]{3}E') - e0 ))"

[ "$fail" = 0 ] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
