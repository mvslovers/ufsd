#!/bin/bash
# migrate.sh
#
# STC test for UFSMIGR (#324): a disk of format 1 is converted to format 2 on
# MVS, by the real load module, in a job step, against real BDAM data sets.
# The host test (test/host/tstufsmg.c) runs the copy over RAM volumes; this one
# runs what an installation runs, and reads the result back with a reader of
# the two formats that shares nothing with UFSMIGR (test/stc/f1cmp.py).
#
# The source is made on the host by ufsd-utils (create --format 1, cp, ln -s)
# and by test/stc/f1prep.py (owners, a second name for a file, times of both
# kinds), as bytes the server of 1.x would also write: a tree of directories, a
# file of 6 MB (it needs the double indirect block), several owners and groups,
# a hard link, a symbolic link, a time after 2038.
#
#   1. CHECK, without the names: return code 8, every owner and group the
#      target does not know is listed once, nothing is written (the data set
#      of the target is byte for byte what it was)
#   2. the real run, without the names: the same refusal
#   3. CHECK with the names (PASSWD and GROUP data sets in the job): return
#      code 4 (the time after 2038), nothing is written
#   4. the conversion: return code 4; the report says what was made
#   5. the target downloaded and compared with the source (f1cmp.py): the tree,
#      content, permission bits, times, owners as ids, links; UFSFSCK on it
#      says nothing; fsck_ffs too if there is one; the source is byte for byte
#      what it was
#   6. the same job again: the target now holds files, return code 8, nothing
#      is written
#   7. a format 2 disk as the SOURCE, a data set that is not a disk as the
#      TARGET: return code 8, a message
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# Run it from the repository root, after
#
#   eval "$(mvsce-target up NAME)"
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   UFSD_UTILS=/path/to/ufsd-utils test/stc/migrate.sh
#   mvsce-target down NAME
#
# The server does not have to be swapped: UFSMIGR runs from UFSD.DEV.LINKLIB.
# KEEP=1 keeps the data sets and the spool files, for a look at what went wrong.
# QUICK=1 runs the stages 1 to 7 only.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd)
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/migrate.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env

utils=${UFSD_UTILS:-ufsd-utils}
command -v "$utils" >/dev/null 2>&1 || die "no ufsd-utils: set UFSD_UTILS to the program"

stamp=$(date +%H%M%S)
old=IBMUSER.M$stamp.OLD
old2=IBMUSER.M$stamp.OLD2
new=IBMUSER.M$stamp.NEW
dsns=("$old" "$old2" "$new")
linklib=UFSD.DEV.LINKLIB

cleanup() {
    if [[ -n "${KEEP:-}" ]]; then
        echo "== kept: ${dsns[*]} and $tmp (KEEP is set)"
        return
    fi
    echo "== cleanup"
    for d in "${dsns[@]}"; do delete_ds "$d"; done
    rm -rf "$tmp"
}
trap cleanup EXIT

h=(-H "X-CSRF-ZOSMF-HEADER: 1")
getds() { curl -s -u "$mauth" "${h[@]}" -H "X-IBM-Data-Type: binary" "$mvsmf/restfiles/ds/$1" > "$2"; }
sha() { sha256sum < "$1" | cut -d" " -f1; }
cc() { sed -n 's/.*CC \([0-9]*\).*/\1/p' "$tmp/$1.job" | head -1; }
sysprint() { cat "$tmp/$1".*.CONVERT.SYSPRINT.txt 2>/dev/null; }
systerm()  { cat "$tmp/$1".*.CONVERT.SYSTERM.txt 2>/dev/null; }

alloc() {   # alloc DSN BLOCKS
    local tracks=$(( ($2 + 3) / 4 + 2 ))
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$mvsmf/restfiles/ds/$1" || true
    curl -s -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
         -d "{\"dsorg\":\"PS\",\"alcunit\":\"TRK\",\"primary\":$tracks,\"secondary\":0,\"recfm\":\"U\",\"lrecl\":4096,\"blksize\":4096}" \
         -w "   allocate $1: $tracks tracks, HTTP %{http_code}\n" "$mvsmf/restfiles/ds/$1"
}

