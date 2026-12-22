#!/usr/bin/env python3
"""Storage per mounted filesystem, from the geometry ffsgeom printed and the
structure sizes cc370 reported (raw/structsizes.txt).

  fixed      = sizeof(struct ffs) + bsize (indirect-block buffer)
  per slot   = fs_cgsize + sizeof(struct ffs_slot)     (one cached group)
  summaries  = fs_cssize                               (16 bytes per group,
                                                        rounded to a fragment)
  mount(n)   = fixed + summaries + n * per slot        (n cached groups)
  all cached = mount(ncg)

Usage: memsize.py RAWDIR GEOM.tsv
"""
import sys
import csv

raw, geom = sys.argv[1], sys.argv[2]
sz = {}
for ln in open(raw + "/structsizes.txt"):
    k, v = ln.split()
    sz[k] = int(v)
FFS, SLOT, FS, CG, DINO = sz["szffs"], sz["szslot"], sz["szfs"], sz["szcg"], sz["szdino"]
UFSD_DISK = 724     # struct ufsd_disk of format 1 (cc370 sizeof, see RESULT.md)

rows = list(csv.DictReader(open(geom), delimiter="\t"))


def mem(r, n):
    return FFS + int(r["bsize"]) + int(r["cssize"]) + n * (int(r["cgsize"]) + SLOT)


def mb(b):
    return b / 1048576.0


print("structure sizes under cc370: struct fs %d, struct cg %d (header 168), "
      "struct dinode %d, struct csum 16, struct ffs %d, struct ffs_slot %d"
      % (FS, CG, DINO, FFS, SLOT))
print()
print("### Storage per mount, by device and layout\n")
print("| device | MB | layout | groups | group block | fixed | summaries | "
      "1 slot | 4 slots | all cached | all cached per MB |")
print("|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|")
for r in rows:
    if r["cfg"].startswith("ERR") or "cgsize" not in r or not r.get("cgsize"):
        continue
    ncg = int(r["ncg"])
    fixed = FFS + int(r["bsize"])
    allc = mem(r, ncg)
    size_mb = int(r["size"]) * int(r["fsize"]) / 1048576.0
    print("| %s | %.0f | %s | %d | %s | %d | %s | %d | %d | %d | %.0f B |" % (
        r["device"], size_mb, r["cfg"], ncg, r["cgsize"], fixed, r["cssize"],
        mem(r, 1), mem(r, min(4, ncg)), allc, allc / size_mb))
print()
print("### Space the layout takes (inodes, group copies, summaries)\n")
print("| device | layout | fs frags | data frags | data share | inodes | bytes/inode |")
print("|---|---|---:|---:|---:|---:|---:|")
for r in rows:
    if not r.get("cgsize"):
        continue
    size, dsize = int(r["size"]), int(r["dsize"])
    inodes = int(r["ncg"]) * int(r["ipg"])
    print("| %s | %s | %d | %d | %.2f%% | %d | %.0f |" % (
        r["device"], r["cfg"], size, dsize, 100.0 * dsize / size, inodes,
        size * int(r["fsize"]) / inodes))

print()
print("### Largest filesystem whose groups can ALL stay cached, by budget per mount\n")
print("(fixed + summaries + one buffer per group; the budget is the storage "
      "the allocator may take for one mount)\n")
print("| layout | group | 32 KB | 64 KB | 128 KB | 256 KB |")
print("|---|---:|---:|---:|---:|---:|")
seen = set()
for r in rows:
    if r["device"] != "3380" or not r.get("cgsize"):
        continue
    ncg = int(r["ncg"])
    gmb = int(r["fpg"]) * int(r["fsize"]) / 1048576.0
    a = FFS + int(r["bsize"])
    per = int(r["cgsize"]) + SLOT + 16
    cells = []
    for kb in (32, 64, 128, 256):
        n = (kb * 1024 - a) // per
        cells.append("%d MB (%d groups)" % (n * gmb, n) if n > 0 else "none")
    print("| %s | %.0f MB | %s |" % (r["cfg"], gmb, " | ".join(cells)))
print()
print("### 64 mounts of the same device, storage for the allocator only\n")
print("| device | layout | 1 slot | 4 slots | all groups cached |")
print("|---|---|---:|---:|---:|")
for r in rows:
    if not r.get("cgsize") or r["cfg"] not in ("4K/1K 16MB nbpi4096",):
        continue
    ncg = int(r["ncg"])
    print("| %s | %s | %.2f MB | %.2f MB | %.2f MB |" % (
        r["device"], r["cfg"], 64 * mem(r, 1) / 1048576.0,
        64 * mem(r, min(4, ncg)) / 1048576.0, 64 * mem(r, ncg) / 1048576.0))
print()
print("format 1 for comparison: struct ufsd_disk is %d bytes per mount "
      "(cc370 sizeof), one superblock, no group data; its free list is read "
      "from the disk block by block." % UFSD_DISK)
