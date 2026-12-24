# f1cmp.py OLD.img NEW.img PASSWD GROUP [--nobody]
#
# Compares a disk of format 1 (UFSD 1.x) with the format 2 disk UFSMIGR made
# from it, both downloaded byte for byte.  The two are read here, with a reader
# of each format that shares nothing with UFSMIGR: the tree, and for each
# object
#
#   the type and the permission bits, the size, the content (sha-256), the
#   target of a symbolic link, the three times (seconds and microseconds; a
#   time after 2038 is the last second format 2 holds), the code page, the
#   owner and the group as numbers through the passwd and group files (the
#   rules of ufsd-utils convert), the link count (the names it has), and which
#   names are one inode.
#
# The new disk may hold nothing else than /etc with passwd and group, which
# UFSFMT writes (and what the old disk had in /etc).  The names of both disks
# are the bytes the disk holds, EBCDIC on MVS; "." and ".." are told apart in
# either coding.  Prints what differs; exit 0 when nothing does, 1 when
# something does, 2 when a disk cannot be read.
import hashlib, struct, sys

TIME_MAX = 0x7FFFFFFF


def u16(b, o): return struct.unpack('>H', b[o:o + 2])[0]
def u32(b, o): return struct.unpack('>I', b[o:o + 4])[0]
def s32(b, o): return struct.unpack('>i', b[o:o + 4])[0]


def is_dots(name):
    return name in (b'.', b'..', '.'.encode('cp037'), '..'.encode('cp037'))


