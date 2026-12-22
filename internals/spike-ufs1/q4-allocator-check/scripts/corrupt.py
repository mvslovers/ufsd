#!/usr/bin/env python3
"""Make a damaged copy of a big-endian image, to show that fsck_ffs is not blind.

usage: python3 -I corrupt.py IMAGE OUT KIND MODEL.manifest.inodes
  KIND  bitmap   mark one used fragment of a file as free in its group's map
        nlink    raise the link count of /hello.txt by one
        size     cut the size of /dir1/big.bin by one block (its blocks stay)
Block size 4096, fragment size 1024, 16384 fragments per group, 2048 inodes per
group, inode table at fragment 28: the layout of the check; anything else is
refused.
"""
import struct, sys

FSIZE, FPG, IPG, IBLKNO, CBLKNO = 1024, 16384, 2048, 28, 24


def be32(b, o):
    return struct.unpack('>I', b[o:o + 4])[0]


def main():
    img = bytearray(open(sys.argv[1], 'rb').read())
    kind = sys.argv[3]
    inodes = {}
    for line in open(sys.argv[4], 'rb').read().split(b'\n'):
        if line:
            n, p = line.split(b' ', 1)
            inodes[p] = int(n)
    sb = 8192
    if be32(img, sb + 1372) != 0x011954 or be32(img, sb + 48) != 4096 or be32(img, sb + 52) != FSIZE \
            or be32(img, sb + 188) != FPG or be32(img, sb + 184) != IPG:
        sys.exit('not the layout of the check')

    def ioff(ino):
        cg = ino // IPG
        return cg * FPG * FSIZE + IBLKNO * FSIZE + (ino % IPG) * 128

    if kind == 'nlink':
        o = ioff(inodes[b'/hello.txt'])
        n = struct.unpack('>H', img[o + 2:o + 4])[0]
        img[o + 2:o + 4] = struct.pack('>H', n + 1)
    elif kind == 'size':
        o = ioff(inodes[b'/dir1/big.bin'])
        hi, lo = struct.unpack('>II', img[o + 8:o + 16])
        img[o + 12:o + 16] = struct.pack('>I', lo - 4096)
    elif kind == 'bitmap':
        o = ioff(inodes[b'/dir1/pattern.bin'])
        db0 = be32(img, o + 40)                  # first data block of the file
        cg = db0 // FPG
        cgo = (cg * FPG + CBLKNO) * FSIZE
        freeoff = be32(img, cgo + 96)           # cg_freeoff
        bit = db0 % FPG
        img[cgo + freeoff + bit // 8] |= 1 << (bit % 8)
    else:
        sys.exit('unknown kind')
    open(sys.argv[2], 'wb').write(img)


main()
