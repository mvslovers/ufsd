# f1prep.py IMAGE COMMAND ARGS...
#
# What ufsd-utils cannot do to a disk of format 1, done in place on the image,
# to make a source for UFSMIGR with several owners, a second name for a file
# and times of both kinds:
#
#   own    PATH OWNER GROUP       set the owner and group names of an inode
#   link   PATH DIR NAME          a second name NAME in directory DIR for the
#                                 file PATH, and its link count up by one
#   time   PATH C M A             the three times; each is SEC.USEC (the first
#                                 form of UFSTIMEV) or MS:MILLISECONDS (the
#                                 second)
#
# Paths are written in ASCII and looked up as the EBCDIC names the image holds.
import struct, sys

img = bytearray(open(sys.argv[1], 'rb').read())
bs = struct.unpack('>H', img[4:6])[0]


def u32(o): return struct.unpack('>I', img[o:o + 4])[0]
def p32(o, v): img[o:o + 4] = struct.pack('>I', v)


def inode_off(ino): return 2 * bs + (ino - 1) * 128


def blocks(ino):
    o = inode_off(ino)
    size = u32(o + 4)
    n = bs // 4
    out = []
    for lbn in range((size + bs - 1) // bs):
        if lbn < 16:
            out.append(u32(o + 0x34 + 4 * lbn))
        elif lbn < 16 + n:
            ind = u32(o + 0x34 + 64)
            out.append(u32(ind * bs + 4 * (lbn - 16)) if ind else 0)
        else:
            k = lbn - 16 - n
            l2 = u32(o + 0x34 + 68)
            l1 = u32(l2 * bs + 4 * (k // n)) if l2 else 0
            out.append(u32(l1 * bs + 4 * (k % n)) if l1 else 0)
    return out


def lookup(path):
    ino = 2
    for part in [p for p in path.split('/') if p]:
        want = part.encode('cp037')
        found = 0
        for b in blocks(ino):
            for i in range(bs // 64):
                e = b * bs + 64 * i
                if u32(e) and bytes(img[e + 4:e + 64]).split(b'\0')[0] == want:
                    found = u32(e)
                    break
            if found:
                break
        if not found:
            sys.exit('f1prep: %s: not found' % path)
        ino = found
    return ino


def field(o, off, text, size):
    img[o + off:o + off + size] = text.encode('cp037').ljust(size, b'\0')[:size]


def tv(spec):
    if spec.startswith('MS:'):
        ms = int(spec[3:])
        return ms >> 32, ms & 0xFFFFFFFF
    sec, usec = spec.split('.')
    return int(sec), int(usec)


cmd = sys.argv[2]
if cmd == 'own':
    o = inode_off(lookup(sys.argv[3]))
    field(o, 0x20, sys.argv[4], 8)
    img[o + 0x28] = 0
    field(o, 0x29, sys.argv[5], 8)
    img[o + 0x31] = 0
elif cmd == 'link':
    ino = lookup(sys.argv[3])
    d = lookup(sys.argv[4])
    name = sys.argv[5].encode('cp037')
    done = False
    for b in blocks(d):
        for i in range(bs // 64):
            e = b * bs + 64 * i
            if u32(e) == 0:
                p32(e, ino)
                img[e + 4:e + 64] = name.ljust(60, b'\0')
                done = True
                break
        if done:
            break
    if not done:
        sys.exit('f1prep: the directory has no free entry')
    o = inode_off(ino)
    img[o + 2:o + 4] = struct.pack('>H', struct.unpack('>H', img[o + 2:o + 4])[0] + 1)
elif cmd == 'time':
    o = inode_off(lookup(sys.argv[3]))
    for k, spec in enumerate(sys.argv[4:7]):
        w0, w1 = tv(spec)
        p32(o + 8 + 8 * k, w0)
        p32(o + 12 + 8 * k, w1)
else:
    sys.exit('f1prep: unknown command %s' % cmd)
open(sys.argv[1], 'wb').write(img)
