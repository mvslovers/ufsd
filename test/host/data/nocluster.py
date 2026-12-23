#!/usr/bin/env python3
"""nocluster.py IMAGE... -- take the cluster maps out of a big-endian UFS1 image.

makefs writes a cluster summary and a cluster map into every cylinder group
(fs_contigsumsize 16).  UFSD's allocator does not keep them (plan-2.0, B.1:
"left out on purpose"; UFSFMT writes images without them), so a disk that has
them is mounted read-only.  The images the write test (TSTUFSW2) starts from
are the images of TSTUFSF2 with this script run on them: fs_contigsumsize 0
in every superblock, and in every group block no cluster summary and no
cluster map (the free map is then the last area of the block, as in a group
UFSFMT writes).  fsck_ffs calls the result clean.

Run by mkufs1img.sh; usage: python3 -I nocluster.py ufs1-test.img [...]
"""
import struct
import sys

SB_AT = 8192
SB = dict(sblkno=8, cblkno=12, cgoffset=24, cgmask=28, ncg=44, fsize=52,
          fpg=188, contigsum=1316)
CG = dict(cgx=12, freeoff=96, nextfreeoff=100, clustersumoff=104,
          clusteroff=108, nclusterblks=112)


def be32(b, o):
    return struct.unpack('>I', b[o:o + 4])[0]


def put32(b, o, v):
    b[o:o + 4] = struct.pack('>I', v)


def fix(path):
    with open(path, 'rb') as f:
        img = bytearray(f.read())
    sb = {k: be32(img, SB_AT + v) for k, v in SB.items()}
    if sb['contigsum'] == 0:
        print('%s: no clusters' % path)
        return
    fsize, fpg = sb['fsize'], sb['fpg']
    for c in range(sb['ncg']):
        start = fpg * c + sb['cgoffset'] * (c & ~sb['cgmask'])
        base = (start + sb['cblkno']) * fsize
        assert be32(img, base + CG['cgx']) == c
        free = be32(img, base + CG['freeoff'])
        put32(img, base + CG['nextfreeoff'], free + (fpg + 7) // 8)
        put32(img, base + CG['clustersumoff'], 0)
        put32(img, base + CG['clusteroff'], 0)
        put32(img, base + CG['nclusterblks'], 0)
        # the bytes the cluster maps held are not used any more
        end = base + free + (fpg + 7) // 8
        stop = base + be32(img, SB_AT + 160)          # fs_cgsize
        img[end:stop] = bytes(stop - end)
        # the superblock copy of the group
        copy = (start + sb['sblkno']) * fsize
        if be32(img, copy + 1372) == 0x00011954:
            put32(img, copy + SB['contigsum'], 0)
    put32(img, SB_AT + SB['contigsum'], 0)
    with open(path, 'wb') as f:
        f.write(img)
    print('%s: clusters taken out of %d groups' % (path, sb['ncg']))


if __name__ == '__main__':
    for p in sys.argv[1:]:
        fix(p)
