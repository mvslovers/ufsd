# Step B1 (ufsd#230): an image written by the allocator, under `fsck_ffs` and Linux

Follow-up to the UFS1 spike (`internals/spike-ufs1/RESULT.md`, section 5). The
spike recommends UFS1 as disk format 2 and ends with one thing unproven: an
image that the allocator itself writes, with the layout proposed (4096-byte
blocks, 1024-byte fragments, 16 MB cylinder groups made of 1 MB pseudo
cylinders), had never been given to `fsck_ffs` or to Linux. This step does that
before any server work starts.

This is spike code and a measurement. Nothing here is linked into UFSD; the
allocator sources of `q3-size/` are changed only where the check found them
wrong (section 3).

## 1. Answer in short

**Yes, with six fixes.** After the fixes below, an image that the allocator
wrote, after a test run that creates, grows, truncates and removes files and
directories (and fills the disk, makes holes, runs out of inodes), is

- **clean under `fsck_ffs`**: `-n -f` ends with exit 0 and prints no message
  but its banner; `-y -f` run twice on a copy changes nothing (same SHA-256
  before and after both runs, exit 0, no message);
- **mounted read-only by Linux 6.12 without root** (QEMU, no KVM, `ufstype=44bsd`),
  and the tree it shows is the model's: 7,622 paths (97 directories, 7,349
  files, 176 symbolic links), every name, type, mode, link count, size, link
  target and SHA-256 equal, 0 differences.

**The 1 MB pseudo-cylinder layout is not refused by either tool.** `fsck_ffs`
accepts the 16 MB groups with 16 cylinders of 1 MB, `cg_ncyl`, the per-cylinder
block counts and all; Linux reads them. A fallback geometry is therefore not
needed. For the record the same run with the 32 KB cylinders `makefs` writes
also passes both tools (section 5), so the choice stays a cost question that
`q3-size/RESULT.md` section 7 has already answered.

**The allocator as merged was not clean.** The check found six defects, four in
`ffs_mkfs` (the part UFSFMT will need) and two in `ffs_balloc`, section 3.
Each has a case that shows it, a cause, a fix (`patches/`), and the output of
`fsck_ffs` with and without it. Two of them damage files, not only the totals
(fragments owned by two files; blocks leaked and pointers past the end of a
file at "no space"); the other four make the superblock and the group
summaries disagree with what `fsck_ffs` computes.
The 2.8 million checks of the part-3 test suite had seen none of the four
`ffs_mkfs` defects: it does not look at the fields `fsck_ffs` checks (1, 2), and
its independent checker reserved the same blocks that `ffs_mkfs` did (3, 4).

| | before | after the fixes |
|---|---|---|
| `fsck_ffs -n -f` on the image of the basic run (21 files) | exit 2, 13 message lines | exit 0, none |
| the same on the sparse run | `DUP`, `BAD`, wrong block counts | none |
| the same at "no space" | `UNKNOWN FILE TYPE`, `DUP/BAD`, `PARTIALLY TRUNCATED` | none |
| allocator code, cc370 `-O1` | 16,984 bytes | 17,224 bytes (+240, +1.4 %) |
| structures, storage per mount | 1,380 / 172 / 128 bytes, 9,620 bytes | unchanged |

Not shown here, and the first things the production work still has to settle:
sections 7 and 8. In particular nothing in this step ran on MVS.

## 2. What was built and how it is checked

Everything under `internals/spike-ufs1/q4-allocator-check/`; tools run in a
throwaway Docker container, nothing was installed on the host and nothing used
root or a stand.

```
 model of the tree  ---->  manifest (path|type|mode|links|size|sha256 or target)
      |                                                   ^
      v                                                   | compared by compare.py
 q4check: inode table, directories, links, file data     |
      |  (the file system layer UFSD will have)           |
      v                                                   |
 allocator (q3-size: ffs_balloc, ffs_alloc, ..., ffs_mkfs) |
      |  memory disk, host byte order                     |
      v                                                   |
 ffsbe.c: swap to big-endian, structure by structure      |
      |                                                   |
      +--> fsck_ffs (NetBSD sources, built unmodified)    |
      +--> Linux 6.12 in QEMU, mount -o ro,ufstype=44bsd --+
```

