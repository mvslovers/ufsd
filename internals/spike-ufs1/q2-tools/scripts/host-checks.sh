#!/bin/sh
# host-checks.sh IMAGE TREE FSCK_FFS
# The checks on the host side of question 2, one after the other, with the
# commands echoed.  Run in the tool container; output is data/host/checks.txt.
img=$1; tree=$2; fsck=$3
run() { echo; echo "\$ $*"; "$@" 2>&1; echo "[exit $?]"; }
echo "== the image"
run ls -l "$img"
run sha256sum "$img"
run python3 -I -c "import sys,zlib; print('crc32 %08X' % zlib.crc32(open(sys.argv[1],'rb').read()))" "$img"
echo
echo "== byte order: boot area, super block, magic (fs_magic is at super block + 1372 = byte 9564)"
run xxd -s 0 -l 16 "$img"
run xxd -s 8192 -l 64 "$img"
run xxd -s 9560 -l 16 "$img"
echo
echo "== the files of the tree: size, sha256, crc32"
for f in hello.txt dir1/note.txt dir1/pattern.bin dir1/big.bin; do
  python3 -I -c "
import hashlib, sys, zlib
d = open(sys.argv[1], 'rb').read()
print(len(d), hashlib.sha256(d).hexdigest(), '%08X' % zlib.crc32(d), sys.argv[2])" "$tree/$f" "$f"
done
echo
echo "== fsck_ffs on the image (read only: -n)"
run "$fsck" -n -f "$img"
echo
echo "== fsck_ffs finds damage (control): link count of inode 3 changed from 2 to 7 in a copy"
cp "$img" /tmp/damaged.img
python3 -I - <<'PY'
d = bytearray(open('/tmp/damaged.img', 'rb').read())
b = 28 * 1024 + 3 * 128
d[b+2:b+4] = (7).to_bytes(2, 'big')
open('/tmp/damaged.img', 'wb').write(d)
PY
run "$fsck" -n -f /tmp/damaged.img
echo
echo "== Sleuth Kit reads it in user space (no mount, no root)"
run fsstat -f ufs1 "$img"
run fls -f ufs1 -r -p "$img"
for ino in 4 6 7 8; do
  echo; echo "\$ icat -f ufs1 $img $ino | sha256sum"; icat -f ufs1 "$img" $ino | sha256sum
done
