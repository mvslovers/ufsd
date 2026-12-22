# Spike ufsd#209, question 3: UFS1 allocation code under cc370 — code size and storage per mount

Part 3 of 3 of the UFS1 spike (`internals/plan-2.0.md`, B.1). Question: built
with cc370 for MVS, how large is the allocation part of UFS1 (cylinder group
choice, block and fragment allocation and free, bitmap updates, inode
allocation), and how much storage in the 24-bit region does it need per
mounted filesystem? From that: defaults for fragment size and group size.

This is spike code. It is not linked into UFSD and not meant to be merged as
product code; it was written to be measured.

> **Update, ufsd#230 (step B1).** Letting this allocator write an image and
> giving it to `fsck_ffs` found six defects in `ffsmkfs.c` and `ffsbal.c`; they
> are fixed in these sources, and `ffstest.c` reserves the layout the BSD tools
> expect ([`../q4-allocator-check/RESULT.md`](../q4-allocator-check/RESULT.md),
> section 3). Everything below, and `raw/`, is as measured on the sources as
> merged in #218. What changed in the numbers: allocator code 16,984 bytes is
> now 17,224 (`ffsbal.o` 4,260 to 4,500), `ffsmkfs.o` 6,568 to 7,744, the stack
> frame of `ffs_balloc` 224 to 264 bytes (deepest chain 1,104 to 1,144); the
> structures and the storage per mount are unchanged; the suite runs 2,825,336
> checks and the small build 93,141, all passing.

## 1. Answer in short

* **Code**: 16,984 bytes (0x4258) of cc370 `-O1` text for the whole
  allocator: 10,056 for the allocation part proper, 4,260 for mapping a file
  block through the indirect levels and freeing a file, 2,668 for mount, group
  cache and sync. It has no static or global data (RENT/REUS is met without
  work), pulls in no libc member beyond `malloc`/`calloc`/`free`, and its
  deepest call chain takes 1,104 bytes of stack (8 frames, no recursion).
  Format 1's allocation module (`ufsd#sbl.o`) is 4,264 bytes for comparison.
* **Storage per mount** (cc370 structure sizes):
  `1416 + bsize + cssize + n × (cgsize + 12)` bytes with `n` cached groups.
  The **fixed minimum** is `1416 + bsize` = 5,512 bytes at 4096-byte blocks,
  plus one group buffer and the summary area: **9,620 bytes** with one cached
  group. **Per cylinder group of the filesystem** only 16 bytes (the summary
  record) are always resident; **per cached group** 3,084 bytes. Nothing else
  grows with the disk. Format 1 takes 724 bytes per mount.
* **Proposed defaults**: 4096-byte blocks, **1024-byte fragments**,
  **16 MB cylinder groups** (16,384 fragments) built from 1 MB pseudo
  cylinders. Calculation in sections 7 and 8.
* **24-bit storage becomes scarce** only if the groups of a filesystem are all
  kept in storage: 194 bytes per MB, so 64 KB per mount at about 300 MB (3350
  class) and 128 KB at about 640 MB (3380 class). With a bounded group cache
  the disk size does not matter at all up to the 32,767-track volume limit.
  The cost that matters at 64 mounts is the fixed part: 0.59 MB (one cached
  group per mount) to 1.15 MB (four) of a 4 MB region.
* **Correctness**: 2,825,103 host checks pass (ASan/UBSan), and the same
  allocator built by cc370 and run on MVS in a throwaway container prints
  byte-for-byte the output of the host build (44,573 checks).

## 2. What was built

All under `internals/spike-ufs1/q3-size/`.