| file | what |
|---|---|
| `q4check.c` | the harness: memory disk under the allocator; inode table, directories (512-byte chunks, `.` and `..`, entries with `d_type`), symbolic links (fast below 60 bytes, in the pointer words; longer in a block), hard links, file data with a content rule; a model of the tree; the scenarios; its own read-back of every file, directory and link against the model, and of `di_blocks` against the pointers of every inode |
| `ffstrunc.c` | truncate to a length that is not zero. The spike has only truncate to zero (`ffs_free_all`; part-3 result: "left out"). Written for this check after the logic of the BSD `ffs_truncate`/`ffs_indirtrunc`; recursive (depth three), host only |
| `ffsbe.c`, `ffsbe.h` | writes the image big-endian. The allocator keeps all fields in host order; on MVS they are the same, on this host they are not. The export walks a finished image and swaps directory entries, indirect blocks, inodes, group blocks, the summary area and every superblock copy by structure; fast symbolic links, file data and names stay as bytes |
| `scripts/` | `build.sh`; `tools-container.sh` (the container, `fsck_ffs` built from the NetBSD sources of `q2-tools`, the Debian kernel, QEMU); `check-in-container.sh`; `vm-init.sh`, `vm-run.sh`, `mkinitrd.sh` (as in `q2-tools`, with an init that prints the whole tree); `compare.py`; `run.sh` and `matrix.txt` (every run of this document); `corrupt.py`, `groupspan.py`, `tally.py`, `check-patches.sh` |
| `patches/` | the six fixes of section 3 as patches against the spike as merged |
| `geom.c` | geometry and storage per mount of the two layouts (section 5) |
| `raw/` | every raw output quoted here |

**The tools** (`raw/tools.txt`): `fsck_ffs` is NetBSD's own `sbin/fsck_ffs`
(commit `fc84f23a9f95e77b78a34744f968003c8fdb8f3e`), compiled unmodified on
Linux with the glue of `q2-tools/fsck_ffs-linux`. Linux is Debian's
6.12.122-1 with its `ufs.ko`, in QEMU 10.0.13 (TCG), booted from a small
initramfs; the host kernel has no UFS driver and the host user has no root, as
in part 2. The mount command is the one of part 2:
`mount -t ufs -o ro,ufstype=44bsd /dev/vda /mnt`.

**What the model compares** (`scripts/compare.py`): for every path of the
model the mount must show the same type, mode, link count and size, the same
SHA-256 for a file (the model's from its own content rule, the mount's from
`sha256sum` in the VM) or the same target for a link, and no path the model
does not have. Names are compared as bytes; one file is named
`C8 C5 D3 D3 D6 4B E3 E7 E3` (EBCDIC "HELLO.TXT") as in part 2.

**The scenarios** (`--what std`, section 4 and the table in section 6):

| scenario | what it does |
|---|---|
| basic | a file of 28 bytes, a directory with a 20,000-byte and a 70,000-byte file (fragment tail; single indirect), an empty file, the EBCDIC name, symbolic links of 13, 59, 60 and 150 bytes (59 is the longest that fits the pointer words of the inode, 60 needs a block), a hard link |
| grow | one file through 31 sizes: fragment growth in place, fragment to block, 12 blocks, single indirect, double indirect (up to 8,000,000 bytes) |
| interleave | six files grown in turns by a few hundred bytes, so a fragment run cannot extend in place and must move |
| bigdir, hugedir | a directory of 900 and one of 2,600 names: the directory itself grows from one fragment to blocks and into its own indirect block |
| truncate | an 8,000,000-byte file cut to 16 lengths down to 1 byte (block boundaries, 12 blocks, 4 MB), to 0, grown again, cut again |
| sparse | writes past the end: the gap is a hole, including a hole that starts inside a fragment tail and ends in the indirect range, one 600,000,000 bytes out in the double indirect range, truncation inside a hole |
| optim | 6,000 one-fragment files, half removed, the rest grown a fragment at a time: free fragments pass the limit where the allocator switches between time and space optimization (the branch was executed, section 6) |
| inodes | files until `ffs_valloc` says no, then all removed |
| delete | a hard link, removal of names and files, reuse of the freed inodes and blocks |
| groups | 24 directories with files of up to 13 MB: the directories spread over the groups, files leave their group |
| churn | 6,000 random operations (create, grow, truncate, sparse write, symbolic link, hard link, mkdir, rmdir, unlink) in a tree of up to 60 directories |
| fill | files until "no space", growth until "no space", fragments until "no space", half of it given back, filled again |
| edge | "no space" with exactly 0, 1, 2 (3) free blocks for a file that needs an indirect block (two blocks), a double indirect root (three), a second-level block under an existing root (two) or a block for a moved fragment run |

After every scenario (and every 1,000 operations of the churn) the harness
reads everything back through its own block map and compares with the model;
`--snaps` also writes the big-endian image at the end of each scenario for
`fsck_ffs`, so a defect is caught at the scenario that introduced it. The main
run does 1,013,717 of these read-back checks and 12 `fsck_ffs` runs (11 snapshots and the final image); the
allocator runs with a cache of 2 cylinder-group buffers (the part-3 default is
1 to 4) and the remount between phases drops it.

## 3. What the check found in the allocator

Numbered as the patches. The raw outputs are named per finding. "Before" is
the spike as merged (`BASE`, `scripts/build.sh`), "after" the tree.

