#!/bin/sh
# Build NetBSD's fsck_ffs on Linux, unmodified, with glibc (run in the throwaway
# tool container; needs gcc and libbsd-dev).
#
# usage: build.sh NETBSD_SRC OUT_DIR
#   NETBSD_SRC  a checkout of https://github.com/NetBSD/src with at least
#               sbin/fsck_ffs sbin/fsck sbin/dump sys/ufs sys/kern sys/sys
#   OUT_DIR     receives the objects and OUT_DIR/fsck_ffs
#
# Nothing of NetBSD is changed or copied into this repository: compat.h supplies
# the NetBSD-isms glibc lacks, stubs/ the headers of kernel and disk interfaces
# an image check never uses, glue.c the few library functions (disk geometry
# from a device, progress bar, snapshots) that are replaced by no-ops.
set -e
SRC=$1; OUT=$2
HERE=$(cd "$(dirname "$0")" && pwd)
INC=$OUT/inc
mkdir -p "$INC/sys"
ln -sfn "$SRC/sys/ufs" "$INC/ufs"
cp -r "$HERE"/stubs/. "$INC"/
cp "$SRC/sys/sys/wapbl.h" "$SRC/sys/sys/wapbl_replay.h" "$SRC/sys/sys/quota.h" "$INC/sys/"
FF=$SRC/sbin/fsck_ffs
CFLAGS="-g -O1 -w -std=gnu11 -include $HERE/compat.h -I$HERE -I$INC -I$SRC/sbin/fsck -I$FF -I$SRC/sbin/dump -DWAPBL_DEBUG_PRINT=0 -D_FILE_OFFSET_BITS=64"
FILES="$FF/dir.c $FF/inode.c $FF/main.c $FF/pass1.c $FF/pass1b.c $FF/pass2.c $FF/pass3.c $FF/pass4.c $FF/pass5.c $FF/pass6.c
 $FF/setup.c $FF/utilities.c $FF/quota2.c $FF/wapbl.c
 $SRC/sbin/fsck/fsutil.c
 $SRC/sys/ufs/ffs/ffs_subr.c $SRC/sys/ufs/ffs/ffs_tables.c $SRC/sys/ufs/ffs/ffs_bswap.c $SRC/sys/ufs/ffs/ffs_appleufs.c
 $SRC/sys/ufs/ufs/quota2_subr.c $SRC/sys/kern/vfs_wapbl.c $HERE/glue.c"
ok=1
for f in $FILES; do
  o=$OUT/$(basename "$f" .c).o
  if ! gcc $CFLAGS -c "$f" -o "$o" 2>"$o.err"; then
    echo "FAILED $f"; grep -m3 error "$o.err"; ok=0
  fi
done
[ $ok = 1 ] && gcc -o "$OUT/fsck_ffs" "$OUT"/*.o -lbsd && echo "built $OUT/fsck_ffs"