| file | what |
|---|---|
| `ffs.h` | UFS1 structures as in 4.4BSD `fs.h` (superblock, cylinder group, 128-byte inode), geometry macros, the interface |
| `ffsalloc.c` | the allocation part: `ffs_alloc`, `ffs_realloccg`, `ffs_blkfree`, `ffs_valloc`, `ffs_vfree`, `ffs_blkpref`, `ffs_dirpref`, `ffs_hashalloc`, `ffs_alloccg`, `ffs_alloccgblk`, `ffs_fragextend`, `ffs_nodealloccg`, `ffs_mapsearch`, `ffs_fragacct` |
| `ffsbal.c` | `ffs_balloc` (direct blocks with fragment growth, single/double/triple indirect) and `ffs_free_all` (free a whole file, no recursion) |
| `ffscg.c` | mount, a small LRU cache of group buffers, sync |
| `ffsmkfs.c` | geometry and initial groups (what UFSFMT would need); measured separately |
| `ffstest.c` | host logic tests; `FFS_SMALL`/`FFS_TINY` builds the same checks for the MVS region |
| `ffsdrv.c`, `ffsfmtdrv.c`, `ffsbase.c`, `ffssize.c` | link drivers and the structure-size probe for the size measurement; never run |
| `build-cc370.sh`, `sizes.py` | build with cc370, read sizes from the assembler symbol table and the ld370 load map |
| `ffsgeom.c`, `ffslimits.c`, `memsize.py`, `waste.py` | geometry matrix, group-size limits, storage tables, space on real file trees |
| `mvs/mbt.toml` | scratch mbt project for the MVS control run |
| `raw/` | every raw result quoted below |

The allocator keeps the 4.4BSD semantics (free-fragment bitmap with 1 = free,
per-group and summary counters kept in step, `cg_frsum`, rotors, quadratic
rehash across groups, the `fs_optim` time/space switch). What is **left out**
and therefore not in any number below: cluster maps (`fs_contigsumsize` = 0),
quotas, credentials and the root bypass of `minfree`, rotational layout
(`fs_nrpos` = 1, `fs_rotdelay` = 0), soft updates, snapshots, truncate to a
non-zero length, byte order (fields are in host order here; the logic does not
depend on it, byte order is question 2).

`ffs_mapsearch` and `ffs_fragacct` do not use BSD's `fragtbl`/`scanc` lookup
tables; they test the bits of a block in a loop. That keeps constant tables
out of the module and is slower than the tables; the speed was not measured.

## 3. Checks

**Host** (`make test`, gcc, `-fsanitize=address,undefined`): a memory disk under
the allocator, random create / append / mkdir / delete / rewrite, plus fixed
scenarios: fill to ENOSPC, fragments (interleaved growth, in-place extension,
moves), 512-byte to 8 KB block sizes, sparse files through all three indirect
levels, inode exhaustion and directory spread, an I/O error at 58 different
positions, damaged group and superblock magic, double free refused.
After every few hundred operations and at the end an independent checker
syncs, mounts the image a second time and rebuilds from the inodes what every
fragment, inode and counter must be: bitmap against ownership (no fragment
owned twice, none free that is owned, none owned that is free), per-group and
summary counters, `cg_frsum`, per-cylinder totals, file contents against the
pattern written. Deleting everything must return every counter to its value
after `mkfs`.

* full suite: 2,825,103 checks, 0 failed, 689,197 file-data block checks
  (`raw/host-test.txt`); line coverage by gcov: `ffsalloc.c` 93.0%,
  `ffsbal.c` 89.5%, `ffsmkfs.c` 93.4%, `ffscg.c` 86.6%. Not reached: error
  returns behind a failing allocation of the helper structures, the
  `FS_OPTTIME` to `FS_OPTSPACE` switch (the reverse switch is reached by
  forcing `fs_optim`), and the second search loop of `ffs_blkpref`.
* the image after a run is **identical** with one, four or all groups cached
  (the cache size changes I/O, never the layout);
* the proposed layout (section 7) on devices of 3330-1 and 3350 size: random
  runs, fragments, inode exhaustion, fill to ENOSPC, all clean.

**MVS control** (cc370 build, `mbt test --mvs`, own throwaway MVS/CE
container, since `down`; no other stand touched): the `FFS_SMALL` + `FFS_TINY`
suite, 44,573 checks. Batch and TSO step both ended CC 0 (job
`MBTTEST` JOB00035: batch 30.97 s CPU, TSO 35.44 s). The lines of its output
(`raw/tiny-mvs.txt`) are **identical** to the host build's
(`raw/tiny-host.txt`, `diff` empty): the code cc370 generates does what the
host build does, including `unsigned` shifts, divisions and the structure
layout (sizes asserted equal to cc370's: `struct fs` 1380, `struct cg` 172,
`struct dinode` 128, `struct csum` 16). A first run in an earlier container
with a larger suite ended S322 (the job class's CPU limit; the build runs about
200 to 400 times slower than natively on the host), so the suite was cut down; that
job is not quoted.

## 4. Code size