| # | where | case | `fsck_ffs` said before | patch |
|---|---|---|---|---|
| 1 | `ffs_mkfs` | any image | `INCORRECT MAXFILESIZE=0`, `QBMASK=0`, `QFMASK=0 IN SUPERBLOCK` | 0001 |
| 2 | `ffs_mkfs` | the last group, when the cylinders divide evenly (as here) | `SUMMARY INFORMATION BAD` | 0002 |
| 3 | `ffs_mkfs` | every group after the first | free blocks, summary and bitmaps differ | 0003 |
| 4 | `ffs_mkfs` | group 0 | free fragments, summary and bitmaps differ | 0004 |
| 5 | `ffs_balloc` | a file with a fragment tail gets a block past block 11 | `DUP`, `BAD`, `INCORRECT BLOCK COUNT`; data of another file | 0005 |
| 6 | `ffs_balloc` | "no space" in the middle of a call that needs an indirect block | `UNKNOWN FILE TYPE`, `DUP/BAD`, `PARTIALLY TRUNCATED INODE` | 0006 |

### 3.1 `ffs_mkfs`: the three 64-bit size fields were left zero (patch 0001)

**Case.** Any image. `fsck_ffs` on the image of the basic run, allocator as it
was (`raw/before-0-basic/fsck-n.txt`):

```
INCORRECT MAXFILESIZE=0 IN SUPERBLOCK
INCORRECT QBMASK=0 IN SUPERBLOCK
INCORRECT QFMASK=0 IN SUPERBLOCK
```

**Cause.** `fs_maxfilesize`, `fs_qbmask`, `fs_qfmask` are 64-bit fields that
the spike keeps as pairs of 32-bit words (cc370 has no 64-bit arithmetic);
`mk_fields` never set them. Linux does not read them, `fsck_ffs` checks them.

**Fix.** `mk_maxfilesize` computes `bsize * (12 + n + n^2 + n^3) - 1`
(`n = fs_nindir`) as the BSD `mkfs` does, in word pairs with shifts (`n` and
`bsize` are powers of two), and the two masks as the complements of the block
and fragment masks. The values are those of the `makefs` image of part 2:
4,402,345,721,855, 4,095 and 1,023. `without-1-basic` (every fix but this one)
shows exactly these three messages, and nothing else; note that `fsck_ffs` ends
with exit 0 on them.

### 3.2 `ffs_mkfs`: `cg_ncyl` of the last group (patch 0002)

**Case.** An image whose cylinders divide evenly into groups, which is every
image of the proposed layout (1 MB cylinders, 16 cylinders per group).
`without-2-basic`: `SUMMARY INFORMATION BAD`, nothing else, exit 2.

**Cause.** For a superblock in the 4.4BSD style (without the "updated" flag in
`fs_flags`, as the spike writes it) `fsck_ffs` computes the last group's
`cg_ncyl` as `fs_ncyl % fs_cpg`, which is 0 when the division is even. The
spike wrote `fs_cpg`. `fsck_ffs` compares the whole group header with what it
computes. (A `makefs` image sets the flag and counts the cylinders of the last
group instead; the spike's superblock keeps to the old fields, which is what
Linux reads too.)

**Fix.** `initcg` writes the remainder for the last group.

### 3.3 `ffs_mkfs`: the blocks before the superblock copy of groups after the first stayed allocated (patch 0003)

**Case.** Any image with more than one group. `before-2-basic` to
`before-3-basic`: the image has 14,082 free blocks before the patch, 14,094
after (3 groups x 4 blocks); `fsck_ffs` says `FREE BLK COUNT(S) WRONG IN
SUPERBLK`, `SUMMARY INFORMATION BAD`, `BLK(S) MISSING IN BIT MAPS` for it (and
for the next one).

**Cause.** The spike started the free map of every group at the first data
block. In the BSD layout only group 0 keeps the area before the superblock for
the boot blocks; in every other group the fragments before the superblock copy
are data. `fsck_ffs` computes them free; the allocator, which marked them used
and never frees them, held 16 KB of every group after the first for nothing
(0.1 %), and `fs_dsize` counted them as data, so the numbers disagreed with
themselves.

**Fix.** `initcg` frees those blocks in every group but the first
(`mkfree_blk`).

### 3.4 `ffs_mkfs`: the summary area took whole blocks (patch 0004)

**Case.** Any image. `before-3-basic` to `before-4-basic`: 5 free fragments,
then 8, and the messages of 3.3 are gone only now: the allocator's count of
free fragments in group 0 was 3 below what `fsck_ffs` computes.

**Cause.** The summary area (`fs_cssize`, here 1,024 bytes for 8 groups of 16
bytes) takes `howmany(cssize, fsize)` fragments in the BSD layout, and the rest
of its last block is a run of free fragments. The spike reserved a whole block
(4 fragments) and left the other 3 unusable; it also zeroed
`fs_cstotal.cs_nffree` after the loop.

