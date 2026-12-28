#!/bin/bash
# identity.sh [--no-swap]
#
# STC test for the identity of a session (plan-2.0 C.3, C.4, #288): an
# unauthorized program runs as the user of its ACEE, mapped through /etc/passwd
# and /etc/group, or as nobody; SETUSER from it is refused with EPERM; an
# authorized program is nobody until it sets the user itself; and
# F UFSD,REFRESH picks up an edited file.
#
# The root is read-only for clients once UFSD is up, so the script formats a
# small data set (format 2, owner IBMUSER) and starts UFSD with a parmlib that
# mounts it read-write at /etc: the files are then edited by the test jobs,
# which run as IBMUSER, as an administrator would edit them on a running
# server.  The standard member is put back at the end.
#
# UFSD mounts format 2 only, so the container's root and the data sets of its
# standard parmlib member have to be format 2 already (UFSFMT, FORCE) before
# the script is run; the data set it formats itself is 100 tracks.
#
#   A  no /etc/passwd             UFSD says so at start; WHO: nobody (65534), the
#                                 owner name is the user id of the job; SETUSER
#                                 and SETIDS are refused (84), nothing changes
#   B  text 1, REFRESH            UFSD176I names what was read; WHO: IBMUSER is
#                                 uid 1000, gid 100, two other groups (50, 10),
#                                 read from the ACEE of the job
#   C  text 2, REFRESH            the edited file is read: uid 2000, one group
#   D  text 3, REFRESH            a line that is not a line and a group that is
#                                 not one are named (UFSD178W), IBMUSER has no
#                                 entry: nobody
#   E  AUTH, after text 1         an authorized caller is nobody until it calls
#                                 SETUSER, which maps through the files; SETIDS
#                                 takes the numbers given; an unknown user is
#                                 nobody; its ACEE is never read
#   F  files removed, REFRESH     nobody again, and UFSD says the files are gone
#   G  no UFSD error message and no abend on the console meanwhile
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/identity.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again, as test/stc/sesprune.sh does.  It puts TSTUFSIU into the test library
# (`mbt test --mvs --only TSTUFSIU`; the module is run once with SKIP).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/identity.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access IBMUSER.UFSETC.TEST

hlq=IBMUSER
etcds=$hlq.UFSETC.TEST       # the data set mounted at /etc
parmlib=SYS2.PARMLIB
member=IDENT288

delete_member() {
    curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -X DELETE "$mvsmf/restfiles/ds/$parmlib($1)" || true
}

cleanup() {
    echo "== cleanup: the standard UFSD again"
    if [ "$swap" = 1 ] || [ -n "${started:-}" ]; then
        stop_ufsd
        console "/S UFSD" 1 >/dev/null
        wait_for "UFSD001I UFSD " $(( $(count "UFSD001I UFSD ") + 1 )) 120 || echo "   (UFSD did not come back)"
    fi
    delete_member "$member"
    delete_ds "$etcds"
    rm -rf "$tmp"
}
trap cleanup EXIT

# count: the console log of this run may be longer than the default window
count() { console "" 20000 | grep -a -c -F -- "$1"; }

# start_ufsd MEMBER   start the started task with that parmlib member
start_ufsd() {
    local n
    n=$(count "UFSD001I UFSD ")
    console "/S UFSD,M=$1" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((n + 1)) 120 || die "UFSD did not come up with $1"
}

# stop_ufsd   stop it and wait for the end
stop_ufsd() {
    local n
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 120 || die "UFSD did not stop"
    sleep 5
}

# ---- helpers ----------------------------------------------------------