cc370 1.6.3 (802dde1), libc370 2.29.2, flags of the ufsd project
(`-O1 -std=gnu99 -Wall -Wextra -Werror`), ld370 `--rent --reus`
(`raw/toolchain.txt`). A function's size is the distance between its prologue
label (from the `as370` symbol table) and the next one; it contains its
literal pool and page table. The last function runs to the end of the
section as ld370 laid it out; section totals equal the ld370 map's lengths
(`raw/*.map`, `raw/sizes.tsv`).

### ffsalloc.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `blkbits` | static | 184 | 88 |
| `runmask` | static | 212 | 88 |
| `ffs_fragacct` | public | 240 | 88 |
| `isblock` | static | 152 | 104 |
| `setblock` | static | 164 | 88 |
| `clrblock` | static | 180 | 88 |
| `count_blk` | static | 132 | 88 |
| `count_frag` | static | 136 | 88 |
| `count_cyl` | static | 216 | 88 |
| `ffs_mapsearch` | static | 584 | 120 |
| `ffs_alloccgblk` | static | 600 | 128 |
| `ffs_alloccg` | static | 960 | 128 |
| `ffs_fragextend` | static | 724 | 120 |
| `ffs_nodealloccg` | static | 624 | 120 |
| `ffs_hashalloc` | static | 384 | 112 |
| `ffs_alloc` | public | 540 | 128 |
| `ffs_blkfree` | public | 1112 | 120 |
| `ffs_realloccg` | public | 852 | 168 |
| `ffs_blkpref` | public | 952 | 136 |
| `ffs_dirpref` | public | 248 | 104 |
| `ffs_valloc` | public | 276 | 112 |
| `ffs_vfree` | public | 584 | 120 |
| **section total** | | **10056** | |

### ffsbal.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `blk_read` | static | 152 | 104 |
| `blk_write` | static | 152 | 104 |
| `blksize_of` | static | 176 | 88 |
| `grow_direct` | static | 432 | 136 |
| `ffs_balloc` | public | 2524 | 224 |
| `free_tree` | static | 476 | 144 |
| `ffs_free_all` | public | 348 | 112 |
| **section total** | | **4260** | |

### ffscg.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `ffs_mount` | public | 720 | 104 |
| `flush_slot` | static | 272 | 104 |
| `ffs_cgget` | public | 824 | 136 |
| `ffs_cgmod` | public | 176 | 88 |
| `ffs_sync` | public | 360 | 104 |
| `ffs_unmount` | public | 184 | 96 |
| `ffs_memsize` | public | 132 | 88 |
| **section total** | | **2668** | |

### ffsmkfs.o

| function | scope | bytes | stack frame |
|---|---|---:|---:|
| `ilog2` | static | 124 | 88 |
| `ispow2` | static | 108 | 88 |
| `cgbytes` | static | 136 | 88 |
| `initcg` | static | 1324 | 176 |
| `mk_fields` | static | 1292 | 176 |
| `mk_geometry` | static | 2584 | 352 |
| `mk_write` | static | 524 | 120 |
| `ffs_mkfs` | public | 476 | 96 |
| **section total** | | **6568** | |

### Grouped by task

| task | bytes |
|---|---:|
| Cylinder group choice | 1584 |
| Block and fragment allocation | 4260 |
| Free, bitmap and run helpers | 2728 |
| Inode allocation | 1484 |
| **allocation part (ffsalloc.o)** | **10056** |
| File block mapping and free (ffsbal.o) | 4260 |
| Mount, group cache, sync (ffscg.o) | 2668 |
| **allocator + mapping + cache** | **16984** |

### Deepest call chains (frames summed; calls through the I/O callbacks and into libc are not followed)