**Fix.** `initcg` reserves fragments, frees the rest of the block as a run
(`cs_nffree`, `cg_frsum`, the total) and `mk_geometry` counts `fs_dsize` the
same way.

**For 3.3 and 3.4 together:** the independent checker of the part-3 test suite
(`ffstest.c`, `check_fs`) reserved "everything below `dblkno` of every group"
and the summary area in whole blocks, so it agreed with the defect; that is
why 2.8 million checks did not see it. `check_fs` now reserves what BSD
reserves (group 0 from the boot area, the others from the superblock copy,
the summary area in fragments) and three assertions expect the fragments of the
summary block as free instead of zero. The suite passes on the allocator as it
is now: 2,825,336 checks and the small build's 93,141 (`raw/q3-suite.txt`).

### 3.5 `ffs_balloc`: a block behind an indirect block while the last direct block is a fragment run (patch 0005)

**Case.** A file that ends in a fragment run (size not a multiple of 4096, at
most 12 blocks) is written at an offset in the indirect range, leaving a hole.
`/sparse/gap50000`: 10,600 bytes, then a write at offset 60,600 (block 14).
Without the fix (`raw/before-4-sparse/`, the harness and `fsck_ffs` agree):

```
INCORRECT BLOCK COUNT I=2056 (20 should be 22)
16392 DUP I=2057
16398 BAD I=2058
INCORRECT BLOCK COUNT I=2058 (36 should be 40)
16696 DUP I=2060
16697 DUP I=2060
INCORRECT BLOCK COUNT I=2060 (210 should be 216)
```

and the harness's own read-back: `/sparse/gap1: byte 0 is 20, expected 08`
(another file's data), `di_blocks 20, pointers own 22`.

**Cause.** "A short last block grows to a whole block before a later one" sat
inside `if (lbn < NDADDR)`. For a later block behind an indirect block it did
not run: the inode then said "size beyond block 2" while block 2 was still
three fragments, so everything that works from the size (reading, freeing,
`blksize_of`) used four fragments where three were owned. The fourth belonged to
somebody else.

**Fix.** The step moves out of the branch, ahead of both cases, as the BSD
`ffs_balloc` does. `before-4-sparse` (fixes 1 to 4 only) is the run above; with
fix 5 the same scenario is part of `main` and of every `std` and `all` run.

Found by the sparse scenario only. The part-3 suite has "short block then a
later block", but only with the later block in the direct range.

### 3.6 `ffs_balloc`: "no space" leaves what the call had allocated (patch 0006)

**Case.** A file of 12 blocks grows by one block; the disk has one free block.
The call needs two (the indirect block, then the data block), takes the first,
fails on the second and returns "no space". The harness's trials (`edge`),
before the fix (`raw/before-5-edge/harness.txt`): "single, 1 free blocks: no
space, size 49152 -> 49152, free blocks now **0**" (the last free block is
gone, the file did not grow); the same for a file that needs a double indirect
block with 2 free blocks, which leaves two blocks and a pointer past the end of
the file (`PARTIALLY TRUNCATED INODE` from `fsck_ffs`, "1 block pointers past
the end" from the harness), and
for one that needs a second-level block under an existing double indirect root
with 1 free block. After the fix: "free blocks now 1", "now 2", "now 1" and
each file unchanged. `fsck_ffs` on the snapshots after the trials, before
(`raw/before-5-edge/snap-edge1.fsck`):

```
UNKNOWN FILE TYPE I=2051
DUP/BAD  I=2051  OWNER=1000 MODE=100644
BAD TYPE VALUE  I=2051  OWNER=1000 MODE=100644
FREE BLK COUNT(S) WRONG IN SUPERBLK
SUMMARY INFORMATION BAD
BLK(S) MISSING IN BIT MAPS
```

and after the double indirect trials `PARTIALLY TRUNCATED INODE` and
`INCORRECT BLOCK COUNT I=2059 (8312 should be 8304)`.

**Cause.** `ffs_balloc` allocated the indirect blocks one level at a time,
entered each in the inode or its parent, and returned the error of the next
allocation with those left in place: an indirect block beyond the file's size
(and `di_blocks` counting it) that no later call would ever use or free.

**Fix.** The call records the blocks it allocated (at most three indirect and
the data block), and on any error frees them, takes `di_blocks` back, and cuts
the first of them off its anchor, the inode's `di_ib` slot or the entry of the
parent block (read, zeroed, written back). Trials after the fix, 13 of 13
snapshots clean (`raw/edge/`): with 0 and 1 free block the single case fails and
leaves the count of free blocks as it was, with 2 it succeeds; with 0, 1, 2 the
double case fails and with 3 succeeds; with 0 and 1 the "second level under an
existing root" case (`double2`, the path that cuts the pointer out of the
parent block) fails and with 2 succeeds; a moved fragment run fails with 0 and
succeeds with 1.

