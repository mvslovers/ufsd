#!/bin/bash
# f2root.sh [--no-swap]
#
# Put a throwaway container on format 2 disks (plan-2.0 step B, #323).  The
# container images carry the UFS disks of the UFSD release they were built with:
# format 1 data sets, named in SYS2.PARMLIB(UFSDPRM0) (ROOT and MOUNT).  A server
# without format 1 needs a format 2 root before it starts, so every test run on
# MVS starts here:
#
#   1. stop UFSD and, unless --no-swap is given, copy UFSD.DEV.LINKLIB into the
#      library the started task runs from (the server is not started on the
#      disks of the image: this build does not mount format 1)
#   2. format every data set the parmlib names, in place, with the
#      UFSFMT of the build (FORMAT 2, FORCE, OWNER: the OWNER() of the mount, for
#      the root the user of the target, UID 1000, GID 100, which is what
#      test/stc/perm.sh and identity.sh expect of the user of the target): the root,
#      /www, /tmp and the user homes keep their names and their size, and everything
#      on them is gone
#   3. read every data set back (UFSD is down, so nothing holds them) and look
#      for a format 2 superblock (magic 0x00011954 at byte 9564)
#   4. start UFSD and check: the banner, one UFSD060I for each disk, no UFSD164I
#      (a disk that mounted read-only), no warning, no error message
#
# The /etc/passwd and /etc/group the plan (C.4) wants on the root are written by
# UFSFMT itself on a format 2 disk (UFSFMT72I, #288); this script adds nothing to
# the root.  The UFSFMT lines of the job are printed.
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
# the owner of each disk: OWNER() of its MOUNT statement, else the user of the target (the
# root): it is the owner of the root directory and the user UFSFMT writes into /etc/passwd
owners=()
for d in "${dsns[@]}"; do
    o=$(sed -n 's/^\(ROOT\|MOUNT\)[[:space:]].*DSN('"$d"').*OWNER(\([^)]*\)).*/\2/p' "$tmp/parm.txt" | head -1)
    owners+=("${o:-$MBT_TARGET_MVSMF_USER}")
done
echo "== the disks of $parm: ${dsns[*]}"

# The disks of the image are format 1: the server of this build refuses them
# and would not start, so it is stopped here and started once they are format 2.
if [ "$swap" = 1 ]; then
    echo "== stop UFSD, copy UFSD.DEV.LINKLIB -> $loadlib"
    stc_stop
    stc_copy
else
    echo "== stop UFSD"
    stc_stop
fi

echo "== format ${#dsns[@]} data sets as format 2 (UFSFMT, FORCE)"
{
    echo "//UFSFMTR  JOB (ACCT),'FORMAT ROOT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    i=0
    for d in "${dsns[@]}"; do
        i=$((i + 1))
        o=${owners[$((i - 1))]}
        printf '//F%02d      EXEC PGM=UFSFMT\n' "$i"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$loadlib"
        echo "//DISKFILE DD  DISP=OLD,DSN=$d"
        echo "//SYSPRINT DD  SYSOUT=*"
        echo "//SYSTERM  DD  SYSOUT=*"
        echo "//SYSIN    DD  *"
        echo "   FORMAT 2"
        echo "   FORCE"
        echo "   OWNER $o"
        echo "   UID 1000"
        echo "   GID 100"
        echo "/*"
    done
    echo "//"
} > "$tmp/fmt.jcl"
run_job fmt "$tmp/fmt.jcl" | tail -1
grep -a -h -E "UFSFMT(18|26|72|85|87)I|UFSFMT[0-9]+[WE] " "$tmp"/fmt.*SYSPRINT.txt "$tmp"/fmt.*SYSTERM.txt 2>/dev/null | sed 's/^/   /'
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
stc_start
echo "== check"
# the last start: from the last UFSD000I on
console "" | awk '/UFSD000I/ {buf=""} {buf = buf $0 "\n"} END {printf "%s", buf}' > "$tmp/start.txt"
grep -a -E "UFSD0(00|01|40|60|64)I|UFSD1(58|64)" "$tmp/start.txt" | sed 's/^/   /'
check "the server is READY" 1 "$(grep -a -c "UFSD001I UFSD .* READY" "$tmp/start.txt")"
check "one UFSD060I for each disk" "${#dsns[@]}" "$(grep -a -c "UFSD060I MOUNTED" "$tmp/start.txt")"
check "no disk mounted read-only because of its format (UFSD164I)" 0 "$(grep -a -c "UFSD164I" "$tmp/start.txt")"
check "no UFSD error message at start" 0 "$(grep -a -c -E "UFSD[0-9]{3}E" "$tmp/start.txt")"
check "no UFSD warning at start (UFSD006W, a modified working tree, apart)" 0 \
    "$(grep -a -E "UFSD[0-9]{3}W" "$tmp/start.txt" | grep -a -c -v "UFSD006W")"
[ "$fail" = 0 ] && echo "f2root: all checks passed" || echo "f2root: FAILED"
exit "$fail"
