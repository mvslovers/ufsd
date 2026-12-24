#!/bin/bash
# perm.sh [--no-swap]
#
# STC test for the permission checks (plan-2.0 C.5, C.10, #289): an
# unauthorized program reads a file it may read and is refused one it may not.
# The files that are not its own are made by an authorized job first (it
# becomes root with SETIDS), then a job that is not authorized, the user of
# its ACEE (IBMUSER, uid 1000 once the root of the container has been formatted
# by UFSFMT with OWNER IBMUSER and UID 1000), meets them:
#
#   A  SEED          an authorized job makes /u/ibmuser/c3share: a file rw-r--r--, a
#                    file rw-------, a directory rwx------ with a file in it, a
#                    directory rwxrwxrwt with a file of root's, all root's
#   B  SHARE         the unauthorized job (TSTUFSPU): reads the first, is refused
#                    the second (EACCES), cannot search the closed directory,
#                    write, create, remove or rename in a directory of root's,
#                    cannot CHMOD or CHOWN a file of root's (EPERM), and in the
#                    sticky directory may remove its own file, not root's (EPERM)
#   C  SELF          the same program on its own files: it takes bits away from
#                    itself and is refused by them (also what `mbt test --mvs` runs)
#   D  CLEAN         the authorized job removes the tree
#   E  no UFSD error message and no abend on the console meanwhile
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# The root and the mounts of the container have to be format 2, formatted with
# OWNER IBMUSER, UID 1000, GID 100 (UFSFMT FORCE).  From the repository root,
# after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/perm.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/identity.sh does.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/perm.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

cleanup() { rm -rf "$tmp"; }
trap cleanup EXIT

# job_jcl NAME PARM   the JCL of one TSTUFSPU job (no PARM: the program alone)
job_jcl() {
    cat <<JCL
//$1 JOB (ACCT),'PERMISSIONS',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=TSTUFSPU,PARM='$2',REGION=8M
//STEPLIB  DD DSN=$testlib,DISP=SHR
//         DD DSN=UFSD.DEV.LINKLIB,DISP=SHR
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//SYSUDUMP DD SYSOUT=*
//
JCL
}

# run NAME PARM    one job, to its end; the SYSPRINT lines are in $tmp/NAME.out
run() {
    local ids
    job_jcl "$1" "$2" > "$tmp/$1.jcl"
    ids=$(submit_job "$tmp/$1.jcl") || die "could not submit $1"
    wait_job "$1" $ids >/dev/null
    cat "$tmp/$1".*.SYSPRINT.txt > "$tmp/$1.out" 2>/dev/null || : > "$tmp/$1.out"
    sed -n 's/^\(.*\) \(JOB[0-9]*\) \(.*\)$/\2 \3/p' "$tmp/$1.job" | sed 's/^/   /'
    grep -a "TSTUFSPU\|^  FAIL\|passed\|FAILED" "$tmp/$1.out" | sed 's/^/      /'
}

out_has() { grep -a -q -F -- "$2" "$tmp/$1.out" && echo yes || echo no; }
abends() { console "" 20000 | grep -a -c "ABEND"; }
errors() { console "" 20000 | grep -a -c -E 'UFSD[0-9]{3}E'; }

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
echo "== running build"
console "" | grep -a "UFSD001I" | tail -1 | sed 's/^/   /'

echo "== TSTUFSPU into the test library"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSPU --target env > "$tmp/mbt.txt" 2>&1 || { tail -15 "$tmp/mbt.txt"; die "mbt test failed"; }
testlib=$(sed -n 's/.*Test library: *\([A-Z0-9.]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
[ -n "$testlib" ] || die "no test library in the mbt output"
echo "   $testlib"

e0=$(errors); a0=$(abends)

echo "== A: an authorized job makes the files of root's"
run PMSEED SEED
check "the files are made" yes "$(out_has PMSEED 'TSTUFSPU SEEDED OK')"
check "and the job ended with CC 0000" "OUTPUT CC 0000" "$(sed -n 's/.* JOB[0-9]* //p' "$tmp/PMSEED.job")"

echo "== B: a program that is not authorized meets them"
run PMSHARE SHARE
check "the program is the user of its ACEE" 1 "$(grep -a -c 'TSTUFSPU: uid=[0-9]* gid=[0-9]* source=1' "$tmp/PMSHARE.out")"
check "every check passed" yes "$(out_has PMSHARE ' passed ===')"
check "none failed" 0 "$(grep -a -c '^  FAIL' "$tmp/PMSHARE.out")"
check "and the job ended with CC 0000" "OUTPUT CC 0000" "$(sed -n 's/.* JOB[0-9]* //p' "$tmp/PMSHARE.job")"

echo "== C: the same program on its own files"
run PMSELF ""
check "every check passed" yes "$(out_has PMSELF ' passed ===')"
check "none failed" 0 "$(grep -a -c '^  FAIL' "$tmp/PMSELF.out")"
check "and the job ended with CC 0000" "OUTPUT CC 0000" "$(sed -n 's/.* JOB[0-9]* //p' "$tmp/PMSELF.job")"

echo "== D: the tree is removed"
run PMCLEAN CLEAN
check "removed" yes "$(out_has PMCLEAN 'TSTUFSPU CLEANED OK')"

echo "== E: the console"
check "no abend" 0 "$(( $(abends) - a0 ))"
check "no UFSD error message" 0 "$(( $(errors) - e0 ))"

[ "$fail" = 0 ] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