# migr NAME "statements|..." [with-names] [source] [target]   run UFSMIGR
migr() {
    local name=$1 sysin=$2 names=${3:-} src=${4:-$old} tgt=${5:-$new}
    {
        echo "//UFSMIGR  JOB (ACCT),'UFSMIGR',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
        echo "//CONVERT  EXEC PGM=UFSMIGR"
        echo "//STEPLIB  DD  DISP=SHR,DSN=$linklib"
        echo "//SOURCE   DD  DISP=SHR,DSN=$src"
        echo "//TARGET   DD  DISP=OLD,DSN=$tgt"
        if [[ -n "$names" ]]; then
            echo "//PASSWD   DD  *"
            cat "$tmp/passwd"
            echo "/*"
            echo "//GROUP    DD  *"
            cat "$tmp/group"
            echo "/*"
        fi
        echo "//SYSPRINT DD  SYSOUT=*"
        echo "//SYSTERM  DD  SYSOUT=*"
        echo "//SYSUDUMP DD  SYSOUT=*"
        if [[ -n "$sysin" ]]; then
            echo "//SYSIN    DD  *"
            echo "$sysin" | tr '|' '\n' | sed 's/^/   /'
            echo "/*"
        else
            echo "//SYSIN    DD  DUMMY"
        fi
        echo "//"
    } > "$tmp/$name.jcl"
    run_job "$name" "$tmp/$name.jcl" >/dev/null
}

# ---------------------------------------------------------------- the source
echo "== the source disk, made on the host"
mkdir -p "$tmp/tree/home/alice" "$tmp/tree/www"
echo "hello alice" > "$tmp/tree/home/alice/notes.txt"
head -c 100000 /dev/urandom > "$tmp/tree/home/alice/blob.bin"
head -c 6291456 /dev/urandom > "$tmp/tree/www/big.bin"
printf '<html>hi</html>\n' > "$tmp/tree/www/index.html"
: > "$tmp/tree/empty.txt"
"$utils" create "$tmp/old.img" --format 1 --size 12M --owner IBMUSER --group STAFF >/dev/null || die "create"
"$utils" cp -r "$tmp/tree/" "$tmp/old.img:/" >/dev/null || die "cp"
"$utils" ln -s alice/notes.txt "$tmp/old.img:/home/link.txt" >/dev/null || die "ln"
prep() { python3 -I "$here/f1prep.py" "$tmp/old.img" "$@" || die "f1prep $*"; }
prep own /home/alice ALICE DEV
prep own /home/alice/notes.txt ALICE DEV
prep own /home/alice/blob.bin ALICE DEV
prep own /www BOB WEB
prep own /www/index.html BOB WEB
prep own /www/big.bin CAROL WEB
prep link /www/index.html /home index-again.html
prep time /www/index.html 1100000000.123456 MS:1700000000468 1200000000.0
prep time /www/big.bin 1100000000.0 3500000000.5 1100000000.0
cat > "$tmp/passwd" <<'EOF'
ibmuser:x:1001:200:Mike:/u/ibmuser:/bin/sh
alice:x:1002:300:Alice:/u/alice:/bin/sh
bob:x:1003:310:Bob::
carol:x:1004:400::
EOF
cat > "$tmp/group" <<'EOF'
staff:x:200:ibmuser
dev:x:300:alice
web:x:310:bob
EOF
"$utils" ls -l "$tmp/old.img:/" | sed 's/^/   /'
oldsha=$(sha "$tmp/old.img")

echo "== put the source on MVS, format the target (UID 1001, GID 200: /etc gets IBMUSER and STAFF)"
put_image "$tmp/old.img" "$old"
put_image "$tmp/old.img" "$old2"
alloc "$new" 3300
{
    echo "//UFSFMT   JOB (ACCT),'FORMAT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    echo "//CONVERT  EXEC PGM=UFSFMT"
    echo "//STEPLIB  DD  DISP=SHR,DSN=$linklib"
    echo "//DISKFILE DD  DISP=OLD,DSN=$new"
    echo "//SYSPRINT DD  SYSOUT=*"
    echo "//SYSTERM  DD  SYSOUT=*"
    echo "//SYSIN    DD  *"
    echo "   FORCE"
    echo "   UID 1001"
    echo "   GID 200"
    echo "   OWNER IBMUSER"
    echo "   GROUP STAFF"
    echo "/*"
    echo "//"
} > "$tmp/fmt.jcl"
run_job fmt "$tmp/fmt.jcl" >/dev/null
check "UFSFMT: return code" 0000 "$(cc fmt)"
getds "$new" "$tmp/new0.img"
new0=$(sha "$tmp/new0.img")

