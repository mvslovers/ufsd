# f2ascii.py IMAGE OUT
#
# UFSFMT on MVS writes the names "." and ".." of the root directory with its
# own (EBCDIC) characters, which is what UFSD on MVS looks for (plan-2.0, B.4).
# fsck_ffs wants them as ASCII.  This copies a format 2 image and rewrites the
# two entries of the root directory, in the copy, as ASCII; nothing else is
# changed.  Reads the superblock and inode 2 of group 0 of a big-endian UFS1
# image; the root directory UFSFMT writes is one chunk of 512 bytes in one
# fragment.
import struct, sys

def u32(b, o): return struct.unpack('>I', b[o:o + 4])[0]
def u16(b, o): return struct.unpack('>H', b[o:o + 2])[0]

img = bytearray(open(sys.argv[1], 'rb').read())
sb = 8192
assert u32(img, sb + 1372) == 0x00011954, 'not UFS1'
fsize, iblkno = u32(img, sb + 52), u32(img, sb + 16)
ino = iblkno * fsize + 2 * 128
assert u16(img, ino) & 0xF000 == 0x4000, 'inode 2 is not a directory'
d = u32(img, ino + 40) * fsize
# "." is entry 1 (inode, reclen 12, type, namlen 1, name); ".." follows at +12
assert img[d + 7] == 1 and img[d + 8] == 0x4B, 'not an EBCDIC "." entry'
assert img[d + 12 + 7] == 2 and img[d + 12 + 8] == 0x4B and img[d + 12 + 9] == 0x4B
img[d + 8] = 0x2E
img[d + 12 + 8] = 0x2E
img[d + 12 + 9] = 0x2E
open(sys.argv[2], 'wb').write(img)
