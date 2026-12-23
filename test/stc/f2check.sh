#!/bin/bash
# f2check.sh
#
# STC test for UFSFSCK on MVS (plan-2.0 step B, #238).  The host test
# (test/host/tstufsck.c, test/host/f2check.sh) runs the checker over RAM images
# and lets fsck_ffs judge them; this one runs the real load module UFSFSCK, as a
# batch job, over real BDAM data sets:
#
#   0. a disk UFSFMT formats on MVS: CHECK says 0 findings
#   1. the makefs images with EBCDIC names (test/host/data/ufs1-w*.ebcdic.img.gz)
#      are loaded byte for byte into RECFM=U BLKSIZE=4096 data sets: UFSFSCK
#      CHECK says "0 FINDINGS", return code 0
#   2. damaged copies (the images TSTUFSCK keeps with UFSCK_DUMP: a fragment in
#      use marked free, a wrong link count, a wrong summary, a wrong group count,
#      a lost file with a /lost+found, an unlinked inode that still has data, a
#      block two files claim) have their names turned into EBCDIC and are loaded
#      the same way; one job runs UFSFSCK CHECK, REPAIR and CHECK on each:
#      8, 4 and 0 (for the duplicate block: 8, 8 and 8, it is not repaired)
#   3. the repaired data sets are downloaded and `fsck_ffs -n -f` must end with
#      exit 0 and print nothing but its banner
#
# Needs no running UFSD: the checker is a batch program.  fsck_ffs comes from
# FSCK_CMD or from the Docker image FSCK_IMAGE (default ufsd-utils-tools).
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints.  Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/f2check.sh
#   mvsce-target down NAME
#
# test/stc/f2check.sh [CASE...] runs only the cases named: clean8 clean40 ufsfmt used-marked-free
# nlink-too-high summary-area cg-free-blocks lost-reconnect unlinked-open duplicate-block.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd)
data=$here/../host/data
root=$here/../..
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/f2check.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