| entry | stack bytes | chain |
|---|---:|---|
| `ffs_alloc` | 704 | ffs_alloc > ffs_hashalloc > ffs_alloccg > ffs_alloccgblk > ffs_mapsearch > blkbits |
| `ffs_realloccg` | 744 | ffs_realloccg > ffs_hashalloc > ffs_alloccg > ffs_alloccgblk > ffs_mapsearch > blkbits |
| `ffs_blkfree` | 360 | ffs_blkfree > ffs_cgget > flush_slot |
| `ffs_valloc` | 584 | ffs_valloc > ffs_hashalloc > ffs_nodealloccg > ffs_cgget > flush_slot |
| `ffs_vfree` | 360 | ffs_vfree > ffs_cgget > flush_slot |
| `ffs_balloc` | 1104 | ffs_balloc > grow_direct > ffs_realloccg > ffs_hashalloc > ffs_alloccg > ffs_alloccgblk > ffs_mapsearch > blkbits |
| `ffs_free_all` | 616 | ffs_free_all > free_tree > ffs_blkfree > ffs_cgget > flush_slot |
| `ffs_mount` | 200 | ffs_mount > ffs_unmount > FREE |
| `ffs_sync` | 208 | ffs_sync > flush_slot |
| `ffs_mkfs` | 536 | ffs_mkfs > mk_geometry > cgbytes |

The sections hold code only. The maps list `PC` sections and nothing else, so
no writable static or global data exists; the allocator also has no `static`
local. It calls `malloc`, `calloc`, `free` (mount, unmount, mkfs); `memset` and
`memcpy` are inline `MVCL`/`MVC`, so no other libc member is linked.

Load module (driver + allocator + the C runtime and the three libc members,
`raw/FFSDRV.map`): length 0x7F00 = 32,512 bytes, module file 36,857 bytes.
The same runtime alone (`FFSBASE`): 0x3A98 = 15,000 bytes, file 18,321. The
difference in the map is 17,512 bytes: the allocator's 16,984 plus the driver
section (748) minus the baseline's (228), and alignment. Object decks (`raw/file-bytes.txt`):
`ffsalloc.o` 16,560, `ffsbal.o` 6,960, `ffscg.o` 4,640, `ffsmkfs.o` 10,320 bytes
(they carry ESD/RLD records and are not the memory size).
`ffsmkfs.o` linked with its driver: 0x5408 = 21,512 bytes.

The optimisation level changes the sections little (`raw/levels.txt`):

| object | -O0 | -O1 (project default) | -O2 | -Os |
|---|---:|---:|---:|---:|
| ffsalloc.o | 14728 | 10056 | 9980 | 9700 |
| ffsbal.o | 6392 | 4260 | 4236 | 4148 |
| ffscg.o | 3788 | 2668 | 2588 | 2540 |
| ffsmkfs.o | 9160 | 6568 | 6616 | 6408 |

For scale: UFSD's own module today is 0x25B40 = 154,432 bytes
(`raw/format1-map.txt`); the allocator would add 16,984 bytes, 11%.
Format 1's allocation module `ufsd#sbl.o` (superblock read/write, block and
inode pop/push, rebuild scan) is 4,264 bytes, `ufsd#ino.o` 740. The 12,720
extra bytes buy bitmaps, groups, fragments and indirect-block mapping that
format 1 does not have; a production allocator will be larger by what this
spike leaves out (list in section 2); no figure for that is claimed.

**Stack**: frames of 88 to 224 bytes; deepest chain `ffs_balloc` > `grow_direct` >
`ffs_realloccg` > `ffs_hashalloc` > `ffs_alloccg` > `ffs_alloccgblk` >
`ffs_mapsearch` > `blkbits` (or `runmask`, same frame) = 1,104 bytes. Nothing recurses (`free_tree`
walks the indirect tree with an explicit path). The I/O callbacks and libc
are not in that figure.

**One cc370 finding**: written as one function, `ffs_mkfs` (roughly 5 KB of
code) does not assemble: `ERROR: Addressability error - no active USING
covers the operand's section` on the literals after its first page. Splitting
it into four functions fixed it; the cause was not isolated. Reproduce with
`cc370 -O1 -std=gnu99 -DFFS_MONOLITH -c ffsmkfs.c`. A synthetic
function of 400 lines of plain arithmetic (about 5,700 lines of assembler,
several pages) did assemble, so size alone is not the trigger.

## 5. Storage per mounted filesystem

What a mount holds (`struct ffs`, `ffs_mount`):

| part | bytes (cc370) | depends on |
|---|---:|---|
| `struct ffs` with the in-core superblock (`struct fs` 1,380) | 1,416 | fixed |
| indirect-block buffer | `bsize` (4,096) | block size |
| summary array, one 16-byte `struct csum` per group, rounded up to a fragment | `fs_cssize` (1,024 up to 64 groups, 2,048 up to 128) | **number of groups** |
| group buffers, `nslots` of them: group block + 12-byte slot | `nslots` × (`fs_cgsize` + 12) | **cache size** and group block size |