# job_jcl NAME PARM   the JCL of one TSTUFSIU job
job_jcl() {
    cat <<JCL
//$1 JOB (ACCT),'IDENTITY',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//S01      EXEC PGM=TSTUFSIU,PARM='$2',REGION=8M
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
    local resp ids jn ji i st
    job_jcl "$1" "$2" > "$tmp/$1.jcl"
    resp=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
           --data-binary @"$tmp/$1.jcl" -X PUT "$mvsmf/restjobs/jobs") || die "could not submit $1"
    jn=$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["jobname"])' "$resp")
    ji=$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["jobid"])' "$resp")
    for ((i = 0; i < 150; i++)); do
        st=$(curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jn/$ji" |
             python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))')
        case "$st" in OUTPUT*) break ;; esac
        sleep 1
    done
    case "$st" in OUTPUT*) ;; *) die "$jn did not end" ;; esac
    : > "$tmp/$1.out"
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restjobs/jobs/$jn/$ji/files" |
      python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"])' |
    while read -r id dd; do
        [ "$dd" = SYSPRINT ] || continue
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" \
            "$mvsmf/restjobs/jobs/$jn/$ji/files/$id/records" >> "$tmp/$1.out"
    done
    echo "$st" > "$tmp/$1.rc"
    echo "   $jn $ji: $st"
    sed 's/^/      /' "$tmp/$1.out" | grep -a "TSTUFSIU"
}

# refresh   F UFSD,REFRESH and wait for the answer
refresh() {
    local n0
    n0=$(count "UFSD176I")
    console "/F UFSD,REFRESH" 1 >/dev/null
    wait_for "UFSD176I" $((n0 + 1)) 20 || die "no answer to REFRESH"
    sleep 1
    console "" | grep -a -F "UFSD17" | tail -6 | sed 's/^/   /'
}

# out_has NAME TEXT   the job's output holds TEXT
out_has() { grep -a -q -F -- "$2" "$tmp/$1.out" && echo yes || echo no; }

# abends   how many console lines name an abend
abends() { console "" | grep -a -c "ABEND"; }

# ---- the build under test ------------------------------------------------

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
started=1
echo "== running build"
console "" | grep -a "UFSD001I" | tail -1 | sed 's/^/   /'

echo "== the data set for /etc, and a parmlib member that mounts it"
h=(-H "X-CSRF-ZOSMF-HEADER: 1")
curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$mvsmf/restfiles/ds/$etcds" || true
curl -s -o /dev/null -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
     -d '{"dsorg":"PS","alcunit":"TRK","primary":100,"secondary":0,"recfm":"U","lrecl":4096,"blksize":4096}' \
     "$mvsmf/restfiles/ds/$etcds"
cat > "$tmp/fmt.jcl" <<JCL
//IDFMT    JOB (ACCT),'FORMAT /ETC',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//R00      EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=$loadlib
//DISKFILE DD  DISP=OLD,DSN=$etcds
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   FORCE
   OWNER IBMUSER
   GROUP ADMIN
/*
//
JCL
run_job fmt "$tmp/fmt.jcl" >/dev/null
check "the format job ended with CC 0000" 1 "$(grep -c 'CC 0000' "$tmp/fmt.job")"
{
    curl -s -u "$mauth" "${h[@]}" "$mvsmf/restfiles/ds/$parmlib(UFSDPRM0)" | tr -d '\r'
    echo
    echo "MOUNT    DSN($etcds)  PATH(/etc)  MODE(RW) OWNER(IBMUSER)"
} > "$tmp/member"
curl -s -o /dev/null -w "   $parmlib($member): HTTP %{http_code}\n" -u "$mauth" "${h[@]}" \
     -H "Content-Type: text/plain" --data-binary @"$tmp/member" -X PUT "$mvsmf/restfiles/ds/$parmlib($member)"
stop_ufsd
start_ufsd "$member"
console "" | grep -a -E "UFSD060I MOUNTED $etcds|UFSD001I" | tail -2 | sed 's/^/   /'

echo "== TSTUFSIU into the test library"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSIU --target env > "$tmp/mbt.txt" 2>&1 || { tail -15 "$tmp/mbt.txt"; die "mbt test failed"; }
testlib=$(sed -n 's/.*Test library: *\([A-Z0-9.]*\).*/\1/p' "$tmp/mbt.txt" | head -1)
[ -n "$testlib" ] || die "no test library in the mbt output"
echo "   $testlib"

