#!/usr/bin/env python3
"""Space a file tree would take on UFS1 for several block/fragment sizes, and
on format 1 (4096-byte blocks, no fragments).  Used to compare fragment sizes
on real file populations, not on a made-up distribution.

Rules (4.4BSD, UFS1):
  * a file of at most 12 blocks keeps its last block as a run of fragments,
    rounded up to a whole fragment; a larger file has only whole blocks;
  * blocks past the 12 direct ones need indirect blocks (1 + 1/nindir ...);
  * a directory is its entries (8 bytes + name + NUL rounded to 4), plus "."
    and "..", in 512-byte chunks; it is allocated like a file;
  * fast symbolic links (target <= 60 bytes) take no block; longer ones take
    their target like a file;
  * the inode (128 bytes) is not counted here: it does not depend on the
    fragment size.

Usage: waste.py DIR [DIR...]    (symbolic links are not followed)
"""
import os
import sys


def nindir(b):
    return b // 4


def alloc_ufs1(size, bsize, fsize):
    if size == 0:
        return 0
    nb = -(-size // bsize)                       # data blocks incl. the last
    if size <= 12 * bsize:
        full, tail = divmod(size, bsize)
        data = full * bsize + (-(-tail // fsize) * fsize if tail else 0)
        return data
    data = nb * bsize
    n = nindir(bsize)
    rest = nb - 12
    ind = 0
    if rest > 0:
        ind += 1                                  # single indirect
        rest -= n
    if rest > 0:
        ind += 1 + -(-rest // n) if rest <= n * n else 1 + n   # double
        rest -= n * n
    if rest > 0:
        ind += 1 + -(-rest // (n * n)) + -(-rest // n)         # triple
    return data + ind * bsize


def alloc_fmt1(size, bsize=4096):
    """format 1: 16 direct blocks (here: 16), single indirect, no fragments"""
    if size == 0:
        return 0
    nb = -(-size // bsize)
    ind = 0
    if nb > 16:
        ind = 1 + (nb - 16 - 1) // (bsize // 4) if nb - 16 > bsize // 4 else 1
    return nb * bsize + ind * bsize


def dir_fmt1(names):
    """format 1 entries are 64 bytes; "." and ".." included"""
    return -(-(len(names) + 2) * 64 // 4096) * 4096


def dir_bytes(names):
    b = 12 + 12                                    # . and ..
    for n in names:
        b += 8 + ((len(n.encode()) + 1 + 3) // 4) * 4
    return -(-b // 512) * 512


layouts = [("4K/512", 4096, 512), ("4K/1K", 4096, 1024), ("4K/2K", 4096, 2048),
           ("4K/4K", 4096, 4096), ("8K/1K", 8192, 1024), ("8K/2K", 8192, 2048),
           ("8K/8K", 8192, 8192)]
SKIP = {".git", "build", "dist", "node_modules", ".mbt", "__pycache__"}

for root in sys.argv[1:]:
    files = []
    dirs = []
    dirs1 = []
    syml = 0
    for dp, dn, fn in os.walk(root, followlinks=False):
        dn[:] = [d for d in dn if d not in SKIP and not os.path.islink(os.path.join(dp, d))]
        dirs.append(dir_bytes(dn + fn))
        dirs1.append(dir_fmt1(dn + fn))
        for f in fn:
            p = os.path.join(dp, f)
            try:
                st = os.lstat(p)
            except OSError:
                continue
            if os.path.islink(p):
                try:
                    t = len(os.readlink(p))
                except OSError:
                    t = 0
                if t <= 60:
                    syml += 1
                    continue
                files.append(t)
            else:
                files.append(st.st_size)
    n = len(files)
    tot = sum(files)
    small = sum(1 for s in files if s <= 4096)
    print("\n#### %s\n" % os.path.basename(root.rstrip("/")))
    print("%d files (%d of them 4096 bytes or less), %d directories, %d fast "
          "symlinks, %d bytes of file data (mean %.0f, median %d)\n" % (
              n, small, len(dirs), syml, tot, tot / max(n, 1),
              sorted(files)[n // 2] if n else 0))
    print("| layout | bytes allocated (files + directories) | over the data | "
          "vs format 1 |")
    print("|---|---:|---:|---:|")
    f1 = sum(alloc_fmt1(s) for s in files) + sum(dirs1)
    print("| format 1, 4096-byte blocks | %d | %.1f%% | 100.0%% |" % (
        f1, 100.0 * (f1 - tot) / tot))
    for name, b, fr in layouts:
        a = sum(alloc_ufs1(s, b, fr) for s in files) + \
            sum(alloc_ufs1(d, b, fr) for d in dirs)
        print("| UFS1 %s | %d | %.1f%% | %.1f%% |" % (
            name, a, 100.0 * (a - tot) / tot, 100.0 * a / f1))