```
mount(n)   = 1416 + bsize + cssize + n × (cgsize + 12)
fixed      = 1416 + bsize                         = 5,512 (4 KB blocks), 9,608 (8 KB)
cgsize     = fragment-round(168 + 6 × cpg + ceil(ipg/8) + ceil(fpg/8))  and  <= bsize
cssize     = fragment-round(16 × ncg)
```

(`cpg` is the number of pseudo cylinders of a group, 6 bytes each: a 4-byte
free-block count and a 2-byte rotational count per cylinder; `ipg`, `fpg` are
inodes and fragments per group. The heap's own header per allocation is not
included.)

* **Fixed minimum**: 5,512 bytes plus the smallest summary area (one fragment)
  plus one group buffer: **9,620 bytes** at 4096/1024 with 3,072-byte groups.
* **Per cylinder group** of the filesystem: **16 bytes**, always resident,
  that is 1 KB per 64 groups = per 1 GB at 16 MB groups.
* **Per cached group**: 3,084 bytes (3,072 + 12) at the proposed layout.
* The storage does not depend on the number of blocks or inodes directly, only
  on the number of groups, the number cached, and the group block size (which
  grows with the fragments and inodes one group holds).

Proposed layout (4096/1024, 16 MB groups, 1 MB cylinders, one inode per 8,192
bytes) on the devices that were common on MVS 3.8j. The geometry is what
`ffs_mkfs` laid out (`raw/geometry.tsv`); the device sizes are track capacity
(13,030 / 19,069 / 35,616 / 47,476 / 56,664 bytes, from `ufsdisk-spec.md` 2.4)
times tracks of the standard model, **raw device bytes, not the smaller
capacity of a BDAM data set**. The 3380-E and the last row are bigger than a
volume MVS 3.8j normally holds: its track address is a halfword and
MVS 3.8j has trouble with volumes of more than 32,767 tracks (J. Moseley,
"Modern DASD"); the last row is exactly that limit at 3390 track size.

| device | MB | groups | group block | summaries | 1 group cached | 4 groups cached | all groups cached |
|---|---:|---:|---:|---:|---:|---:|---:|
| 3330-1 | 95 | 6 | 3072 | 1024 | 9620 | 18872 | 25040 |
| 3330-11 | 190 | 12 | 3072 | 1024 | 9620 | 18872 | 43544 |
| 3350 | 302 | 19 | 3072 | 1024 | 9620 | 18872 | 65132 |
| 3375 | 390 | 25 | 3072 | 1024 | 9620 | 18872 | 83636 |
| 3380 | 601 | 38 | 3072 | 1024 | 9620 | 18872 | 123728 |
| 3380-E | 1202 | 76 | 3072 | 2048 | 10644 | 19896 | 241944 |
| 32767trk | 1770 | 111 | 3072 | 2048 | 10644 | 19896 | 349884 |

(All numbers in bytes; MB are of the filesystem after rounding down to whole
pseudo cylinders.) `raw/memsize.md` has the same for 13 layouts on 7 devices.

For 64 mounts of 3380-class volumes (`raw/memsize.md`): 0.59 MB with one cached
group each, 1.15 MB with four, 7.55 MB with every group cached. The default
JCL asks for `REGION=4M`. Format 1 would take 64 × 724 = 46 KB.

## 6. Group cache and I/O

Same 6,000 random operations (`seed 13`, a 32 MB disk in eight 4 MB groups
with 32 KB cylinders, group block 2,048 bytes), only the number of cached
groups differs; group-block transfers counted at the I/O callback, writes only
on eviction (sync not counted):

| cached groups | group reads | group writes | storage for the buffers |
|---:|---:|---:|---:|
| 1 | 7,239 | 7,142 | 2,060 |
| 2 | 4,140 | 4,119 | 4,120 |
| 4 | 1,574 | 1,546 | 8,240 |
| 8 (all) | 8 | 0 | 16,480 |

The workload places files in random directories on purpose, so it is the bad
case for a small cache; a real tree is more local. The point is the shape: one
group buffer costs 2 to 3 KB and the transfers fall by a factor of 4.6 from one
to four, and nearly vanish when the whole disk fits. Whether UFSD writes a
modified group at once or lazily is the caller's decision (`ffs_cgmod` only
marks it; UFS1 without soft updates needs `fsck_ffs` after a crash either
way).

