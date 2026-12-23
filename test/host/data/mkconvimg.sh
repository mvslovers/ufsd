#!/bin/sh
# mkconvimg.sh OUTDIR
#
# Builds the image that TSTUFSLS reads as its third disk (/F2C, #316): a format 1
# image, the way UFSD 1.x wrote it, converted to format 2 by `ufsd-utils convert`.
# What it checks is the pair UFSD and ufsd-utils: a disk that ufsd-utils wrote
# must mount and list the tree it was made from.  Needs python3 and a
# ufsd-utils (UFSD_UTILS, default `ufsd-utils` on the PATH; main from
# 2026-12-23 or later, which writes "." and ".." in EBCDIC, ufsd-utils#34).
# OUTDIR gets
#
#   tree/                the host tree the format 1 image is made from
#   ufs1-conv.f1.img     the format 1 image (20 MB), not committed
#   ufs1-conv.img        the converted image (20 MB, two cylinder groups)
#   ufs1-conv.manifest   one line per object, as ufs1-test.manifest has it
#
# and the committed copy is `gzip -n -9 ufs1-conv.img`.  ufs1-conv.passwd and
# ufs1-conv.group (next to this script) are the mapping `convert` was given:
# format 1 names the owner IBMUSER and the group STAFF, the image numbers them
# 1001 and 200.  Names and link targets are in EBCDIC in the image already, as
# format 1 stores them; the manifest lists the ASCII names.
#
# ufsd-utils gives every file and directory the mode 755 and every link 777,
# and cannot make a hard link, so the manifest says that.  Tree (the numbers
# are what TSTUFSLS depends on):
#   hello.txt, zero.bin, one.bin, blk.bin, blk1.bin, huge.bin (4400000 bytes:
#                        the double indirect block)
#   dir1/note.txt, dir1/pattern.bin, dir1/big.bin
#   link-fast            symbolic link, target "hello.txt"
#   link-slow            symbolic link, 109-character target
#   empty/               empty directory
#   many/entry-000-xxxxxxxxxx .. entry-149-xxxxxxxxxx
#                        150 files: the directory takes two blocks
#   long/<59 x 'a'>      file with the longest name format 1 has
#   long/<59 x 'b'>/x    directory with a name of 59 characters
# which is 161 files, 5 directories and 2 links.
set -e
out=$1
here=$(cd "$(dirname "$0")" && pwd)
uu=${UFSD_UTILS:-ufsd-utils}
command -v python3 >/dev/null 2>&1 || { echo "mkconvimg: no python3" >&2; exit 1; }
command -v "$uu" >/dev/null 2>&1 || { echo "mkconvimg: no ufsd-utils (UFSD_UTILS)" >&2; exit 1; }
mkdir -p "$out"
rm -rf "$out/tree" "$out/ufs1-conv.f1.img" "$out/ufs1-conv.img" "$out/ufs1-conv.manifest"
mkdir "$out/tree"
python3 -I - "$out" <<'PY'
import os, sys, zlib
out = sys.argv[1]
t = out + '/tree'
man = []
def put(path, data):
    open(t + '/' + path, 'wb').write(data)
    man.append(('f', 0o755, len(data), zlib.crc32(data) & 0xffffffff, path))
def mkdir(path):
    os.makedirs(t + '/' + path, exist_ok=True)
    man.append(('d', 0o755, 0, 0, path))
def link(path, target):
    man.append(('l', 0o777, len(target), zlib.crc32(target.encode('ascii')) & 0xffffffff, path))
def pat(n, a, b, m):
    return bytes((i * a + b) % m for i in range(n))
put('hello.txt', b'Hello from format 1, converted.\n')
put('zero.bin', b'')
put('one.bin', b'x')
put('blk.bin', pat(4096, 3, 1, 251))
put('blk1.bin', pat(4097, 5, 2, 247))
mkdir('dir1')
put('dir1/note.txt', b'second file\n')
put('dir1/pattern.bin', pat(20000, 7, 3, 251))
put('dir1/big.bin', pat(70000, 13, 5, 253))
put('huge.bin', pat(4400000, 11, 7, 241))
link('link-fast', 'hello.txt')
slow = 'dir1/' + './' * 48 + 'note.txt'
assert len(slow) == 109
link('link-slow', slow)
mkdir('empty')
mkdir('many')
for i in range(150):
    put('many/entry-%03d-xxxxxxxxxx' % i, ('file %d\n' % i).encode())
mkdir('long')
put('long/' + 'a' * 59, b'name of 59 characters\n')
mkdir('long/' + 'b' * 59)
put('long/' + 'b' * 59 + '/x', b'inside a 59 character directory\n')
man.sort(key=lambda m: m[4])
with open(out + '/ufs1-conv.manifest', 'w') as f:
    for ty, mode, size, crc, path in man:
        f.write('%s %o 1001 200 %d %08x %s\n' % (ty, mode, size, crc, path))
PY
"$uu" create --format 1 --size 20M --owner IBMUSER --group STAFF "$out/ufs1-conv.f1.img" >/dev/null
"$uu" cp -r -b "$out/tree/" "$out/ufs1-conv.f1.img:/" >/dev/null
"$uu" ln -s hello.txt "$out/ufs1-conv.f1.img:/link-fast" >/dev/null
"$uu" ln -s "dir1/$(printf './%.0s' $(seq 48))note.txt" "$out/ufs1-conv.f1.img:/link-slow" >/dev/null
"$uu" convert --passwd "$here/ufs1-conv.passwd" --group "$here/ufs1-conv.group" \
    "$out/ufs1-conv.f1.img" "$out/ufs1-conv.img"
