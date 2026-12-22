#!/bin/sh
# make-image.sh OUTDIR
# Build the test tree and the big-endian UFS1 image from it (run in the throwaway
# tool container, where makefs is installed).  OUTDIR gets tree/ and ufs1-be.img.
#
#   hello.txt            28 bytes of text
#   dir1/note.txt        12 bytes of text
#   dir1/pattern.bin     20000 bytes, byte i = (i*7+3) % 251: four blocks and a fragment tail
#   dir1/big.bin         70000 bytes, byte i = (i*13+5) % 253: needs the single indirect block
#   <9 bytes>            a file whose name is "HELLO.TXT" in EBCDIC (C8 C5 D3 D3 D6 4B E3 E7 E3)
#
# The time stamps are capped with -T so the image does not depend on the day it is built.
set -e
out=$1
mkdir -p "$out/tree/dir1"
python3 -I - "$out/tree" <<'PY'
import os, sys
t = sys.argv[1]
open(t + '/hello.txt', 'wb').write(b'Hello from UFS1 big-endian.\n')
open(t + '/dir1/note.txt', 'wb').write(b'second file\n')
open(t + '/dir1/pattern.bin', 'wb').write(bytes((i * 7 + 3) % 251 for i in range(20000)))
open(t + '/dir1/big.bin', 'wb').write(bytes((i * 13 + 5) % 253 for i in range(70000)))
open(os.fsencode(t) + b'/' + bytes([0xC8, 0xC5, 0xD3, 0xD3, 0xD6, 0x4B, 0xE3, 0xE7, 0xE3]), 'wb').write(b'EBCDIC-named file\n')
PY
# owner and modes are part of the image: fix them (needs root, as in the tool container)
find "$out/tree" -type d -exec chmod 775 {} +
find "$out/tree" -type f -exec chmod 664 {} +
chown -R 1000:1000 "$out/tree"
rm -f "$out/ufs1-be.img"
makefs -t ffs -B be -o version=1,bsize=4096,fsize=1024 -M 2m -T 1700000000 "$out/ufs1-be.img" "$out/tree"