# ------------------------------------------------------------- the refusals
echo "== 1. CHECK, without the names"
migr c1 "CHECK"
cat "$tmp/c1.job"; sysprint c1 | sed 's/^/   /'
check "CHECK without names: return code" 0008 "$(cc c1)"
check "the owners without an entry are listed" 3 "$(sysprint c1 | grep -a -c -E 'UFSMIG120E NO UID FOR OWNER (ALICE|BOB|CAROL)')"
check "the groups without an entry are listed" 2 "$(sysprint c1 | grep -a -c -E 'UFSMIG121E NO GID FOR GROUP (DEV|WEB)')"
check "IBMUSER and STAFF come from the target's /etc" 0 "$(sysprint c1 | grep -a -c -E 'UFSMIG12[01]E.*(IBMUSER|STAFF)')"
getds "$new" "$tmp/new1.img"
check "the target is byte for byte what it was" "$new0" "$(sha "$tmp/new1.img")"

echo "== 2. the run, without the names"
migr c2 ""
sysprint c2 | sed 's/^/   /'
check "refused: return code" 0008 "$(cc c2)"
check "five names listed" 5 "$(sysprint c2 | grep -a -c -E 'UFSMIG12[01]E NO ')"
getds "$new" "$tmp/new2.img"
check "the target is byte for byte what it was" "$new0" "$(sha "$tmp/new2.img")"

echo "== 3. CHECK, with the names"
migr c3 "CHECK|VERBOSE" names
cat "$tmp/c3.job"; sysprint c3 | sed 's/^/   /'
check "CHECK with names: return code (the time after 2038 is a warning)" 0004 "$(cc c3)"
check "CHECK ended" 1 "$(sysprint c3 | grep -a -c 'UFSMIG140I CHECK ENDED')"
check "the source holds 3 directories, 5 files, 1 link, 1 further name" 1 \
    "$(sysprint c3 | grep -a -c 'UFSMIG115I SOURCE: 3 DIRECTORIES, 5 FILES (.* KB), 1 SYMBOLIC LINKS, 1 FURTHER NAMES OF FILES')"
check "the time after 2038 is said" 1 "$(sysprint c3 | grep -a -c 'UFSMIG116W 1 TIMES AFTER JANUARY 2038')"
getds "$new" "$tmp/new3.img"
check "the target is byte for byte what it was" "$new0" "$(sha "$tmp/new3.img")"

# ------------------------------------------------------------ the conversion
echo "== 4. the conversion"
migr c4 "VERBOSE" names
cat "$tmp/c4.job"; sysprint c4 | sed 's/^/   /'; systerm c4 | sed 's/^/   (SYSTERM) /'
check "return code (the time after 2038 is a warning)" 0004 "$(cc c4)"
check "the report says what was made" 1 \
    "$(sysprint c4 | grep -a -c 'UFSMIG160I CONVERTED 3 DIRECTORIES, 5 FILES (.* KB), 1 SYMBOLIC LINKS, 1 FURTHER NAMES OF FILES')"
echo "   storage: $(grep -a -h 'IEF374I' "$tmp"/c4.*.JESYSMSG.txt | sed 's/.*\(VIRT.*\)/\1/') (the region of the step is 512K unless the JCL says otherwise)"
check "the step ran in the default region of 512 KB" 0 "$(cat "$tmp"/c4.*.txt | grep -a -c -E 'S878|S80A|S0C4')"

echo "== 5. the result against the source"
getds "$new" "$tmp/new.img"
getds "$old" "$tmp/old.after.img"
python3 -I "$here/f1cmp.py" "$tmp/old.img" "$tmp/new.img" "$tmp/passwd" "$tmp/group" | sed 's/^/   /'
check "f1cmp: tree, content, modes, times, owners, links" 0 "${PIPESTATUS[0]}"
check "the source is byte for byte what it was" "$oldsha" "$(sha "$tmp/old.after.img")"

{
    echo "//UFSFSCK  JOB (ACCT),'UFSFSCK',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)"
    echo "//CONVERT  EXEC PGM=UFSFSCK"
    echo "//STEPLIB  DD  DISP=SHR,DSN=$linklib"
    echo "//DISKFILE DD  DISP=OLD,DSN=$new"
    echo "//SYSPRINT DD  SYSOUT=*"
    echo "//SYSTERM  DD  SYSOUT=*"
    echo "//SYSIN    DD  *"
    echo "   CHECK"
    echo "/*"
    echo "//"
} > "$tmp/fsck.jcl"
run_job fsck "$tmp/fsck.jcl" >/dev/null
cat "$tmp/fsck.job"; sysprint fsck | sed 's/^/   /'
check "UFSFSCK on the target: return code" 0000 "$(cc fsck)"
check "UFSFSCK finds nothing" 0 "$(sysprint fsck | grep -a -c -E 'UFSFSC[0-9]+[WE]')"