A **pool of group buffers shared by all mounts**, keyed by (mount, group),
would take the buffer part out of the per-mount figure: per mount only 1,416
(+ 4,096 indirect buffer if it is not shared as well) + summaries remain,
2,440 bytes without the indirect buffer, 64 mounts = 156 KB, and the pool is
sized once (16 buffers = 49 KB). This was **not built or measured**; it follows
from the formula above.

## 7. Fragment size and group size

### Fragment size: 1024 (with 4096-byte blocks)

Space allocated for real file trees, computed by `waste.py` with the 4.4BSD
rules (a file of at most 12 blocks keeps its last block as fragments, rounded
up; larger files use whole blocks; indirect blocks counted; directories as
512-byte chunks; format 1 as 4096-byte blocks, 64-byte directory entries). The
trees: the source of three UFSD-ecosystem projects, the cc370 sysroot, the
knowledge base. Bytes allocated, in brackets the excess over the file data:

| tree | files | median size | data bytes | format 1 | UFS1 4K/512 | UFS1 4K/1K | UFS1 4K/2K | UFS1 4K/4K | UFS1 8K/1K |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ufsd | 247 | 2380 | 1883538 | 2768896 (+47.0%) | 1995776 (+6.0%) | 2094080 (+11.2%) | 2320384 (+23.2%) | 2781184 (+47.7%) | 2076672 (+10.3%) |
| httpd | 513 | 1001 | 2385958 | 4050944 (+69.8%) | 2600448 (+9.0%) | 2762752 (+15.8%) | 3184640 (+33.5%) | 4075520 (+70.8%) | 2725888 (+14.2%) |
| mvsmf | 469 | 1575 | 3111728 | 4595712 (+47.7%) | 3332096 (+7.1%) | 3481600 (+11.9%) | 3844096 (+23.5%) | 4620288 (+48.5%) | 3449856 (+10.9%) |
| cc370 | 1200 | 6318 | 21104361 | 24145920 (+14.4%) | 22007296 (+4.3%) | 22333440 (+5.8%) | 22986752 (+8.9%) | 24256512 (+14.9%) | 22193152 (+5.2%) |
| knowledge | 226 | 4275 | 1228770 | 1826816 (+48.7%) | 1326592 (+8.0%) | 1379328 (+12.3%) | 1495040 (+21.7%) | 1830912 (+49.0%) | 1368064 (+11.3%) |

* On source-sized files (median 1 to 4 KB) **1024-byte fragments allocate
  24 to 32% less than format 1**; 512-byte fragments allocate another 4 to 7
  points less (points of the excess over the data shown in brackets),
  2048-byte fragments give back 9 to 18 points of the win, and
  4096-byte (no fragments) is format 1 again. A tree of larger files (the
  sysroot, median 6 KB) gains 7% with 1024-byte fragments and little more from
  any other size.
* **512** shrinks the group a block can hold: at one inode per 4 KB the
  largest group is 13 MB, against 23 MB with 1024-byte fragments
  (`raw/group-limits.txt`); the table uses 12 MB. A 3380 then has 51 groups
  instead of 38, and storing every group costs 374 bytes per MB instead of 216
  (`raw/memsize.md`). It doubles the fragments, hence
  the BDAM records if a record is a fragment (question 1), and 512-byte
  records waste most of a track on CKD gaps (question 1 measures it). On the
  source trees it saves another 4 to 7 points, on the sysroot 1.5.
* **2048** is the next cheapest in storage, but gives back most of the win.
* **8 KB blocks** do not pay on these trees (`8K/1K` is 1 to 2 points better
  than `4K/1K`) and cost 4 KB more fixed storage and a larger group buffer.

So **1024-byte fragments, four per 4096-byte block**. This holds only if
question 1 does not rule fragments out; with one record per block (read,
change, write) the answer to "which fragment size" is "4096", which is format 1's
space use with UFS1's other gains.

### Group size: 16 MB (16,384 fragments), made of 1 MB pseudo cylinders

