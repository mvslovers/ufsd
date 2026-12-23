# ebcdicdots.py [--ascii] IMAGE...
#
# With --ascii the other way round: an image that UFSD wrote on MVS has "." and
# ".." as 0x4B and 0x4B 0x4B, and fsck_ffs looks for the ASCII ones; they are
# rewritten as 0x2E and 0x2E 0x2E (every other name is opaque bytes to it).
# test/stc/f2write.sh does it to the data sets it downloads.
#
# The names of the EBCDIC test images are CP037 bytes, but "." and ".." are
# written by makefs itself, as ASCII.  UFSD on MVS compares names with its own
# (EBCDIC) literals, so these entries are rewritten here, in place, as 0x4B and
# 0x4B 0x4B.  Reads the superblock and the directory inodes of a big-endian UFS1
# image of 4096-byte blocks; directories of up to 12 blocks plus the single
# indirect block, which is all the test tree has.
import struct, sys

to_ascii = '--ascii' in sys.argv[1:]
args = [a for a in sys.argv[1:] if a != '--ascii']
src, dst = (b'\x4b', b'\x2e') if to_ascii else (b'\x2e', b'\x4b')

def u32(b, o): return struct.unpack('>I', b[o:o + 4])[0]
def u16(b, o): return struct.unpack('>H', b[o:o + 2])[0]

def fix(path):
    img = bytearray(open(path, 'rb').read())
    sb = 8192
    assert u32(img, sb + 1372) == 0x00011954, 'not UFS1: ' + path
    bsize, fsize, frag = u32(img, sb + 48), u32(img, sb + 52), u32(img, sb + 56)
    ncg, ipg, fpg, iblkno = u32(img, sb + 44), u32(img, sb + 184), u32(img, sb + 188), u32(img, sb + 16)
    inopb = bsize // 128
    fixed = 0
    for ino in range(2, ncg * ipg):
        cg = ino // ipg
        blk = fpg * cg + iblkno + ((ino % ipg) // inopb) * frag
        off = blk * fsize + (ino % inopb) * 128
        mode = u16(img, off)
        if mode & 0xF000 != 0x4000:
            continue
        size = u32(img, off + 12)
        ptrs = [u32(img, off + 40 + 4 * i) for i in range(12)]
        ind = u32(img, off + 88)
        if ind:
            ptrs += [u32(img, ind * fsize + 4 * i) for i in range(bsize // 4)]
        for lbn in range((size + bsize - 1) // bsize):
            if lbn >= len(ptrs) or ptrs[lbn] == 0:
                continue
            base = ptrs[lbn] * fsize
            end = min(bsize, size - lbn * bsize)
            pos = 0
            while pos < end:
                reclen = u16(img, base + pos + 4)
                if reclen < 8 or pos + reclen > end:
                    break
                namlen = img[base + pos + 7]
                if u32(img, base + pos) and namlen in (1, 2):
                    name = bytes(img[base + pos + 8:base + pos + 8 + namlen])
                    if name == src * namlen:
                        img[base + pos + 8:base + pos + 8 + namlen] = dst * namlen
                        fixed += 1
                pos += reclen
    open(path, 'wb').write(img)
    print('ebcdicdots: %s: %d entries' % (path, fixed))

for p in args:
    fix(p)