fsck_cmd=""
if [[ -n "${FSCK:-}" ]]; then fsck_cmd=$FSCK
elif command -v fsck_ffs >/dev/null 2>&1; then fsck_cmd=fsck_ffs; fi
if [[ -n "$fsck_cmd" ]]; then
    python3 -I "$here/f2ascii.py" "$tmp/new.img" "$tmp/new.ascii" || check "f2ascii" 0 1
    $fsck_cmd -n -f "$tmp/new.ascii" > "$tmp/fsckffs.txt" 2>&1
    check "fsck_ffs -n -f exit code" 0 "$?"
else
    echo "   (no fsck_ffs: not checked)"
fi

# ----------------------------------------------------------- the same again
echo "== 6. the same job again"
migr c6 "" names
sysprint c6 | sed 's/^/   /'
check "a target that holds files: return code" 0008 "$(cc c6)"
check "it says so" 1 "$(sysprint c6 | grep -a -c 'UFSMIG102E THE TARGET IS NOT EMPTY')"
getds "$new" "$tmp/new6.img"
check "the target is byte for byte what it was" "$(sha "$tmp/new.img")" "$(sha "$tmp/new6.img")"

echo "== 7. a format 2 disk as the source, a format 1 disk as the target"
migr c7 "" names "$new" "$old2"
sysprint c7 | sed 's/^/   /'; systerm c7 | sed 's/^/   (SYSTERM) /'
check "format 2 as the source: return code" 0008 "$(cc c7)"
check "it says so" 1 "$(sysprint c7 | grep -a -c 'UFSMIG022E SOURCE IS NOT A DISK OF FORMAT 1')"
migr c8 "" names "$old" "$old2"
sysprint c8 | sed 's/^/   /'
check "format 1 as the target: return code" 0008 "$(cc c8)"
check "it says so" 1 "$(sysprint c8 | grep -a -c 'UFSMIG025E TARGET IS A DISK OF FORMAT 1')"
getds "$old" "$tmp/old.after2.img"
check "the source is still byte for byte what it was" "$oldsha" "$(sha "$tmp/old.after2.img")"

echo "== 7b. a line of PASSWD that is not an entry"
cp "$tmp/passwd" "$tmp/passwd.ok"
echo "broken line" >> "$tmp/passwd"
migr c9 "CHECK" names
sysprint c9 | sed 's/^/   /'
check "a bad line: return code" 0008 "$(cc c9)"
check "it names the data set and the line" 1 "$(sysprint c9 | grep -a -c 'UFSMIG027E LINE 5 OF DD PASSWD IS NOT AN ENTRY')"
mv "$tmp/passwd.ok" "$tmp/passwd"

if [[ -n "${QUICK:-}" ]]; then   # QUICK=1: stages 1 to 7 only (the rest takes about ten minutes)
    echo
    if [ "$fail" = 0 ]; then echo "migrate.sh (quick): all checks passed"; else echo "migrate.sh (quick): A CHECK FAILED"; fi
    exit "$fail"
fi

# --------------------------------------------------- other block sizes
# A disk of format 1 has the block size it was formatted with, 512 to 8192;
# format 2 is 4096.  A file of 700 KB: double indirect blocks at 1024.
put_image_bs() {   # put_image_bs FILE DSN BLKSIZE
    local size blocks tracks perTrack
    size=$(stat -c %s "$1")
    blocks=$((size / $3))
    case "$3" in 1024) perTrack=15 ;; 2048) perTrack=8 ;; 8192) perTrack=2 ;; *) perTrack=4 ;; esac
    tracks=$(( (blocks + perTrack - 1) / perTrack + 4 ))
    curl -s -o /dev/null -u "$mauth" "${h[@]}" -X DELETE "$mvsmf/restfiles/ds/$2" || true
    curl -s -u "$mauth" "${h[@]}" -H "Content-Type: application/json" -X POST \
         -d "{\"dsorg\":\"PS\",\"alcunit\":\"TRK\",\"primary\":$tracks,\"secondary\":0,\"recfm\":\"U\",\"lrecl\":$3,\"blksize\":$3}" \
         -w "   allocate $2: $tracks tracks of blocks of $3, HTTP %{http_code}\n" "$mvsmf/restfiles/ds/$2"
    curl -s -u "$mauth" "${h[@]}" -H "Content-Type: application/octet-stream" -H "X-IBM-Data-Type: binary" \
         --data-binary @"$1" -X PUT -w "   upload $size bytes ($blocks blocks), HTTP %{http_code}\n" "$mvsmf/restfiles/ds/$2"
}