The stack frame of `ffs_balloc` grows from 224 to 264 bytes (section 7).

### 3.7 Errors in the check program that the check itself found

Not allocator defects, listed because they cost time and a reader of
`q4check.c` will meet their fixes: the span of the double indirect tree in
`ffstrunc.c` (one level too few: caught by the harness's check of the
pointers against the size); in `ffsbe.c` the `cg_cgx` word skipped, group 0's
own superblock copy left unswapped, and directory blocks read after their
indirect block was already swapped; in `file_write` stale bytes in the part of
a fresh block before a hole; blocks behind an indirect block asked for in
fragments (`ffs_balloc` rightly refuses with `FFS_EINVAL`). Each was found
because fsck, Linux or the read-back said so, which is the point of three
independent readers.

### 3.8 What the allocator leaves to its caller

The contract of the spike code held; the production block layer has to do the
following, none of which was written down before (all in `q4check.c`):

- **Zero the blocks.** `ffs_balloc`/`ffs_alloc` hand out blocks and fragments
  with whatever the last owner left. The caller zeroes what lies between the
  old end of the file and the new data, including the part that the growth of
  a short last block adds (`file_write`, `tail`).
- **`di_size` is the caller's.** The allocator maintains the pointers and
  `di_blocks`, and `di_size` only inside the "grow the short block" step; the
  caller sets the size after each block and writes the inode.
- **Write the inode after "no space" too.** After fix 6 a failed call leaves the
  inode unchanged; a multi-block write that failed half way has changed it and
  the caller must write it.
- **A deleted inode is a zeroed inode.** `ffs_vfree` clears the bit in the
  group; `fsck_ffs` reads the mode of every inode, so the caller zeroes it
  first, keeping `di_gen` + 1.
- **Directories and link counts** are not the allocator's: chunk format,
  `d_type`, `nlink` of `.`/`..`, entry reuse.
- **Truncate to a length that is not zero** is not in the allocator
  (`ffstrunc.c` is the only one, recursive).
- **Sizes are 32-bit.** `di_size_hi` is not used; a file stops at 4 GB, so the
  triple indirect block is out of reach and was not exercised (`ffs_balloc`
  has the code; section 6).

## 4. The main run, verbatim

`scripts/run.sh main`: 128 MB, 8 groups, `--what std --seed 12345 --slots 2`.
The geometry line of the harness (`raw/main/harness.txt`):

```
geometry pseudo: 128 MB, ncg 8, cpg 16, fpg 16384, ipg 2048, cgsize 3072, cssize 1024, dsize 128911, minfree 5, cache slots 2, seed 12345
```

The image is 128 MiB, SHA-256 `6337508714c9db03e671254f78693243c0671e7a78d5dc304d50e59f802c9ee1`
(the harness is deterministic). It ends at 91 % full: all free blocks of the
last scenarios are in one group.

**All 8 groups are in use** (`raw/main/groups.txt`, read from the image by a
program that does not use the allocator):

```
groups: 8, fragments per group: 16384, inodes per group: 2048
inodes in use per group: [987, 24, 6, 656, 1068, 1469, 2048, 1317]
files with blocks in more than one group: 216 of 7494 with blocks
most groups under one file: 5 (inode 409, groups [2, 4, 5, 6, 7])
files with their blocks in a group other than their inode's: 823
```

**`fsck_ffs`** (`raw/main/fsck-n.txt`, exit 0):

```
$ fsck_ffs -n -f ufs1-be.img
ufs1-be.img is not a character device
CONTINUE? yes

** ufs1-be.img (NO WRITE)
** Swapped byte order
** File system is already clean
** Last Mounted on 
** Phase 1 - Check Blocks and Sizes
** Phase 2 - Check Pathnames
** Phase 3 - Check Connectivity
** Phase 4 - Check Reference Counts
** Phase 5 - Check Cyl groups
7575 files, 117031 used, 11880 free (176 frags, 2926 blocks, 0.1% fragmentation)
```

("Swapped byte order" is the checker on a little-endian host finding the other
order, as in part 2; "is not a character device" is the image being a file.)

**`fsck_ffs -y -f`, twice, on a copy** (`raw/main/fsck-y1.txt`, `fsck-y2.txt`,
`sha-fsck.txt`): the same output without "(NO WRITE)", exit 0 both times, and

```
6337508714c9db03e671254f78693243c0671e7a78d5dc304d50e59f802c9ee1  before
6337508714c9db03e671254f78693243c0671e7a78d5dc304d50e59f802c9ee1  after-first-y
6337508714c9db03e671254f78693243c0671e7a78d5dc304d50e59f802c9ee1  after-second-y
```