ONLY=("$@")      # run only the cases named (clean8, clean40, used-marked-free, ...)
want() {
    local x
    [ ${#ONLY[@]} -eq 0 ] && return 0
    for x in "${ONLY[@]}"; do [ "$x" = "$1" ] && return 0; done
    return 1
}

stamp=$(date +%H%M%S)
dsns=()

cleanup() {
    echo "== cleanup"
    for d in "${dsns[@]}"; do delete_ds "$d"; done
    rm -rf "$tmp"
}
trap cleanup EXIT

fsck() {   # fsck FLAGS FILE: fsck_ffs on a file of $tmp
    if [ -n "${FSCK_CMD:-}" ]; then
        $FSCK_CMD "$1" -f "$tmp/$2"
    else
        docker run --rm -v "$tmp":/img "${FSCK_IMAGE:-ufsd-utils-tools}" fsck_ffs "$1" -f "/img/$2"
    fi
}

# the three steps on one data set
job_for() {   # job_for DSN FILE
    cat > "$2" <<JCL
//UFSCHK   JOB (ACCT),'UFSFSCK',CLASS=A,MSGCLASS=H
//CHK1     EXEC PGM=UFSFSCK
//STEPLIB  DD  DISP=SHR,DSN=UFSD.DEV.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=$1
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   CHECK
   VERBOSE
/*
//FIX      EXEC PGM=UFSFSCK
//STEPLIB  DD  DISP=SHR,DSN=UFSD.DEV.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=$1
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   REPAIR
/*
//CHK2     EXEC PGM=UFSFSCK
//STEPLIB  DD  DISP=SHR,DSN=UFSD.DEV.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=$1
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   CHECK
/*
//
JCL
}

# step_rc NAME STEP: the condition code of a step of the last job
step_rc() {
    grep -a -h "IEF142I" "$tmp"/"$1".* 2>/dev/null | grep -a " $2 " | head -1 |
        sed -n 's/.*COND CODE \([0-9]*\).*/\1/p' | sed 's/^0*\([0-9]\)/\1/'
}

# EBCDIC names in a damaged image: "." ".." (ebcdicdots.py) and "lost+found"
ebcdic_names() {
    python3 -I "$data/ebcdicdots.py" "$1" >/dev/null &&
    python3 -I - "$1" <<'PY'
import sys
p = sys.argv[1]
b = open(p, 'rb').read()
b = b.replace(b'lost+found', 'lost+found'.encode('cp037'))
open(p, 'wb').write(b)
PY
}

# one disk: load it, run the job, report
#   case_run LABEL IMAGE EXPECT_CHK1 EXPECT_FIX EXPECT_CHK2 [fsck]
case_run() {
    local label=$1 img=$2 e1=$3 e2=$4 e3=$5 doit=${6:-fsck}
    local dsn=IBMUSER.UFS1.C${stamp}$((${#dsns[@]} + 1))
    local name=job$((${#dsns[@]} + 1))

    dsns+=("$dsn")
    echo "== $label"
    put_image "$img" "$dsn"
    job_for "$dsn" "$tmp/$name.jcl"
    run_job "$name" "$tmp/$name.jcl" | sed 's/^/   /'
    check "$label: CHECK ends with RC" "$e1" "$(step_rc "$name" CHK1)"
    check "$label: REPAIR ends with RC" "$e2" "$(step_rc "$name" FIX)"
    check "$label: the next CHECK ends with RC" "$e3" "$(step_rc "$name" CHK2)"
    grep -a -h -E "UFSFSC[0-9]+[WEI] " "$tmp"/"$name".*CHK1*SYSPRINT* 2>/dev/null |
        grep -a -v -E "UFSFSC1[01][0-9]I" | sed 's/^/   | /' | head -8
    grep -a -h -E "UFSFSC190I|UFSFSC090I" "$tmp"/"$name".*FIX*SYSPRINT* 2>/dev/null | sed 's/^/   | /'
    if [ "$doit" = fsck ]; then
        curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "X-IBM-Data-Type: binary" \
            "$mvsmf/restfiles/ds/$dsn" > "$tmp/back.$name.img"
        python3 -I "$data/ebcdicdots.py" --ascii "$tmp/back.$name.img" >/dev/null
        local out rc msgs
        out=$(fsck -n "back.$name.img" 2>&1); rc=$?
        msgs=$(printf '%s\n' "$out" | grep -a -v -e '^\*\* ' -e 'is not a character device' \
               -e '^CONTINUE' -e '^[0-9]* files, ' -e '^$' || true)
        check "$label: fsck_ffs -n -f on the repaired data set, exit code" 0 "$rc"
        check "$label: fsck_ffs printed no message" "" "$msgs"
    fi
}

echo "== the host images"
mbt test --only TSTUFSCK >/dev/null 2>&1 || die "mbt test --only TSTUFSCK failed"
mkdir -p "$tmp/dump"
UFSCK_DUMP="$tmp/dump" "$root/build/host/tstufsck" >/dev/null 2>&1 || die "TSTUFSCK failed"

for f in ufs1-wtest ufs1-wmulti; do
    [ -f "$data/$f.ebcdic.img.gz" ] || die "$data/$f.ebcdic.img.gz is missing"
    gzip -dc "$data/$f.ebcdic.img.gz" > "$tmp/$f.img"
done

want clean8 && case_run "clean 8 MB image (one group)" "$tmp/ufs1-wtest.img" 0 0 0
want clean40 && case_run "clean 40 MB image (two groups)" "$tmp/ufs1-wmulti.img" 0 0 0

for c in "used-marked-free 8 4 0" "nlink-too-high 8 4 0" "summary-area 8 4 0" \
         "cg-free-blocks 8 4 0" "lost-reconnect 8 4 0" "unlinked-open 8 4 0" \
         "duplicate-block 8 8 8"; do
    set -- $c
    want "$1" || continue
    img=$(ls "$tmp"/dump/*-"$1"-damaged.img 2>/dev/null | head -1)
    [ -n "$img" ] || die "no image for $1 in the dump"
    cp "$img" "$tmp/$1.img"
    ebcdic_names "$tmp/$1.img" || die "cannot turn the names of $1 into EBCDIC"
    doit=fsck
    [ "$1" = duplicate-block ] && doit=none
    case_run "$1" "$tmp/$1.img" "$2" "$3" "$4" "$doit"
done

# a disk UFSFMT formats on MVS itself (EBCDIC names, written by the product)
if want ufsfmt; then
    echo "== ufsfmt: 20 MB formatted by UFSFMT"
    dsn=IBMUSER.UFS1.C${stamp}F
    dsns+=("$dsn")
    curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -X DELETE "$mvsmf/restfiles/ds/$dsn" || true
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: application/json" -X POST \
         -d '{"dsorg":"PS","alcunit":"TRK","primary":1300,"secondary":0,"recfm":"U","lrecl":4096,"blksize":4096}' \
         -w "   allocate $dsn: HTTP %{http_code}\n" "$mvsmf/restfiles/ds/$dsn"
    cat > "$tmp/fmt.jcl" <<JCL
//UFSFMTJ  JOB (ACCT),'UFSFMT',CLASS=A,MSGCLASS=H
//FMT      EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=UFSD.DEV.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=$dsn
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   FORCE
/*
//
JCL
    RUN_JOB_WAIT=300 run_job fmt "$tmp/fmt.jcl" | sed 's/^/   /'
    job_ok fmt || echo "   (UFSFMT: $(cat "$tmp/fmt.job"))"
    job_for "$dsn" "$tmp/jobf.jcl"
    run_job jobf "$tmp/jobf.jcl" | sed 's/^/   /'
    check "ufsfmt: CHECK ends with RC" 0 "$(step_rc jobf CHK1)"
    check "ufsfmt: REPAIR ends with RC" 0 "$(step_rc jobf FIX)"
    grep -a -h -E "UFSFSC190I" "$tmp"/jobf.*CHK1*SYSPRINT* 2>/dev/null | sed 's/^/   | /'
fi

if [ "$fail" = 0 ]; then echo "RESULT f2check: PASSED"; else echo "RESULT f2check: FAILED"; fi
exit "$fail"