# ---------------------------------------------------------------- format 1
class F1:
    def __init__(self, img, bs):
        self.img, self.bs = img, bs
        assert u16(img, 0) == 2 and u16(img, 0) + u16(img, 2) == 0xFFFF, 'not format 1'
        self.dstart, self.vsize = u32(img, bs), u32(img, bs + 4)
        self.ipb = u32(img, bs + 0x1F0)
        assert self.ipb * 128 == bs and u32(img, bs + 0x1F8) == 2

    def rec(self, n): return self.img[n * self.bs:(n + 1) * self.bs]

    def inode(self, ino):
        o = 2 * self.bs + (ino - 1) * 128
        b = self.img[o:o + 128]

        def tv(p):
            w0, w1 = u32(b, p), u32(b, p + 4)
            if w1 < 1000000:
                return w0, w1
            ms = (w0 << 32) | w1
            return ms // 1000, (ms % 1000) * 1000
        return dict(mode=u16(b, 0), nlink=u16(b, 2), size=u32(b, 4),
                    t=(tv(8), tv(0x10), tv(0x18)),
                    owner=b[0x20:0x29].split(b'\0')[0].decode('cp037'),
                    group=b[0x29:0x32].split(b'\0')[0].decode('cp037'),
                    cp=u16(b, 0x32), addr=[u32(b, 0x34 + 4 * i) for i in range(19)])

    def blocks(self, di):
        n = self.bs // 4
        nblk = (di['size'] + self.bs - 1) // self.bs
        a = di['addr']
        for lbn in range(nblk):
            if lbn < 16:
                yield a[lbn]
            elif lbn < 16 + n:
                yield u32(self.rec(a[16]), 4 * (lbn - 16)) if a[16] else 0
            else:
                k = lbn - 16 - n
                l2 = a[17]
                l1 = u32(self.rec(l2), 4 * (k // n)) if l2 else 0
                yield u32(self.rec(l1), 4 * (k % n)) if l1 else 0

    def data(self, di):
        out = bytearray()
        for p in self.blocks(di):
            out += self.rec(p) if p else bytes(self.bs)
        return bytes(out[:di['size']])

    def entries(self, di):
        for p in self.blocks(di):
            if not p:
                continue
            blk = self.rec(p)
            for i in range(self.bs // 64):
                ino = u32(blk, 64 * i)
                if ino:
                    yield blk[64 * i + 4:64 * i + 64].split(b'\0')[0], ino


# ---------------------------------------------------------------- format 2
class F2:
    def __init__(self, img):
        self.img = img
        sb = 8192
        assert u32(img, sb + 1372) == 0x00011954, 'not UFS1'
        self.sb = sb
        self.fsize, self.frag = u32(img, sb + 52), u32(img, sb + 56)
        self.bsize = u32(img, sb + 48)
        self.ipg, self.fpg, self.iblkno = u32(img, sb + 184), u32(img, sb + 188), u32(img, sb + 16)
        self.cgoffset, self.cgmask = u32(img, sb + 24), u32(img, sb + 28)
        self.inopb = self.bsize // 128

    def cgbase(self, c): return self.fpg * c + self.cgoffset * (c & ~self.cgmask & 0xFFFFFFFF)

    def inode(self, ino):
        c = ino // self.ipg
        frag = self.cgbase(c) + self.iblkno + ((ino % self.ipg) // self.inopb) * self.frag
        o = frag * self.fsize + ((ino % self.ipg) % self.inopb) * 128
        b = self.img[o:o + 128]
        assert u32(b, 8) == 0
        return dict(mode=u16(b, 0), nlink=u16(b, 2), size=u32(b, 12),
                    t=tuple((s32(b, p), u32(b, p + 4) // 1000) for p in (32, 24, 16)),
                    uid=u32(b, 112), gid=u32(b, 116), cp=u32(b, 120),
                    db=[u32(b, 40 + 4 * i) for i in range(12)],
                    ib=[u32(b, 88 + 4 * i) for i in range(3)], raw=b)

    def frag_bytes(self, frag, n): return self.img[frag * self.fsize:frag * self.fsize + n]

    def ptr(self, frag, i): return u32(self.img, frag * self.fsize + 4 * i)

    def data(self, di):
        n = self.bsize // 4
        size = di['size']
        nblk = (size + self.bsize - 1) // self.bsize
        out = bytearray()
        for lbn in range(nblk):
            if lbn < 12:
                p = di['db'][lbn]
            elif lbn < 12 + n:
                p = self.ptr(di['ib'][0], lbn - 12) if di['ib'][0] else 0
            else:
                k = lbn - 12 - n
                l1 = self.ptr(di['ib'][1], k // n) if di['ib'][1] else 0
                p = self.ptr(l1, k % n) if l1 else 0
            want = min(self.bsize, size - lbn * self.bsize)
            out += self.frag_bytes(p, want) if p else bytes(want)
        return bytes(out)

    def link(self, di):
        if di['size'] < 60:
            return di['raw'][40:40 + di['size']]
        return self.data(di)

    def entries(self, di):
        data = self.data(di) if di['size'] > 0 else b''
        off = 0
        while off + 8 <= len(data):
            ino, reclen, namlen = u32(data, off), u16(data, off + 4), data[off + 7]
            if reclen < 8:
                break
            if ino:
                yield data[off + 8:off + 8 + namlen], ino
            off += reclen


# ---------------------------------------------------------------- names
def parse_ids(passwd, group):
    users, groups = {}, {}
    for line in open(passwd, errors='replace'):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        f = line.split(':')
        users.setdefault(f[0].upper(), (int(f[2]), int(f[3])))
    for line in open(group, errors='replace'):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        f = line.split(':')
        groups.setdefault(f[0].upper(), int(f[2]))
    return users, groups


def main():
    old_path, new_path, pw, gr = sys.argv[1:5]
    nobody = '--nobody' in sys.argv
    users, groups = parse_ids(pw, gr)
    old = open(old_path, 'rb').read()
    new = open(new_path, 'rb').read()
    bs = u16(old, 4)
    try:
        f1 = F1(old, bs)
        f2 = F2(new)
    except AssertionError as e:
        print('cannot read: %s' % e)
        return 2

    def uid(name):
        if not name: return 0
        if name.upper() in users: return users[name.upper()][0]
        return 65534 if nobody else None

    def gid(name):
        if not name: return 0
        if name.upper() in groups: return groups[name.upper()]
        if name.upper() in users: return users[name.upper()][1]
        return 65534 if nobody else None

    def walk1(ino, di, path, out, inos):
        out[path] = (ino, di)
        inos.setdefault(ino, []).append(path)
        if di['mode'] & 0xF000 == 0x4000 and len(inos[ino]) == 1:
            for name, e in f1.entries(di):
                if is_dots(name):
                    continue
                walk1(e, f1.inode(e), path + b'/' + name, out, inos)

    def walk2(ino, di, path, out, inos):
        out[path] = (ino, di)
        inos.setdefault(ino, []).append(path)
        if di['mode'] & 0xF000 == 0x4000:
            for name, e in f2.entries(di):
                if is_dots(name):
                    continue
                walk2(e, f2.inode(e), path + b'/' + name, out, inos)

    src, sinos, dst, dinos = {}, {}, {}, {}
    walk1(2, f1.inode(2), b'', src, sinos)
    walk2(2, f2.inode(2), b'', dst, dinos)

    # what UFSFMT writes: the keys of the walk are "/" and then the names as
    # the disk holds them
    ebc = lambda s: s.encode('cp037')
    ufsfmt = {b'/' + ebc('etc'), b'/' + ebc('etc') + b'/' + ebc('passwd'),
              b'/' + ebc('etc') + b'/' + ebc('group')}
    bad = 0
    subdirs = {}
    for q, (_, x) in src.items():
        if q and x['mode'] & 0xF000 == 0x4000 and sinos[_][0] == q:
            parent = q.rsplit(b'/', 1)[0]
            subdirs[parent] = subdirs.get(parent, 0) + 1

    def say(path, what):
        nonlocal bad
        print('%s: %s' % (path.decode('cp037', errors='replace') or '/', what))
        bad += 1

    for path, (ino, di) in src.items():
        d = dst.get(path)
        if d is None:
            say(path, 'is missing in the new disk')
            continue
        dino, dd = d
        smode, dmode = di['mode'], dd['mode']
        if smode != dmode:
            say(path, 'mode %04x, new %04x' % (smode, dmode))
        t = smode & 0xF000
        if t == 0x8000:
            if di['size'] != dd['size']:
                say(path, 'size %d, new %d' % (di['size'], dd['size']))
            elif hashlib.sha256(f1.data(di)).digest() != hashlib.sha256(f2.data(dd)).digest():
                say(path, 'the content differs')
        elif t == 0xA000:
            if f1.data(di) != f2.link(dd):
                say(path, 'the target of the link differs')
        u, g = uid(di['owner']), gid(di['group'])
        if u is None or g is None:
            say(path, 'owner %r or group %r has no id in the files' % (di['owner'], di['group']))
        else:
            if dd['uid'] != u: say(path, 'uid %d, new %d' % (u, dd['uid']))
            if dd['gid'] != g: say(path, 'gid %d, new %d' % (g, dd['gid']))
        for k, nm in enumerate(('ctime', 'mtime', 'atime')):
            s, us = di['t'][k]
            if s > TIME_MAX:
                s = TIME_MAX
            if (s, us) != dd['t'][k]:
                say(path, '%s %s, new %s' % (nm, (s, us), dd['t'][k]))
        if di['cp'] != dd['cp']:
            say(path, 'code page %d, new %d' % (di['cp'], dd['cp']))
        if t == 0x4000:
            want = 2 + subdirs.get(path, 0)
            # the root of the new disk holds the /etc of UFSFMT too
            if path == b'' and b'/' + ebc('etc') not in src and b'/' + ebc('etc') in dst:
                want += 1
        else:
            want = len(sinos[ino])
        if dd['nlink'] != want:
            say(path, 'link count %d, expected %d' % (dd['nlink'], want))
        if t != 0x4000 and sorted(dinos[dino]) != sorted(sinos[ino]):
            say(path, 'its other names differ: %s' % [p.decode('cp037') for p in dinos[dino]])

    for path in dst:
        if path not in src and path not in ufsfmt:
            say(path, 'is in the new disk and not in the old one')

    n = len(src)
    print('f1cmp: %d objects compared, %d differences' % (n, bad))
    return 1 if bad else 0


sys.exit(main())