A group's bookkeeping must fit in one block (`cgsize <= bsize`): 168 bytes
header + 6 per pseudo cylinder + one bit per inode + one bit per fragment. At
4096/1024 and one inode per 4 KB the largest group is 23 MB (4,096 bytes);
the 16 MB proposal needs 3,072, and a 16 MB group still fits one block down to
one inode per 2,048 bytes (4,096 bytes), where a 24 MB group does not
(`raw/group-limits.txt`, `ffslimits.c`). The table shows what the neighbours cost on
a 3350 and a 3380 (storage in bytes: 1 cached group / all groups cached):

| layout | group | group block | 3350: groups / 1 slot / all | 3380: groups / 1 slot / all | data share |
|---|---:|---:|---:|---:|---:|
| 4K/1K 16MB nbpi8192 | 16 MB | 3072 | 19 / 9620 / 65132 | 38 / 9620 / 123728 | 98.3% |
| 4K/1K 16MB nbpi4096 | 16 MB | 3072 | 19 / 9620 / 65132 | 38 / 9620 / 123728 | 96.8% |
| 4K/1K 24MB nbpi4096 | 23 MB | 4096 | 14 / 10644 / 64048 | 27 / 10644 / 117452 | 96.7% |
| 4K/1K 8MB nbpi4096 | 8 MB | 2048 | 38 / 8596 / 84816 | 76 / 9620 / 164120 | 96.7% |
| 4K/1K 32KB-cyl nbpi4096 | 11 MB | 4096 | 28 / 10644 / 121560 | 54 / 10644 / 228368 | 96.8% |
| 4K/512 12MB nbpi4096 | 12 MB | 4096 | 26 / 10132 / 112832 | 51 / 10644 / 216044 | 96.7% |
| 4K/512 8MB nbpi4096 | 8 MB | 2560 | 38 / 9108 / 104272 | 76 / 9620 / 202520 | 96.7% |
| 4K/2K 32MB nbpi4096 | 32 MB | 4096 | 10 / 11668 / 48640 | 19 / 11668 / 85612 | 96.8% |
| 4K/4K 32MB nbpi4096 | 32 MB | 4096 | 10 / 13716 / 50688 | 19 / 13716 / 87660 | 96.8% |
| 8K/1K 48MB nbpi4096 | 48 MB | 8192 | 7 / 18836 / 68060 | 13 / 18836 / 117284 | 96.7% |
| 8K/2K 32MB nbpi4096 | 32 MB | 4096 | 10 / 15764 / 52736 | 19 / 15764 / 89708 | 96.8% |

* **16 MB over 8 MB**: half the groups, and storing every group costs 216
  instead of 281 bytes per MB of the filesystem on the 3350 (all-cached total
  over the size, fixed part included); the fixed part is the same.
  **16 MB over 24 MB**: the 24 MB group uses the whole 4,096-byte block, so
  there is no room to raise the inode density, and storing every group costs
  about the same (212 bytes per MB on the 3350) because the buffer is bigger;
  it only gives 27 groups instead of 38 on a 3380.
* **1 MB cylinders over 32 KB (what `makefs` writes)**: with 32 KB cylinders a
  group has 356 of them and 2,136 of its 4,096 bytes are cylinder counters
  that `fs_nrpos` = 1 never uses; the group is then 11 MB and storing every
  group costs 401 bytes per MB instead of 216. The cylinder is a geometry the
  filesystem makes up on BDAM, so UFSFMT should pick it. **Open**: whether
  `fsck_ffs` and `makefs`-written images agree with a 1 MB cylinder is
  question 2's to check; UFSD itself reads any group size up to the block
  size.
* **Small devices**: 3330-1 gets 6 groups, 3330-11 12; `ffs_mkfs` falls back to
  fewer cylinders when a device is smaller than one group.
* **Inode density** was not asked, but it sets the group block: the table uses
  one inode per 8,192 bytes for the proposal (inodes and group copies take
  1.7% of the disk, 98.3% is data; at one per 4,096 bytes 3.2%). Format 1's
  default is one inode per 10 blocks (about 40 KB).

### The proposal in one place

| | proposal | note |
|---|---|---|
| block size | 4096 | unchanged from format 1; 8 KB gains 1 to 2 points of space and costs storage |
| fragment size | **1024** | if question 1 allows fragments; else 4096 |
| group size | **16 MB** (16,384 fragments) | `ffs_mkfs` makes it smaller when the group block would not fit one block, or the device is smaller |
| pseudo cylinder | 1 MB, chosen by UFSFMT, not a user statement | 6 bytes per cylinder in every group block |
| inode density | one per 8,192 bytes | not asked; sets the group block (limit at 16 MB: one per 2,048) |
| group cache | bounded, not "all groups"; 4 buffers per mount if per mount, better one pool for all mounts | section 6 |

