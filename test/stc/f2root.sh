#!/bin/bash
# f2root.sh [--no-swap]
#
# Put a throwaway container on format 2 disks (plan-2.0 step B, #323).  The
# container images carry the UFS disks of the UFSD release they were built with:
# format 1 data sets, named in SYS2.PARMLIB(UFSDPRM0) (ROOT and MOUNT).  A server
# without format 1 needs a format 2 root before it starts, so every test run on
# MVS starts here:
#
#   1. unless --no-swap is given: stop UFSD, copy UFSD.DEV.LINKLIB into the
#      library the started task runs from, start it (swap_in of stclib.sh)
#   2. stop UFSD; format every data set the parmlib names, in place, with the
#      UFSFMT of the build (FORMAT 2, FORCE): the root, /www, /tmp and the user
#      homes keep their names and their size, and everything on them is gone
#   3. read every data set back (UFSD is down, so nothing holds them) and look
#      for a format 2 superblock (magic 0x00011954 at byte 9564)
#   4. start UFSD and check: the banner, one UFSD060I for each disk, no UFSD164I
#      (a disk that mounted read-only), no free list rebuild, no error message
#
# The /etc/passwd and /etc/group the plan (C.4) wants on the root are written by
# UFSFMT itself on a format 2 root; this script adds nothing to the root.  What
# UFSFMT wrote is in its listing, which is printed (UFSFMT lines only).
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2root.sh
#   test/stc/accept.sh --no-root              # the rest of it, or a script of test/stc with --no-swap
#   mvsce-target down NAME
#
# The disks stay format 2 for the life of the container; the other scripts of
# test/stc leave them alone (they format and mount disks of their own).
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
for a in "$@"; do
    case "$a" in
        --no-swap) swap=0 ;;
        *) echo "usage: f2root.sh [--no-swap]" >&2; exit 2 ;;
    esac
done

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/f2root.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
trap 'rm -rf "$tmp"' EXIT

# the data sets of the parmlib: ROOT DSN(x) and MOUNT DSN(x)
parm=${UFSD_PARM:-SYS2.PARMLIB(UFSDPRM0)}
curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" "$mvsmf/restfiles/ds/$parm" > "$tmp/parm.txt" ||
    die "cannot read $parm"
mapfile -t dsns < <(sed -n 's/^\(ROOT\|MOUNT\)[[:space:]].*DSN(\([^)]*\)).*/\2/p' "$tmp/parm.txt")
[ "${#dsns[@]}" -gt 0 ] || die "$parm names no ROOT or MOUNT data set"
echo "== the disks of $parm: ${dsns[*]}"

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi

echo "== stop UFSD"
n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
console "/P UFSD" 1 >/dev/null
wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 60 || die "UFSD did not stop"
sleep 3

echo "== format ${#dsns[@]} data sets as format 2 (UFSFMT, FORCE)"
{
    echo "//UFSFMTR  JOB (ACCT),'FORMAT ROOT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    i=0
    for d in "${dsns[@]}"; do
        i=$((i + 1))
        printf '//F%02d      EXEC PGM=UFSFMT\n' "$i"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
        echo "//DISKFILE DD  DISP=OLD,DSN=$d"
        echo "//SYSPRINT DD  SYSOUT=*"
        echo "//SYSTERM  DD  SYSOUT=*"
        echo "//SYSIN    DD  *"
        echo "   FORMAT 2"
        echo "   FORCE"
        echo "/*"
    done
    echo "//"
} > "$tmp/fmt.jcl"
run_job fmt "$tmp/fmt.jcl" | tail -1
grep -a -h -E "UFSFMT(18|26|85|87)I|UFSFMT[0-9]+[WE] " "$tmp"/fmt.*SYSPRINT.txt "$tmp"/fmt.*SYSTERM.txt 2>/dev/null | sed 's/^/   /'
check "UFSFMT listed a format 2 disk for each data set (UFSFMT87I)" "${#dsns[@]}" \
    "$(cat "$tmp"/fmt.*SYSPRINT.txt 2>/dev/null | grep -a -c -F 'UFSFMT87I   Format  . . . . . 2 (4.4BSD UFS1)')"
job_ok fmt || { echo "FAIL  the format job did not end with CC 0000: $(cat "$tmp/fmt.job")"; fail=1; }

echo "== read the superblocks back (UFSD is down: nothing holds the data sets)"
for d in "${dsns[@]}"; do
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "X-IBM-Data-Type: binary" \
        "$mvsmf/restfiles/ds/$d" | head -c 12288 > "$tmp/sb.img"
    magic=$(od -An -tu1 -j 9564 -N4 "$tmp/sb.img" | awk '{print $1*16777216+$2*65536+$3*256+$4}')
    check "$d holds a format 2 superblock (magic at byte 9564)" 72020 "$magic"
done

echo "== start UFSD"
n=$(count "UFSD001I UFSD ")
console "/S UFSD" 1 >/dev/null
wait_for "UFSD001I UFSD " $((n + 1)) 90 || die "UFSD did not come up on the format 2 disks"
echo "== check"
# the last start: from the last UFSD000I on
console "" 4000 | awk '/UFSD000I/ {buf=""} {buf = buf $0 "\n"} END {printf "%s", buf}' > "$tmp/start.txt"
grep -a -E "UFSD0(00|01|40|60|64)I|UFSD1(58|64)" "$tmp/start.txt" | sed 's/^/   /'
check "the server is READY" 1 "$(grep -a -c "UFSD001I UFSD .* READY" "$tmp/start.txt")"
check "one UFSD060I for each disk" "${#dsns[@]}" "$(grep -a -c "UFSD060I MOUNTED" "$tmp/start.txt")"
check "no disk mounted read-only because of its format (UFSD164I)" 0 "$(grep -a -c "UFSD164I" "$tmp/start.txt")"
check "no free list rebuild (UFSD158I): a clean format 2 disk" 0 "$(grep -a -c "UFSD158I" "$tmp/start.txt")"
check "no UFSD error message at start" 0 "$(grep -a -c -E "UFSD[0-9]{3}E" "$tmp/start.txt")"
[ "$fail" = 0 ] && echo "f2root: all checks passed" || echo "f2root: FAILED"
exit "$fail"