**The snapshots** (`snap-*.fsck`): the image after each of the 11 phases,
including the freshly made one (`mkfs`), after the truncations, the holes, the
removal of all inodes, the groups, the churn: 11 of 11 clean.

**Linux** (`raw/main/vm.txt.gz`, `compare.txt`):

```
VM: Linux 6.12.122+deb13-amd64
== mount -t ufs -o ro,ufstype=44bsd /dev/vda /mnt
/dev/vda /mnt ufs ro,relatime,ufstype=44bsd,onerror=lock 0 0
== df
Filesystem           1K-blocks      Used Available Use% Mounted on
/dev/vda                128911    117031      5435  96% /mnt
...
model: 7622 paths (97 d, 7349 f, 176 l); mount: 7622 paths; differences: 0
```

`df` agrees with `fsck_ffs`: 128,911 data fragments, 117,031 used (the 5,435
available are what is left above the 5 % reserve). The whole VM run, boot,
walk and SHA-256 of the tree (including a file of 600 MB, almost all of it a
hole), takes 75 seconds of guest time under TCG.

**The tools are not blind** (`raw/controls/`): three copies of the image with
one change each. `fsck_ffs -n -f` on them: a used fragment of
`/dir1/pattern.bin` marked free: exit 2, `BLK(S) MISSING IN BIT MAPS`; the link
count of `/hello.txt` raised from 2 to 3: exit 2, `LINK COUNT FILE I=3 ...
COUNT 3 SHOULD BE 2`; the size of `/dir1/big.bin` cut by one block with its
blocks left: exit 2, `PARTIALLY TRUNCATED INODE I=2051`, `INCORRECT BLOCK COUNT
(152 should be 144)` and the group counts. (Part 2 did the same with a link
count.)

## 5. The 1 MB pseudo cylinders and the fallback

Both tools accepted them: `fsck_ffs` in every run of this step (section 6) and
Linux in each run that has a mount check (section 6).

What the layout is made of, from `geom.c` (`raw/geometry.txt`), for the 4096/1024 layout with one inode per 8,192 bytes,
the storage per mount from the formula of part 3 for the 32-bit build
(`1416 + bsize + cssize + n x (cgsize + 12)`):

| device | layout | groups | cylinders per group | fragments per group | group block | summary area | storage per mount, 1 / 4 cached groups | not data fragments |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| 128 MB | 1 MB pseudo cylinders, 16 MB groups | 8 | 16 | 16384 | 3072 | 1024 | 9620 / 18872 | 2161 KB (1.65 %) |
| 128 MB | 32 KB cylinders (makefs) | 11 | 374 | 11968 | 4096 | 1024 | 10644 / 22968 | 2217 KB (1.69 %) |
| 260 MB | 1 MB pseudo cylinders, 16 MB groups | 17 | 16 | 16384 | 3072 | 1024 | 9620 / 18872 | 4573 KB (1.72 %) |
| 260 MB | 32 KB cylinders (makefs) | 23 | 374 | 11968 | 4096 | 1024 | 10644 / 22968 | 4617 KB (1.73 %) |
| 518 MB | 1 MB pseudo cylinders, 16 MB groups | 33 | 16 | 16384 | 3072 | 1024 | 9620 / 18872 | 8861 KB (1.67 %) |
| 518 MB | 32 KB cylinders (makefs) | 45 | 374 | 11968 | 4096 | 1024 | 10644 / 22968 | 9017 KB (1.70 %) |

The fallback, the geometry `makefs` writes, was run as well (`fallback-makefs-geometry`:
the same `--what std` run, 11 groups of 11.7 MB, 374 cylinders each): 11 of 11
snapshots and the final image clean under `fsck_ffs`, `-y` stable, the mount
equal to the model (7,623 paths). It was **not needed**, and it costs, as part 3
said: more groups (11 instead of 8 at 128 MB, 45 instead of 33 at 518 MB),
a group block of 4,096 instead of 3,072 bytes, 1,024 bytes more per cached
group and 56 KB more of non-data space per 128 MB. The 1 MB cylinders are not
a whole number of tracks of a 3380 or 3390 (spike result, section 5); that matters
only if UFSD reads a whole track in one chain.

## 6. How far the test reaches

**The matrix** (`scripts/matrix.txt`, `raw/matrix-*`): 16 more runs with other
seeds, sizes (36 to 256 MB), minimum free space (0 to 10 %), cache sizes (1 to 8
slots), both geometries and the scenarios `all` (everything, including fill and
removal of everything), `churn` (20,000 to 30,000 operations), `fill`, `edge`
and `optim`. Every image: `fsck_ffs -n -f` clean, `-y -f` stable.

