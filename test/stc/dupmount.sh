#!/bin/bash
# dupmount.sh [--no-swap]
#
# STC test for a second mount of a data set (#409).  Every mount has a
# superblock of its own in storage, so a data set that is written through one
# mount must not be mounted a second time: the second mount is refused with
# UFSD184E when the existing or the requested mount is read/write.  Two
# read-only mounts stay allowed.
#
# The script formats four small data sets (format 2) and starts UFSD with a
# parmlib member of its own:
#
#   A  MOUNT statements     read/write on read/write, read-only on read/write,
#                           read/write on read-only and the root data set again
#                           are refused; the second read-only mount of a
#                           read-only data set stays; a name with a trailing
#                           blank or a member, which DYNALLOC takes, is the
#                           same data set, and so is a catalog alias
#   B  F UFSD,MOUNT         the same cases by operator command; after UNMOUNT
#                           the data set can be mounted again
#   C  TSTUFSNV             writes and reads through the mount that was there
#                           first
#   D  the console          the mounts are those of A, no abend, and every
#                           disk written is written back at the stop
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/dupmount.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD and copies the four modules
# from UFSD.DEV.LINKLIB into the library the started task runs from.  It puts
# TSTUFSNV into the test library and runs it (`mbt test --mvs --only TSTUFSNV`).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
[ "${1:-}" = "--no-swap" ] && swap=0

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/dupmount.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access "IBMUSER.DUPMNT.*"

root=IBMUSER.DUPMNT.ROOT      # the root
home=IBMUSER.DUPMNT.HOME      # mounted read/write at /u/ibmuser
www=IBMUSER.DUPMNT.WWW        # mounted read-only at /www
spare=IBMUSER.DUPMNT.SPARE    # mounted and unmounted by operator command
ahome=IBMUSER.DUPMNT.AHOME    # catalog alias of $home
awww=IBMUSER.DUPMNT.AWWW      # catalog alias of $www
parmlib=SYS2.PARMLIB
member=DUP409
h=(-H "X-CSRF-ZOSMF-HEADER: 1")

cleanup() {
    echo "== cleanup"
    if [ -n "${started:-}" ]; then
        console "/P UFSD" 1 >/dev/null
        sleep 10
        console "/S UFSD" 1 >/dev/null
    fi
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$mvsmf/restfiles/ds/$parmlib($member)" || true
    for ds in "$root" "$home" "$www" "$spare"; do delete_ds "$ds"; done
    rm -rf "$tmp"
}
trap cleanup EXIT

# log                 the console log without the form below it, so that a line
#                     number taken now (set_mark) is where the next line comes
log() { console "" | sed '/^Command:/,$d'; }
set_mark() { mark=$(log | wc -l); }

# said PATTERN        yes when the log since set_mark holds PATTERN
said() { log | tail -n +$((mark + 1)) | grep -a -F -- "$1" >/dev/null && echo yes || echo no; }

# many PATTERN        how often the log since set_mark holds PATTERN
many() { log | tail -n +$((mark + 1)) | grep -a -c -F -- "$1"; }

# op COMMAND PATTERN  F UFSD,COMMAND and wait for one more line with PATTERN
op() {
    local n
    n=$(count "$2")
    console "/F UFSD,$1" 1 >/dev/null
    wait_for "$2" $((n + 1)) 30 || echo "   (no $2 after $1)"
}

# mount_list    F UFSD,MOUNT LIST; "path dsn mode" per line
mount_list() {
    local n
    n=$(count "UFSD068I")
    console "/F UFSD,MOUNT LIST" 1 >/dev/null
    wait_for "UFSD068I" $((n + 1)) 30 || die "no answer to MOUNT LIST"
    sleep 2
    console "" | awk '/UFSD068I/ { buf = "" } /UFSD069I/ { buf = buf $0 "\n" } END { printf "%s", buf }' |
        sed -n 's/.*UFSD069I *\([^ ]*\) *DSN=\([^ ]*\) *\(R[OW]\).*/\1 \2 \3/p'
}

