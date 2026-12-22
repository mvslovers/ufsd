#!/usr/bin/env python3
"""Which cylinder groups does an image really use? Reads a big-endian UFS1 image
(4096/1024) on its own, without the allocator: for every inode in use the groups
of its direct, indirect and data blocks.

usage: python3 -I groupspan.py IMAGE
"""
import struct, sys

FSIZE, BSIZE, NDADDR = 1024, 4096, 12


def main():
    img = open(sys.argv[1], 'rb').read()
    sb = 8192
    ncg, ipg, fpg, iblkno = (struct.unpack('>I', img[sb + o:sb + o + 4])[0] for o in (44, 184, 188, 16))
    nindir = BSIZE // 4

    def ptrs(frag):
        o = frag * FSIZE
        return struct.unpack('>%dI' % nindir, img[o:o + BSIZE])

    def tree(frag, level, out):
        out.append(frag)
        if level == 1:
            out.extend(p for p in ptrs(frag) if p)
        else:
            for p in ptrs(frag):
                if p:
                    tree(p, level - 1, out)

    per_group = [0] * ncg           # inodes in use per group
    data_in = [0] * ncg             # fragments in use per group (all files)
    span = {}
    for ino in range(ncg * ipg):
        cg = ino // ipg
        o = cg * fpg * FSIZE + iblkno * FSIZE + (ino % ipg) * 128
        mode = struct.unpack('>H', img[o:o + 2])[0]
        if mode == 0:
            continue
        per_group[cg] += 1
        size = struct.unpack('>I', img[o + 12:o + 16])[0]
        if (mode & 0o170000) == 0o120000 and struct.unpack('>I', img[o + 104:o + 108])[0] == 0:
            continue                # fast symbolic link: no blocks
        db = struct.unpack('>12I', img[o + 40:o + 88])
        ib = struct.unpack('>3I', img[o + 88:o + 100])
        blocks = [b for b in db if b]
        for lvl, b in enumerate(ib, 1):
            if b:
                tree(b, lvl, blocks)
        groups = {b // fpg for b in blocks}
        for b in blocks:
            data_in[b // fpg] += 1
        span[ino] = groups
    multi = [i for i, g in span.items() if len(g) > 1]
    print('groups: %d, fragments per group: %d, inodes per group: %d' % (ncg, fpg, ipg))
    print('inodes in use per group: %s' % per_group)
    print('files with blocks in more than one group: %d of %d with blocks' % (len(multi), len(span)))
    if multi:
        big = max(multi, key=lambda i: len(span[i]))
        print('most groups under one file: %d (inode %d, groups %s)' % (len(span[big]), big, sorted(span[big])))
    print('files with their blocks in a group other than their inode\'s: %d' % sum(
        1 for i, g in span.items() if g and i // ipg not in g))


main()