for bs in 1024 8192; do
    echo "== 8. a source of block size $bs"
    rm -rf "$tmp/t$bs"; mkdir -p "$tmp/t$bs/d/e"
    head -c 700000 /dev/urandom > "$tmp/t$bs/d/big"
    echo "x" > "$tmp/t$bs/d/e/small"
    "$utils" create "$tmp/o$bs.img" --format 1 --blksize "$bs" --size 3M --owner IBMUSER --group STAFF >/dev/null || die "create $bs"
    "$utils" cp -r "$tmp/t$bs/" "$tmp/o$bs.img:/" >/dev/null || die "cp $bs"
    python3 -I "$here/f1prep.py" "$tmp/o$bs.img" own /d/e BOB WEB
    python3 -I "$here/f1prep.py" "$tmp/o$bs.img" own /d/e/small BOB WEB
    python3 -I "$here/f1prep.py" "$tmp/o$bs.img" link /d/big /d/e big-again
    o=IBMUSER.M$stamp.O$bs
    dsns+=("$o")
    put_image_bs "$tmp/o$bs.img" "$o" "$bs"
    alloc "$new" 1000
    run_job f$bs "$tmp/fmt.jcl" >/dev/null
    check "UFSFMT: return code" 0000 "$(cc f$bs)"
    migr b$bs "" names "$o" "$new"
    sysprint b$bs | sed 's/^/   /'
    check "block size $bs: return code" 0000 "$(cc b$bs)"
    getds "$new" "$tmp/n$bs.img"
    python3 -I "$here/f1cmp.py" "$tmp/o$bs.img" "$tmp/n$bs.img" "$tmp/passwd" "$tmp/group" | sed 's/^/   /'
    check "block size $bs: f1cmp" 0 "${PIPESTATUS[0]}"
    run_job fk$bs "$tmp/fsck.jcl" >/dev/null
    check "block size $bs: UFSFSCK finds nothing" 0000 "$(cc fk$bs)"
done

# ---------------------------------------------------------- many files
# A directory of 1100 entries holds 18 blocks at 4096, more than the 16 that
# are direct: the entries of format 1 go on in the single indirect block.
echo "== 9. 1200 files, a directory of 1100 entries"
rm -rf "$tmp/many"; mkdir -p "$tmp/many/a" "$tmp/many/b"
for i in $(seq 1 1100); do printf 'file %04d\n' "$i" > "$tmp/many/a/f$(printf %04d "$i")"; done
for i in $(seq 1 100); do head -c $(( i * 31 )) /dev/urandom > "$tmp/many/b/g$(printf %04d "$i")"; done
"$utils" create "$tmp/many.img" --format 1 --size 16M --inodes 50 --owner IBMUSER --group STAFF >/dev/null || die "create many"
"$utils" cp -r "$tmp/many/" "$tmp/many.img:/" >/dev/null || die "cp many"
python3 -I "$here/f1prep.py" "$tmp/many.img" link /b/g0100 /a hard-0100
python3 -I "$here/f1prep.py" "$tmp/many.img" link /b/g0100 /b hard-again
om=IBMUSER.M$stamp.MANY
dsns+=("$om")
put_image "$tmp/many.img" "$om"
alloc "$new" 3000
sed 's/^   FORCE$/   FORCE\n   INODES 5/' "$tmp/fmt.jcl" > "$tmp/fmtm.jcl"
run_job fm "$tmp/fmtm.jcl" >/dev/null
check "UFSFMT: return code" 0000 "$(cc fm)"
migr m1 "" names "$om" "$new"
sysprint m1 | sed 's/^/   /'
check "1200 files: return code" 0000 "$(cc m1)"
check "1200 files: the report says what was made" 1 \
    "$(sysprint m1 | grep -a -c 'UFSMIG160I CONVERTED 2 DIRECTORIES, 1200 FILES')"
getds "$new" "$tmp/nm.img"
python3 -I "$here/f1cmp.py" "$tmp/many.img" "$tmp/nm.img" "$tmp/passwd" "$tmp/group" | sed 's/^/   /'
check "1200 files: f1cmp" 0 "${PIPESTATUS[0]}"
run_job fkm "$tmp/fsck.jcl" >/dev/null
check "1200 files: UFSFSCK finds nothing" 0000 "$(cc fkm)"

echo
if [ "$fail" = 0 ]; then echo "migrate.sh: all checks passed"; else echo "migrate.sh: A CHECK FAILED"; fi
exit "$fail"