# ---- the build under test and the data sets ------------------------------

if [ "$swap" = 1 ]; then
    echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib"
    stc_stop
    stc_copy
fi

echo "== four data sets, format 2, and two aliases"
{
    echo "//DUPFMT   JOB (ACCT),'FORMAT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    n=0
    for ds in "$root" "$home" "$www" "$spare"; do
        delete_ds "$ds"
        curl -s -o /dev/null -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
             -d '{"dsorg":"PS","alcunit":"TRK","primary":100,"secondary":0,"recfm":"U","lrecl":4096,"blksize":4096}' \
             "$mvsmf/restfiles/ds/$ds"
        n=$((n + 1))
        cat <<JCL
//F$n       EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=$loadlib
//DISKFILE DD  DISP=OLD,DSN=$ds
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   FORCE
   OWNER IBMUSER
   GROUP ADMIN
/*
JCL
    done
    # The catalog drops an alias together with its data set, so a rerun
    # defines them anew.
    cat <<JCL
//ALIAS    EXEC PGM=IDCAMS
//SYSPRINT DD  SYSOUT=*
//SYSIN    DD  *
  DEFINE ALIAS (NAME($ahome) -
                RELATE($home))
  DEFINE ALIAS (NAME($awww) -
                RELATE($www))
/*
//
JCL
} > "$tmp/fmt.jcl"
run_job fmt "$tmp/fmt.jcl" >/dev/null
job_ok fmt || die "the format job failed: $(cat "$tmp/fmt.job")"

cat > "$tmp/member" <<CFG
ROOT     DSN($root)
MOUNT    DSN($home)  PATH(/u/ibmuser)  MODE(RW) OWNER(IBMUSER)
MOUNT    DSN($www)   PATH(/www)        MODE(RO)
MOUNT    DSN($home)  PATH(/cfg/rwrw)   MODE(RW)
MOUNT    DSN($home)  PATH(/cfg/rorw)   MODE(RO)
MOUNT    DSN($www)   PATH(/cfg/rwro)   MODE(RW)
MOUNT    DSN($www)   PATH(/cfg/roro)   MODE(RO)
MOUNT    DSN($home )  PATH(/cfg/blank)  MODE(RW)
MOUNT    DSN($home(M))  PATH(/cfg/member) MODE(RW)
MOUNT    DSN($root)  PATH(/cfg/root)   MODE(RO)
MOUNT    DSN($ahome)  PATH(/cfg/alias)  MODE(RW)
CFG
curl -s -o /dev/null -w "   $parmlib($member): HTTP %{http_code}\n" -u "$mauth" "${h[@]}" \
     -H "Content-Type: text/plain" --data-binary @"$tmp/member" -X PUT "$mvsmf/restfiles/ds/$parmlib($member)"

echo "== A: MOUNT statements of the configuration member"
stc_stop
set_mark
n=$(count "UFSD001I UFSD ")
console "/S UFSD,M=$member" 1 >/dev/null
started=1
wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up with $member"
log | tail -n +$((mark + 1)) | grep -a -E 'UFSD(000|001|060|123|184)' | sed 's/^/   /'

refused() {      # refused WHAT DSN PATH EXISTING
    check "$1: refused" yes "$(said "UFSD123W CANNOT MOUNT DSN=$2 ON $3")"
    check "$1: not mounted" no "$(said " ON $3 (")"
}
m_home="UFSD184E MOUNT: $home ALREADY MOUNTED ON /u/ibmuser"
m_www="UFSD184E MOUNT: $www ALREADY MOUNTED ON /www"
m_root="UFSD184E MOUNT: $root ALREADY MOUNTED ON /"

refused "read/write twice" "$home" /cfg/rwrw
refused "read-only on read/write" "$home" /cfg/rorw
refused "read/write on read-only" "$www" /cfg/rwro
refused "a trailing blank in the name" "$home " /cfg/blank
refused "a member in the name" "$home(M" /cfg/member
refused "the root data set, read-only" "$root" /cfg/root
refused "a catalog alias" "$ahome" /cfg/alias
check "read-only twice stays" yes "$(said "UFSD060I MOUNTED $www ON /cfg/roro (RO)")"
check "UFSD184E names /u/ibmuser" 5 "$(many "$m_home")"
check "UFSD184E names /www" 1 "$(many "$m_www")"
check "UFSD184E names the root" 1 "$(many "$m_root")"

echo "== B: F UFSD,MOUNT"
set_mark
op "MOUNT DSN=$home,PATH=/OP/RWRW,MODE=RW" "UFSD184E"
op "MOUNT DSN=$home,PATH=/OP/RORW" "UFSD184E"
op "MOUNT DSN=$www,PATH=/OP/RWRO,MODE=RW" "UFSD184E"
op "MOUNT DSN=$root,PATH=/OP/ROOTRO" "UFSD184E"
op "MOUNT DSN=$root,PATH=/OP/ROOTRW,MODE=RW" "UFSD184E"
op "MOUNT DSN=$ahome,PATH=/OP/ALIAS" "UFSD184E"
op "MOUNT DSN=$awww,PATH=/OP/AWWW,MODE=RW" "UFSD184E"
check "read/write twice, read-only on read/write and by alias refused" 3 "$(many "$m_home")"
check "read/write on read-only refused, by name and by alias" 2 "$(many "$m_www")"
check "the root data set refused, read-only and read/write" 2 "$(many "$m_root")"
op "MOUNT DSN=$www,PATH=/OP/RORO" "UFSD060I"
check "read-only twice stays" yes "$(said "UFSD060I MOUNTED $www ON /OP/RORO (RO)")"
op "MOUNT DSN=$www,PATH=/OP/RORO" "UFSD067E"
check "the same path is still UFSD067E" yes "$(said "UFSD067E MOUNT: /OP/RORO ALREADY MOUNTED")"
op "UNMOUNT PATH=/OP/RORO" "UFSD064I"
op "MOUNT DSN=$spare,PATH=/OP/A,MODE=RW" "UFSD060I"
op "MOUNT DSN=$spare,PATH=/OP/B,MODE=RW" "UFSD184E"
check "the second mount of the spare one is refused" yes \
      "$(said "UFSD184E MOUNT: $spare ALREADY MOUNTED ON /OP/A")"
op "UNMOUNT PATH=/OP/A" "UFSD131I"
op "MOUNT DSN=$spare,PATH=/OP/B,MODE=RW" "UFSD060I"
check "after UNMOUNT it mounts" yes "$(said "UFSD060I MOUNTED $spare ON /OP/B (RW)")"
op "UNMOUNT PATH=/OP/B" "UFSD131I"

echo "== C: the mount that was there first writes and reads"
mbt build --tests >/dev/null 2>&1 || die "mbt build --tests failed"
mbt test --mvs --only TSTUFSNV --target env > "$tmp/mbt.txt" 2>&1
rc=$?
grep -a -E 'TSTUFSNV|passed|FAIL' "$tmp/mbt.txt" | sed 's/^/   /'
check "TSTUFSNV passes on /u/ibmuser and /www" 0 "$rc"
check "nothing of it was skipped" 0 "$(grep -a -c 'skipped$' "$tmp/mbt.txt")"

echo "== D: the mounts, the console, the stop"
mount_list > "$tmp/list"
sed 's/^/   /' "$tmp/list"
check "four mounts" 4 "$(wc -l < "$tmp/list" | tr -d ' ')"
check "one mount of $home" 1 "$(grep -c " $home " "$tmp/list")"
check "two read-only mounts of $www" 2 "$(grep -c " $www RO" "$tmp/list")"
set_mark
stc_stop
started=
check "no abend" no "$(said "ABEND")"
check "$home is written back" yes "$(said "UFSD131I SUPERBLOCK WRITTEN FOR DSN=$home")"
check "no disk left unclean" no "$(said "UFSD182W")"
started=1

[ "$fail" = 0 ] && echo "== all checks passed" || echo "== a check FAILED"
exit "$fail"
