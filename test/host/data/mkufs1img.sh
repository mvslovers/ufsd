#!/bin/sh
# mkufs1img.sh OUTDIR [ebcdic]
#
# Builds the tree that TSTUFSF2 reads and the big-endian UFS1 image of it.
# Needs python3 (builds tree/ and the manifest) and makefs (NetBSD / the Debian
# "makefs" package; makes the image), and root for the owner.  A host that has
# only one of the two runs the script once for each, the second time on the
# same OUTDIR: a step whose tool is missing is skipped, and the script says so.
# OUTDIR gets tree/, ufs1-test.img (8 MB, one cylinder group), ufs1-multi.img
# (40 MB, two groups), ufs1-wtest.img and ufs1-wmulti.img (the same two with the
# cluster maps taken out, nocluster.py: the images the write tests start from,
# TSTUFSW2 and test/stc/f2write.sh) and ufs1-test.manifest, one line per object:
#
#   type  mode(octal)  uid  gid  size  crc32(hex)  path
#
# type is d, f or l; for a link the size is the length of the target and the
# crc32 is that of the target.  The names and link targets are ASCII, which
# is what the host test compiles its path literals as.  With the second
# argument "ebcdic" every name and every link target is written as CP037
# bytes instead, which is how UFSD stores them on MVS (plan-2.0, B.4); the
# manifest then lists the ASCII names, so one manifest serves both images.
# The committed images are gzipped:
#   ufs1-test.img.gz, ufs1-multi.img.gz                   the ASCII ones (TSTUFSF2)
#   ufs1-test.ebcdic.img.gz, ufs1-multi.ebcdic.img.gz     the EBCDIC ones (TSTUFSLS,
#                                                         test/stc/f2read.sh)
#   ufs1-wtest.img.gz, ufs1-wmulti.img.gz                 the ASCII ones (TSTUFSW2)
#   ufs1-wtest.ebcdic.img.gz, ufs1-wmulti.ebcdic.img.gz   the EBCDIC ones (f2write.sh)
# The EBCDIC images get one more step, ebcdicdots.py: makefs writes "." and ".."
# as ASCII, and UFSD on MVS looks for the EBCDIC ones.
#
# Tree (the numbers are what the test depends on):
#   hello.txt            28 bytes
#   zero.bin             0 bytes
#   one.bin              1 byte
#   blk.bin              4096 bytes, exactly one block
#   blk1.bin             4097 bytes, a block and a one-byte fragment tail
#   dir1/note.txt        12 bytes
#   dir1/pattern.bin     20000 bytes: four blocks and a three-fragment tail
#   dir1/big.bin         70000 bytes: needs the single indirect block
#   huge.bin             4400000 bytes: needs the double indirect block
#   link-fast            symbolic link, target "hello.txt" (kept in the inode)
#   link-slow            symbolic link, 109-character target (kept in a block)
#   empty/               empty directory
#   many/entry-000-xxxxxxxxxx .. entry-299-xxxxxxxxxx
#                        300 files: the directory takes two blocks and a
#                        two-fragment tail
#   long/<255 x 'a'>     file with a name of 255 characters
#   long/<200 x 'b'>/x   directory with a name of 200 characters
set -e
out=$1
ebcdic=$2
if command -v python3 >/dev/null 2>&1; then
rm -rf "$out/tree" "$out/ufs1-test.img" "$out/ufs1-test.manifest"
mkdir -p "$out/tree"
python3 -I - "$out" "$ebcdic" <<'PY'
import os, sys, zlib
out, ebc = sys.argv[1], sys.argv[2] == 'ebcdic'
t = out + '/tree'
man = []
def enc(name):
    return name.encode('cp037') if ebc else name.encode('ascii')
def host(path):
    return b'/'.join(enc(p) for p in path.split('/'))
def put(path, data, mode=0o664):
    fn = os.fsencode(t) + b'/' + host(path)
    open(fn, 'wb').write(data)
    os.chmod(fn, mode)
    man.append(('f', mode, len(data), zlib.crc32(data) & 0xffffffff, path))
def mkdir(path, mode=0o775):
    fn = os.fsencode(t) + b'/' + host(path)
    os.makedirs(fn, exist_ok=True)
    os.chmod(fn, mode)
    man.append(('d', mode, 0, 0, path))
def link(path, target):
    fn = os.fsencode(t) + b'/' + host(path)
    tg = enc(target)
    os.symlink(tg, fn)
    man.append(('l', 0o777, len(target), zlib.crc32(target.encode('ascii')) & 0xffffffff, path))
def pat(n, a, b, m):
    return bytes((i * a + b) % m for i in range(n))
put('hello.txt', b'Hello from UFS1 big-endian.\n')
put('zero.bin', b'')
put('one.bin', b'x')
put('blk.bin', pat(4096, 3, 1, 251))
put('blk1.bin', pat(4097, 5, 2, 247))
mkdir('dir1')
put('dir1/note.txt', b'second file\n')
put('dir1/pattern.bin', pat(20000, 7, 3, 251))
put('dir1/big.bin', pat(70000, 13, 5, 253))
put('huge.bin', pat(4400000, 11, 7, 241), 0o640)
link('link-fast', 'hello.txt')
slow = 'dir1/' + './' * 48 + 'note.txt'
assert len(slow) == 109
link('link-slow', slow)
mkdir('empty', 0o755)
mkdir('many')
for i in range(300):
    put('many/entry-%03d-xxxxxxxxxx' % i, ('file %d\n' % i).encode(), 0o644)
mkdir('long')
put('long/' + 'a' * 255, b'name of 255 characters\n')
mkdir('long/' + 'b' * 200)
put('long/' + 'b' * 200 + '/x', b'inside a 200 character directory\n')
man.sort(key=lambda m: m[4])
with open(out + '/ufs1-test.manifest', 'w') as f:
    for ty, mode, size, crc, path in man:
        f.write('%s %o 1000 100 %d %08x %s\n' % (ty, mode, size, crc, path))
PY
else
    echo "mkufs1img: no python3, tree and manifest not built" >&2
fi
if command -v makefs >/dev/null 2>&1; then
    chown -R 1000:100 "$out/tree"
    makefs -t ffs -B be -o version=1,bsize=4096,fsize=1024 -M 8m -T 1700000000 \
        "$out/ufs1-test.img" "$out/tree"
    # The same tree on 40 MB: two cylinder groups, and the inodes of the
    # tree spill into the second.
    makefs -t ffs -B be -o version=1,bsize=4096,fsize=1024 -M 40m -T 1700000000 \
        "$out/ufs1-multi.img" "$out/tree"
else
    echo "mkufs1img: no makefs, image not built" >&2
fi
# The write tests start from images without cluster maps: UFSD does not keep
# them, and mounts a disk that has them read-only.
if command -v python3 >/dev/null 2>&1; then
    for n in test multi; do
        [ -f "$out/ufs1-$n.img" ] || continue
        cp "$out/ufs1-$n.img" "$out/ufs1-w$n.img"
        python3 -I "$(dirname "$0")/nocluster.py" "$out/ufs1-w$n.img"
    done
fi
# makefs writes "." and ".." as ASCII; for the EBCDIC images they are rewritten
if [ "$ebcdic" = ebcdic ] && command -v python3 >/dev/null 2>&1; then
    for f in "$out/ufs1-test.img" "$out/ufs1-multi.img" "$out/ufs1-wtest.img" "$out/ufs1-wmulti.img"; do
        [ -f "$f" ] && python3 -I "$(dirname "$0")/ebcdicdots.py" "$f"
    done
fi