e0=$(console "" | grep -a -c -E 'UFSD[0-9]{3}E'); a0=$(abends)

echo "== A: no /etc/passwd"
run IDCLEAN0 CLEAN
refresh
check "UFSD says /etc/passwd is not there" yes \
      "$(console "" | grep -a -F "UFSD177W /ETC/PASSWD NOT FOUND" >/dev/null && echo yes || echo no)"
run IDWHOA "WHO,65534,65534,0,0"
check "an unauthorized program is nobody without the files" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDWHOA.out")"
check "its SETUSER and SETIDS are refused with EPERM" yes "$(out_has IDWHOA 'SETUSER rc=84 SETIDS rc=84')"
check "and the job ended with CC 0000" "OUTPUT CC 0000" "$(cat "$tmp/IDWHOA.rc")"
check "the owner name is the user id of the job" yes "$(out_has IDWHOA 'owner=IBMUSER')"

echo "== B: text 1"
run IDSEED1 "SEED,1"
refresh
check "UFSD names what it read" yes \
      "$(console "" | grep -a -F "UFSD176I IDENTITY: 3 USERS 3 GROUPS 3 MEMBERS" >/dev/null && echo yes || echo no)"
run IDWHOB "WHO,1000,100,2,1"
check "IBMUSER is uid 1000, gid 100, two other groups, from its ACEE" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDWHOB.out")"
check "the groups are 50 and 10" yes "$(out_has IDWHOB 'g0=50 g1=10')"
check "SETUSER and SETIDS refused, nothing changed" yes "$(out_has IDWHOB 'TSTUFSIU REFUSED')"

echo "== C: the file is edited, REFRESH"
run IDSEED2 "SEED,2"
run IDWHOC1 "WHO,1000,100,2,1"
check "before REFRESH the old table answers" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDWHOC1.out")"
refresh
run IDWHOC2 "WHO,2000,100,1,1"
check "after REFRESH: uid 2000, one other group" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDWHOC2.out")"
check "the group is 300" yes "$(out_has IDWHOC2 'g0=300')"

echo "== D: lines that are not lines, and a user with no entry"
run IDSEED3 "SEED,3"
w0=$(count "UFSD178W")
refresh
check "a line that is not a line is named" yes \
      "$(console "" | grep -a -F "UFSD178W /ETC/PASSWD LINE 2: TOO FEW FIELDS" >/dev/null && echo yes || echo no)"
check "and a group that is not one" yes \
      "$(console "" | grep -a -F "UFSD178W /ETC/GROUP LINE 2: BAD NUMBER" >/dev/null && echo yes || echo no)"
check "two lines were named" 2 "$(( $(count "UFSD178W") - w0 ))"
run IDWHOD "WHO,65534,65534,0,0"
check "IBMUSER has no entry: nobody" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDWHOD.out")"
check "and its name is still the owner name" yes "$(out_has IDWHOD 'owner=IBMUSER')"

echo "== E: an authorized caller"
run IDSEED1B "SEED,1"
refresh
run IDAUTH "AUTH,1000,100,2,2"
check "nobody before SETUSER" yes "$(out_has IDAUTH 'TSTUFSIU NOBODY')"
check "SETUSER maps through the files, SETIDS takes what it is given" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDAUTH.out")"
check "and the job ended with CC 0000" "OUTPUT CC 0000" "$(cat "$tmp/IDAUTH.rc")"

echo "== F: the files are removed"
run IDCLEAN1 CLEAN
refresh
run IDWHOF "WHO,65534,65534,0,0"
check "nobody again" 0 "$(grep -a -c 'TSTUFSIU DIFF' "$tmp/IDWHOF.out")"

echo "== G: the console"
check "no abend" 0 "$(( $(abends) - a0 ))"
check "no UFSD error message" 0 "$(( $(console "" | grep -a -c -E 'UFSD[0-9]{3}E') - e0 ))"

[ "$fail" = 0 ] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