The names of the UFSFMT statements are the Product Owner's to decide.

## 8. When does 24-bit storage get scarce

* **Bounded cache**: never because of the disk size. The only term that grows
  is the 16-byte summary per group: 1,024 bytes up to 1 GB, 2,048 up to 2 GB
  at 16 MB groups; the largest volume (32,767 tracks, 111 groups) needs 2,048.
  The fixed part and the cache dominate: 9.6 KB for one cached group, 18.9 KB
  for four.
* **Every group stored** (a policy, not a necessity): 194 bytes per MB at the
  proposed layout. The largest filesystem whose groups all stay stored within a
  budget per mount, from `raw/memsize.md` (`4K/1K 16MB`):

| budget per mount | 32 KB | 64 KB | 128 KB | 256 KB |
|---|---:|---:|---:|---:|
| largest filesystem, all groups stored | 128 MB (8 groups) | 304 MB (19) | 640 MB (40) | 1,312 MB (82) |

  64 KB per mount is 4 MB over 64 mounts, the whole default region; 128 KB is
  8 MB. So with 64 large mounts every group cannot stay stored from the 3350
  class (about 300 MB) upward; one mount of any size is fine.

Measured only on the allocator: UFSD's other storage (buffers, sessions, file
tables) is not in these figures.

## 9. Controls and what this does not answer

* **Format 1 at the same block size**: 724 bytes per mount (`struct ufsd_disk`,
  cc370 sizeof), `ufsd#sbl.o` 4,264 bytes, 154,432 bytes for the UFSD module
  (`raw/format1-map.txt`, `format1-control.sh`); space use per tree in the
  table of section 7 (column "format 1").
* **Not measured**: BDAM transfer speed with fragments (question 1); byte
  order and `fsck_ffs`/`makefs`/Linux agreement (question 2); the speed of
  `ffs_mapsearch` (it scans bits per fragment, there are no lookup tables);
  allocation behaviour under a real UFSD workload (the random workload is
  not one); production-only parts (list in section 2).
* **Device capacity** is raw track capacity, not BDAM capacity; the geometry
  of the standard models (404/808 cylinders of 19 tracks for the 3330-1/-11,
  555 × 30 for the 3350, 959 × 12 for the 3375, 885 and 1770 × 15 for the 3380
  and 3380-E) is taken from the published models, not measured. The table in
  `ufsdisk-spec.md` 2.4 lists blocks per track that cannot be right for the
  larger sizes (3330, 4096-byte blocks: "4" would need 16,384 bytes of a
  13,030-byte track); I did not use it.
* The group-size limits in section 7 come from `ffslimits.c`, which asks
  `ffs_mkfs` for groups of 8 to 64 MB at four inode densities
  (`raw/group-limits.txt`).

## 10. Sources of the ideas

The structures and the allocation policy follow the 4.4BSD Fast File System
(BSD licence): M. K. McKusick, W. N. Joy, S. J. Leffler, R. S. Fabry, "A Fast
File System for UNIX", ACM TOCS 2(3), 1984, and the 4.4BSD / FreeBSD / NetBSD
sources `sys/ufs/ffs/fs.h`, `ffs_alloc.c`, `ffs_balloc.c`, `ffs_inode.c` and
`sbin/newfs/mkfs.c`. The functions were read to be understood and written
again for the measurement; the origin of every function is named in the head of
its file. Nothing was copied. The pseudo-geometry, the group cache, the
iterative file free, the run helpers and the test harness are this spike's.

## 11. Reproduce

```
./run-all.sh DIR...      # host tests, cc370 build and sizes, geometry,
                         # storage tables, space on the trees given
./format1-control.sh     # format 1 control, needs the ufsd build
cd mvs && eval "$(mvsce-target up NAME)" && mbt test --mvs --target env   # own container
```

`raw/` holds the assembler listings, symbol tables, load maps, the test
output and the tables above, which are copies of `raw/sizes.md`,
`raw/memsize.md` and `raw/waste.md` (the file trees `waste.py` read change over
time; `raw/waste.md` is the run quoted here).