| run | `--what` | MB | slots | min free % | geometry | seed | operations | harness | `fsck_ffs -n -f` | `-y -f` twice |
|---|---|---:|---:|---:|---|---:|---:|---|---|---|
| matrix-1 | all | 128 | 1 | 5 | pseudo | 1 | 8000 | exit 0 | clean | stable |
| matrix-2 | all | 128 | 2 | 0 | pseudo | 2 | 8000 | exit 0 | clean | stable |
| matrix-3 | all | 128 | 3 | 10 | pseudo | 3 | 8000 | exit 0 | clean | stable |
| matrix-4 | all | 128 | 8 | 5 | makefs | 4 | 8000 | exit 0 | clean | stable |
| matrix-5 | all | 128 | 1 | 0 | makefs | 5 | 8000 | exit 0 | clean | stable |
| matrix-6 | churn | 256 | 2 | 5 | pseudo | 6 | 20000 | exit 0 | clean | stable |
| matrix-7 | churn | 64 | 4 | 5 | pseudo | 7 | 20000 | exit 0 | clean | stable |
| matrix-8 | churn | 48 | 1 | 1 | pseudo | 8 | 20000 | exit 0 | clean | stable |
| matrix-9 | churn | 40 | 2 | 0 | makefs | 9 | 30000 | exit 0 | clean | stable |
| matrix-10 | churn | 100 | 1 | 5 | pseudo | 21 | 30000 | exit 0 | clean | stable |
| matrix-11 | churn | 36 | 2 | 2 | pseudo | 22 | 30000 | exit 0 | clean | stable |
| matrix-12 | all | 160 | 1 | 5 | pseudo | 23 | 12000 | exit 0 | clean | stable |
| matrix-13 | all | 200 | 8 | 8 | pseudo | 24 | 12000 | exit 0 | clean | stable |
| matrix-14 | fill | 64 | 1 | 0 | makefs | 25 | - | exit 0 | clean | stable |
| matrix-15 | edge | 64 | 2 | 0 | makefs | 26 | - | exit 0 | clean | stable |
| matrix-16 | optim | 48 | 1 | 5 | makefs | 27 | - | exit 0 | clean | stable |

**Coverage** (`gcov` over the matrix and the main run, `raw/coverage.txt`;
lines of the allocator executed): `ffsalloc.c` 93.28 % of 402, `ffsbal.c` 87.37 % of 190, `ffscg.c` 77.31 % of 119, `ffsmkfs.c` 93.18 % of 220 (the allocator, group cache and `ffs_mkfs` of `q3-size/`), `ffstrunc.c` 87.60 %. What is left is the error
returns (I/O errors, damaged maps, which the part-3 suite exercises with its
own scenarios), the triple indirect branch (not reachable with a 32-bit size),
and a few wrap-arounds of the rotors. The branch of `ffs_realloccg` that
switches between time and space optimization executes (none of its lines is in
the list of lines never executed).

**Runs with a mount check:**

| run | `--what` | MB | geometry | paths in the model | differences in the mount |
|---|---|---:|---|---:|---:|
| edge | edge | 64 | pseudo | 20 | 0 |
| fallback-makefs-geometry | std | 128 | makefs | 7623 | 0 |
| fill-minfree0 | fill | 128 | pseudo | 315 | 0 |
| fill-minfree5 | fill | 128 | pseudo | 279 | 0 |
| main | std | 128 | pseudo | 7622 | 0 |
| optim | optim | 40 | pseudo | 2910 | 0 |

**What each reader can see.** The harness's own read-back finds a wrong block
map, size, link count or content; `fsck_ffs` finds a wrong bitmap, count,
summary, duplicate or leaked block; Linux finds what a different
implementation of the layout reads differently. The six defects were seen by:
1, 2, 3, 4 `fsck_ffs` only; 5 the harness (block count against pointers) and
`fsck_ffs`; 6 the harness and `fsck_ffs`.

## 7. Cost of the fixes (cc370, `-O1`, `raw/sizes.md`, `levels.txt`)

| | as merged (part 3) | now |
|---|---|---|
| `ffsalloc.o` | 10,056 | 10,056 |
| `ffsbal.o` | 4,260 | 4,500 |
| `ffscg.o` | 2,668 | 2,668 |
| allocator, total | 16,984 | **17,224** (+240, +1.4 %) |
| `ffsmkfs.o` (UFSFMT side) | 6,568 | 7,744 (+1,176) |
| stack frame `ffs_balloc` | 224 | 264 |
| deepest chain (`ffs_balloc` > ... > `blkbits`) | 1,104 | 1,144 |
| `struct fs`, `cg`, `dinode`, storage per mount | 1,380, 172, 128, 9,620 | unchanged (`structsizes.txt`) |

