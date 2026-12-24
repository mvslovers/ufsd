# f2ascii.py IMAGE OUT
#
# UFSFMT on MVS writes the names in the directories it makes with its own
# (EBCDIC) characters, which is what UFSD on MVS looks for (plan-2.0, B.4).
# fsck_ffs wants them as ASCII.  This copies a format 2 image and rewrites the
# names of the root directory (".", ".." and "etc") and of /etc (".", "..",
# "passwd" and "group", #288), in the copy, as ASCII; nothing else is changed
# (the bytes of the two files stay as they are).  Reads the superblock and the
# inodes 2 and 3 of group 0 of a big-endian UFS1 image; each directory UFSFMT
# writes is one chunk of 512 bytes in one fragment.
import struct, sys

def u32(b, o): return struct.unpack('>I', b[o:o + 4])[0]
def u16(b, o): return struct.unpack('>H', b[o:o + 2])[0]

img = bytearray(open(sys.argv[1], 'rb').read())
sb = 8192
assert u32(img, sb + 1372) == 0x00011954, 'not UFS1'
fsize, iblkno = u32(img, sb + 52), u32(img, sb + 16)

def inode(n): return iblkno * fsize + n * 128

def asciify(d):
    """the entries of the directory chunk at byte d: EBCDIC names to ASCII;
    returns the (name, inode) of each"""
    seen = []
    off = 0
    while off < 512:
        ino, reclen, namlen = u32(img, d + off), u16(img, d + off + 4), img[d + off + 7]
        assert reclen >= 12 and off + reclen <= 512, 'a damaged directory chunk'
        if ino:
            raw = bytes(img[d + off + 8:d + off + 8 + namlen])
            name = raw.decode('cp037')
            img[d + off + 8:d + off + 8 + namlen] = name.encode('ascii')
            seen.append((name, ino))
        off += reclen
    return seen

root = inode(2)
assert u16(img, root) & 0xF000 == 0x4000, 'inode 2 is not a directory'
names = asciify(u32(img, root + 40) * fsize)
assert (".", 2) in names and ("..", 2) in names, 'the root has no EBCDIC "." and ".."'
for name, ino in names:
    if name == "etc":
        e = inode(ino)
        assert u16(img, e) & 0xF000 == 0x4000, '/etc is not a directory'
        asciify(u32(img, e + 40) * fsize)
open(sys.argv[2], 'wb').write(img)