All sources build under cc370 with `-Wall -Wextra -Werror` (`raw/cc370-build.txt`).
The MVS control run of part 3 (the same allocator on MVS in a throwaway
container, output equal to the host's) was **not repeated** for the changed
sources.

## 8. What this does not show

- **Nothing ran on MVS.** The allocator was compiled with cc370 and the
  harness ran on the host. The fixes are plain C of the style of the file, but
  the byte-for-byte comparison of part 3 between host and MVS output was not
  redone. The changed sources do assemble with as370 (`raw/cc370-build.txt`);
  the addressability error that part 3 met once with a long function did not
  occur.
- **The image is made on the host.** The big-endian export is spike code; on
  MVS the allocator's own fields are big-endian already, and an image written
  by UFSD on MVS, downloaded unchanged and checked (`plan-2.0.md` B.7) is
  still the test that counts. This step shows that the allocator's logic and
  layout are right, with the converter between them kept honest by two
  independent readers.
- **A single thread.** No race, no second address space, no crash in the
  middle of a write (a UFS1 without soft updates needs `fsck_ffs` after one;
  the "REBUILD" of part 3's open points is untouched).
- **4096/1024 only**, `nbpi` 8,192, `fs_maxsymlinklen` 60, `fs_optim` as the
  allocator starts; no cluster maps, quotas, 64-bit sizes, triple indirect
  blocks, rotational layout.
- **Linux read-only.** Linux was not asked to write to the image. FreeBSD and
  OpenBSD tools were not available (as in part 2); the check says nothing
  about them. `fsck_ffs` is NetBSD's; `makefs` was not used in this step.
- **Names** stay bytes: the one file with an EBCDIC name reads back equal, the
  mount's `ls` shows it as `?` as in part 2.
- **Truncate to a non-zero length** exists only as the harness's recursive
  version; the production one has to be written to the rules of the allocator
  (no recursion, one buffer).

## 9. Repeating

On a host with docker, gcc, git, patch and python3, in the repository root
(`WORK` takes a few GB and the images it makes are deleted again; the first
run installs the container's packages and builds `fsck_ffs`, about 4 minutes):

```sh
cd internals/spike-ufs1/q4-allocator-check
WORK=$HOME/ufsd230-work sh scripts/run.sh main          # the run of section 4, about 8 minutes
WORK=$HOME/ufsd230-work sh scripts/run.sh               # everything: a few hours
python3 -I scripts/tally.py                              # the table of section 6 from raw/
```

One run by hand:

```sh
sh scripts/tools-container.sh up $WORK
sh scripts/build.sh $WORK/bin                            # build.sh $WORK/bin 0..6 [SKIP]: the spike with the first N fixes
$WORK/bin/q4check --out $WORK/r1 --what std --seed 12345 --slots 2 --mb 128 --snaps
docker exec ufsd230-tools sh /repo/internals/spike-ufs1/q4-allocator-check/scripts/check-in-container.sh /work/r1 1
sh scripts/tools-container.sh down
```

`q4check --help` lists the options (`--what` one of `std basic sparse edge
optim fill churn rmall all`, `--geom pseudo|makefs`, `--mb`, `--slots`,
`--minfree`, `--seed`, `--ops`, `--snaps`). The images are not kept in the
repository (32 to 256 MB); the harness is deterministic, the main image's
SHA-256 is above.

## 10. Files

| path | content |
|---|---|
| `q4check.c`, `ffstrunc.c`, `ffsbe.c`, `ffsbe.h`, `geom.c` | the programs of section 2 |
| `scripts/` | build, container, checks, comparison, runs |
| `patches/0001` ... `0006` | the fixes, against the sources as merged in #218; applied in order they give the files of `q3-size/` |
| `raw/summary.txt` | one line per run as `run.sh` printed it |
| `raw/<run>/` | `args.txt`, `harness.txt`, `fsck-n.txt`, `fsck-y1.txt`, `fsck-y2.txt`, `sha-*.txt`, `snap-*.fsck`, `compare.txt`, `model.manifest.gz` (the model's tree), `vm.txt.gz` (the VM's console) |
| `raw/before-N-basic`, `without-K-basic`, `before-4-sparse`, `before-5-edge` | the allocator with the first N fixes, with all but K, and the two runs of 3.5 and 3.6 |
| `raw/controls/`, `raw/q3-suite.txt`, `raw/coverage.txt`, `raw/cc370-build.txt`, `raw/sizes.md`, `raw/levels.txt`, `raw/structsizes.txt`, `raw/geometry.txt`, `raw/tools.txt` | as named above |

Changed outside this directory: `q3-size/ffsmkfs.c`, `q3-size/ffsbal.c`
(the fixes), `q3-size/ffstest.c` (the checker's layout and three assertions).
`q3-size/raw/` and `q3-size/RESULT.md` keep the numbers of part 3 as measured,
with a note at the top of the result; the numbers of section 7 above are the
new ones.
