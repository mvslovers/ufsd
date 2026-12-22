# Spike ufsd#209: result and recommendation

Part 4 of 4 of the UFS1 spike (`internals/plan-2.0.md`, B.1). Parts 1 to 3
answered one question each; this document puts the three together, sets the
defaults and ends in a recommendation. It adds no measurement of its own except
two cross-checks in section 3, marked as such. Every number below is taken from
the three part results and was compared against their raw data (section 7).

| Part | Question | Result | Merged |
|---|---|---|---|
| 1 | BDAM record per fragment or per block | [`q1-bdam/RESULT.md`](q1-bdam/RESULT.md) | #219 |
| 2 | tools and byte order | [`q2-tools/RESULT.md`](q2-tools/RESULT.md) | #226 |
| 3 | code size and storage per mount | [`q3-size/RESULT.md`](q3-size/RESULT.md) | #218 |

## 1. In short

**Take UFS1 as disk format 2.** One BDAM record per 4096-byte block, fragments
are offsets inside it, 4096-byte blocks with 1024-byte fragments, cylinder
groups of 16 MB built from 1 MB pseudo cylinders.

- The three questions each came out in favour of UFS1 (section 2).
- Putting them together finds no contradiction in the data. It finds one wrong
  inference in part 3, one table in part 3 that overstates the size of a volume
  by 13 to 14 %, and one table in `ufsdisk-spec.md` that disagrees with what part 1
  measured (section 3).
- What is **not** shown: that an image UFSD itself writes passes `fsck_ffs`,
  and that the proposed 16 MB / 1 MB-cylinder layout is accepted by the BSD
  tools at all. Both are the first things the production work has to settle
  (sections 5 and 6).

## 2. The three questions

### Question 1: BDAM record per fragment (A) or per block (B)

**Answer: B, one record of 4096 bytes per block.** Reading a block as a chain
of fragment records is only competitive on one `EXCP` with chained `READ DATA`,
which makes UFSD build its own channel programs, and it loses capacity on every
device. Part 1: [`q1-bdam/RESULT.md`](q1-bdam/RESULT.md).

Measured on Hercules in a throwaway MVS/CE container, 3350 volume, **one
emulated CPU**, 3 jobs of 7 repetitions per fragment size (21 measurements per
point), blocks per second. **Control: format 1's own access path**, which is
variant B itself (`osdread`/`osdwrite` + `oscheck` on a `RECFM=U,BLKSIZE=4096`
data set, the same three calls as `ufsd_blk_read`/`ufsd_blk_write`). Medians of
the paired ratios:

| | 1 KB records | 2 KB records |
|---|---|---|
| A with plain BDAM requests (A1, A2), whole block, against format 1 (B) | 0.26 to 0.37 | 0.49 to 0.59 |
| A on one `EXCP` (AX), whole block, against the same path with one record per block (BX) | 0.71 to 0.96 | 0.83 to 0.95 |
| AX, update of one fragment, against BX | 1.39 | 1.26 |
| B, update of one fragment (read, change, write), against BX | 0.71 | 0.68 |
| BX against B (one `EXCP` against the access method), whole block | 1.34 to 1.95 | 1.34 to 1.88 |

Capacity, measured per device type (JOB00055 to JOB00057), records per track
and the share of a track that a block-aligned layout leaves unused:

| record size | 3350 | 3380 | 3390 |
|---|---|---|---|
| 4096 (B) | 4, 0 % | 10, 0 % | 12, 0 % |
| 2048 | 8, 0 % | 18, 10 % | 21, 17 % |
| 1024 | 15, 25 % | 31, 30 % | 33, 33 % |

Jobs: allocate and fill JOB00051 (1 KB) and JOB00058 (2 KB); runs JOB00052 to
JOB00054 and JOB00059 to JOB00061; `VERIFY` of every access path read back
`bad=0` in all six runs. The device answers at once on Hercules, so the
numbers are MVS path length per request, not seek and rotation; the standard
deviation of a point is 10 to 28 % of its mean, differences below 25 % are "no
difference measured". Ratios, not absolute rates, are the result.

Also from part 1, independent of the choice: the access method plus `oscheck`
is the larger cost. One block on `EXCP` (BX) runs 1.34 to 1.95 times as fast as
the same block through BDAM (B, format 1's path), and a whole track of four
blocks in one chain (3350) reads at 2.9 to 3.0 times the block rate of single
requests.

### Question 2: tools and byte order

**Answer: yes to all four sub-questions.** Part 2:
[`q2-tools/RESULT.md`](q2-tools/RESULT.md).

| | Result | Evidence |
|---|---|---|
| (a) `makefs`, `fsck_ffs`, Linux | big-endian UFS1 image (`-B be -o version=1,bsize=4096,fsize=1024`, 2 MiB, one group); `fsck_ffs -n -f` exit 0, 7 files, no errors; Linux 6.12 mounts it read-only with `ufstype=44bsd`; the four file hashes equal the source files | `data/host/checks.txt`, `vm-mount.txt` |
| (b) the same bytes on MVS | image loaded unchanged into a `RECFM=U,BLKSIZE=4096` data set; CRC-32 of its 512 records `AC346F12` = CRC-32 of the file; superblock, root directory, `dir1` and a file that needs the single indirect block read with plain big-endian loads, no swapping; file CRC-32 values and byte patterns equal the host's | JOB00044 (return code 4 by design), image sum JOB00041/JOB00042 |
| (c) UFSD 1.6 refuses it | as a mount: `UFSD044E` (`TYPE=0000`) + `UFSD123W`, UFSD goes on with its other disks (STC00042, STC00043); as root: `UFSD044E` + `UFSD061E`, UFSD ends itself without abend (STC00044); the image is byte-identical afterwards | `data/mvs/ufsd-*`, JOB00041/JOB00042 |
| (d) code page of the format 1 inode | bytes 120 to 123 of the 128-byte inode (`di_modrev`, `di_spare[0]`); survives `fsck_ffs -y` repair, Linux mounts, MVS reads it | JOB00045, `data/host/spare-words-fsck.txt` |

**Control: format 1.** The same reader on a format 1 disk of the same
attributes (`PS`, `RECFM=U`, `BLKSIZE=4096`, JOB00043) says "not a big-endian
UFS1 super block: fs_magic=00000000 at byte 9564" and ends with return code 8,
so the program tells the two formats apart and misreads neither.

Two facts the plan did not have: **`fs_magic` is at byte 9564** (superblock
at 8192, magic at superblock offset 1372), and **`ufstype=ufs1` is not a
Linux option** (the UFS1 layout is `ufstype=44bsd`). The refusal by UFSD 1.6
rests on the all-zero boot area (UFSD reads record 0 and wants `2` and its
complement), not on a check for the UFS1 magic.

### Question 3: code size and storage per mount

**Answer: small.** Part 3: [`q3-size/RESULT.md`](q3-size/RESULT.md).

The allocation part (group choice, block and fragment allocation and free,
bitmap updates, inode allocation), plus file-block mapping and free, plus mount
and a group cache, built with cc370 1.6.3 at `-O1` (spike code, not linked into
UFSD):

| | UFS1 spike | Format 1 (control) |
|---|---|---|
| code, whole allocator | 16,984 bytes (10,056 allocation proper, 4,260 mapping and free, 2,668 mount, cache, sync) | `ufsd#sbl.o` 4,264 bytes, `ufsd#ino.o` 740 |
| writable static data | none | |
| deepest call chain | 1,104 bytes of stack, 8 frames, no recursion | |
| storage per mount | `1416 + bsize + cssize + n x (cgsize + 12)`; **9,620 bytes** with one cached group at 4096/1024 and 16 MB groups, 18,872 with four | 724 bytes (`struct ufsd_disk`) |
| per cylinder group | 16 bytes always resident, 3,084 per cached group | |
| the UFSD module | would grow by 16,984 of 154,432 bytes (11 %) | 154,432 bytes (`0x25B40`) |
| space on file trees (modelled, `waste.py`) | 4K/1K allocates 24 to 32 % less than format 1 on the four source trees (median file 1 to 4 KB), 7.5 % less on the cc370 sysroot (median 6 KB) | 100 % |

Correctness: 2,825,103 host checks pass under ASan/UBSan, and the same
allocator built by cc370 and run on MVS in a throwaway container (job
`MBTTEST` JOB00035) prints byte for byte the output of the host build (44,573
checks, `diff` empty). The structure sizes cc370 reports equal the host's
(`struct fs` 1380, `struct cg` 172, `struct dinode` 128).

The 24-bit region gets scarce only if every group of a mount is kept in
storage (194 bytes per MB of file system); with a bounded group cache the disk
size does not matter. At 64 mounts: 0.59 MB with one cached group each, 1.15
MB with four, of the 4 MB the default JCL asks for.

## 3. Putting the three together

### 3.1 One record per block and fragments: they fit, and part 3 draws the wrong conclusion

Part 1 recommends B: a BDAM record is a 4096-byte block and a fragment is an
offset in it. Part 2 shows the addressing works on a real image: a block
address in an inode is a fragment number; the byte offset is
fragment x `fs_fsize`; with B the fragment lies in record `byte/4096` at offset
`byte%4096`, and a run of fragments never crosses a record (the inode table
starts at fragment 28, 4096 is a multiple of 128, so every 128-byte inode lies
in one record). Part 3's allocator reads and writes through two callbacks with a
512-byte sector address and a byte count of "a whole number of fragments"; the
production block layer maps that onto records: record = sector / 8, offset =
(sector % 8) x 512, read the record, copy the run, and for a write change the
record and write it back.

**Contradiction, part 3 section 7:** "with one record per block (read, change,
write) the answer to 'which fragment size' is '4096'". That does not follow.
Whether the allocator hands out fragments is a property of the allocator and
the disk layout; the record size only decides what a fragment write costs. The
space result of part 3 (24 to 32 % less than format 1) is allocation and holds
with B. What B pays is time, once per update of a part of a block: 0.71 of
BX for 1 KB, 0.68 for 2 KB (part 1, FW-rnd), against 1.26 to 1.39 for A on
`EXCP`. So part 3's conditional is answered: part 1 does not rule fragments
out, and the fragment size stays 1024.

### 3.2 Storage per mount with B

Part 3's per-mount formula holds with B unchanged: its indirect-block buffer
(`bsize`, 4096 bytes) is one record. Part 3 counts no data-block buffers.
Part 1 says a block buffer in UFSD absorbs the read half of a fragment update
for blocks that are already in storage, so the production design pays for it
elsewhere (per buffer 4096 bytes plus bookkeeping); that cost belongs to the
buffer layer UFSD already has, not to the allocator, and it is **not in any
figure** of the three parts.

### 3.3 Capacity: B loses nothing against format 1, but part 3's volumes are too big

B uses 4096-byte records like format 1, so the capacity loss against format 1
is zero (part 1: 4, 10 and 12 blocks per 3350, 3380 and 3390 track). Part 1
also shows how much of a track holds blocks that way: 16 KB of 19,069 bytes on a
3350 (86 %), 40 KB of 47,476 on a 3380 (86 %), 48 KB of 56,664 on a 3390 (87 %).

**Contradiction, part 3 section 5:** its device sizes are raw track capacity,
which part 3 says openly ("raw device bytes, not the smaller capacity of a BDAM
data set"). With part 1's measured records per track the volumes are 13 to 14 %
smaller than the table says. **Cross-check made for this document:** part 3's
own `ffsgeom.c` and `memsize.py`, run with the device list replaced by BDAM
capacity (3350: 16,650 tracks x 4 blocks, 3380: 13,275 x 10, the 32,767-track
limit at 3390 track size x 12), layout 4K/1K, 16 MB groups, one inode per 8,192
bytes (data: [`data/bdam-capacity.tsv`](data/bdam-capacity.tsv)):

| device | data set | groups (part 3 table) | 1 group cached | 4 groups cached | all groups cached |
|---|---:|---:|---:|---:|---:|
| 3350 | 260 MB | **17** (19) | 9,620 | 18,872 | 58,964 (65,132) |
| 3380 | 518 MB | **33** (38) | 9,620 | 18,872 | 108,308 (123,728) |
| 32,767 tracks, 3390 | 1,535 MB | **96** (111) | 10,644 | 19,896 | 303,624 (349,884) |

(Storage in bytes, part 3's figures in brackets; MB are 2^20 bytes as in part
3.) The conclusions of part 3 do not change: the fixed minimum and the cache
dominate, 198 to 227 bytes per MB when every group is stored, and 64 mounts
with 3380-class volumes take 0.59 MB (one cached group), 1.15 MB (four) or 6.6
MB (every group; part 3 says 7.55 MB). The 3330 and 3375 rows of part 3 stay raw
capacity: part 1's container has no such volume, their records per track were
not measured.

**Contradiction with `ufsdisk-spec.md` 2.4.** The table there lists blocks per
track that part 1 did not find: 3350 at 4096 bytes "5" against 4 measured (also
different at 512, 1024, 2048 and 8192), 3380 and 3390 different at every size
except 4096 (10 and 12, which agree). Part 3 already doubted the table for
3330 (four blocks of 4096 do not fit a 13,030-byte track). The table should
be replaced by measured values or marked as unchecked; this document does not
change it.

### 3.4 The image of part 2 against the layout of part 3

Part 2's image is 4096/1024 as part 3 proposes, but one group of 2 MiB
(`fs_fpg` 2048); the proposal is 16,384 fragments per group. Part 3's `struct
dinode` is 128 bytes with the spare words at 120 as in part 2. **Cross-check
made for this document:** of the 40 `fs_` offsets part 2 extracted from NetBSD's
header (`q2-tools/data/host/offsets.txt`), 37 names exist in part 3's `struct
fs`; 32 are at the same offset, among them `fs_magic` at 1372,
`fs_old_inodefmt` at 1324 and `fs_state` at 1352. The other five (`fs_time`,
`fs_size`, `fs_dsize`, `fs_csaddr`, `fs_flags`) are NetBSD's newer wide fields
at 1072 to 1096 and 1312, while part 3 names the 4.4BSD fields of that name at
their old offsets; both exist in a `makefs` image. The `struct fs` is 1,380
bytes against 1,376 only through a one-byte trailing member that rounds up. So
the structures the allocator works on match what the tools of part 2 accept in
the fields UFS1 uses.

**Open, and not in part 3:** three fields that a `makefs` image carries and that
part 3's structure does not name are `fs_id` (8 bytes at 144), `fs_maxbsize`
(860, 4096 in the image) and `fs_sblockloc` (1000, 8192 in the image), plus the
64-bit copies of time, size and free-space counters (the image holds
`fs_size` 2048 in both widths). An image from part 3's `ffs_mkfs` leaves them
zero. Whether `fsck_ffs` and Linux accept that, nobody has tried. Nobody has
let the allocator's `ffs_mkfs` **write** an image and given it to `fsck_ffs`
at all: part 3 chose a 1 MB pseudo cylinder (instead of the 32 KB `makefs`
writes) and said whether `fsck_ffs` and `makefs` images agree with it "is
question 2's to check"; part 2 checked only what `makefs` writes. This is open
(section 5).

Byte order is consistent: part 3 keeps fields in host order and runs the same
suite on a little-endian host and on MVS with identical output; part 2 shows
that on MVS the on-disk big-endian words are the native ones. So the allocator
needs no swapping on MVS, and host tools (`ufsd-utils`) swap.

### 3.5 Summary of the contradictions

| # | Where | Finding | Resolution |
|---|---|---|---|
| 1 | part 3 section 7 | "one record per block means fragment size 4096" | wrong inference, 3.1; fragment size 1024 stays; B pays in time |
| 2 | part 3 section 5 | volume sizes are raw track bytes | recomputed with BDAM capacity, 3.3; 11 to 14 % fewer groups, same conclusions |
| 3 | `ufsdisk-spec.md` 2.4 | blocks per track differ from part 1's probe | not changed here; to be replaced by measured values |
| 4 | part 3 section 7 and part 2 | part 3 left the 1 MB pseudo cylinder to part 2; part 2 tested only what `makefs` writes; `ffs_mkfs` also leaves `fs_id`, `fs_maxbsize`, `fs_sblockloc` zero | open, 3.4 and section 5 |
| 5 | part 1 and part 3 | a block buffer absorbs B's read-modify-write (part 1), is in no storage figure (part 3) | open, 3.2 |
| 6 | `plan-2.0.md` B.3 | puts the superblock at byte 8192 and says it is recognised by the magic, without saying where the magic is; it is at byte 9564 (superblock + 1372), not at 8192 | plan text to be completed with the next plan change |

## 4. Defaults

| | Default | From the numbers |
|---|---|---|
| BDAM record | 4096 bytes, one per block | part 1: A needs a channel-program layer and loses 25 to 33 % of a track at 1 KB records (all three devices) and 10 to 17 % at 2 KB (3380, 3390); B loses 0 against format 1 |
| block size | 4096 | unchanged from format 1; 8 KB gains 1 to 2 points of space and costs 4 KB more fixed storage and a larger group block (part 3) |
| fragment size | **1024** | part 3: 24 to 32 % less space than format 1 on source trees, 512 gives another 4 to 7 points, 2048 gives back 9 to 18 points, 4096 is format 1 again; part 2 verified exactly 4096/1024 against all tools; with B a fragment does not cost a record or capacity (3.1) |
| cylinder group | **16 MB** (16,384 fragments) | part 3: the group block is 3,072 bytes; one block holds up to 23 MB at one inode per 4 KB and a 16 MB group still fits at one inode per 2 KB; against 8 MB, half the groups and 216 instead of 281 bytes per MB when every group is stored; against 24 MB, the same storage with no room left for more inodes. On BDAM capacity: 17 groups on a 3350, 33 on a 3380 |
| pseudo cylinder | 1 MB, chosen by UFSFMT | part 3: with the 32 KB cylinders `makefs` writes, a group is 11 MB and every-group storage 401 instead of 216 bytes per MB on a 3350; **subject to the check in section 5** |
| inode density | one per 8,192 bytes | not asked; part 3's assumption, 1.7 % of the disk against 3.2 % at one per 4,096 |
| group cache | bounded; four groups per mount, or one pool for all mounts | part 3 section 6: transfers fall by a factor of 4.6 from one to four cached groups; 64 mounts x 4 groups = 1.15 MB |
| code page of an inode | 32-bit CCSID in bytes 120 to 123, 0 = system default | part 2 (d); bytes 4 to 7 are the fallback |

**What 512-byte fragments would need.** They save 4 to 7 points more on small
files. With B they cost no record capacity, but they shrink the largest group
(13 MB instead of 23 MB at one inode per 4 KB), raise every-group storage from
216 to 374 bytes per MB on a 3350 and double the bitmap; none of that was
tried against the tools. Not the default; open to a later release.

## 5. Open points and limits

From part 1:

- **One emulated CPU, no device time.** The guest is CPU bound (71 to 76 % of
  elapsed). On a real device a read-modify-write of one record costs a
  revolution; B's fragment update would be worse than measured, A's separate
  requests worse as well. Not measured, and not relevant on Hercules.
- Whether a block buffer removes the read half of B's fragment update, and how
  often UFS1 writes fragments at all, depends on the allocator and the design,
  not on this measurement.
- Only the 3350 was timed; the 3380 and 3390 only by capacity; the 3330 and
  3375 not at all. Parallel I/O from several address spaces was not measured.
- The host was shared (load average 4.8 to 9.1 on 4 CPUs): read differences
  below about 25 % as none.
- `EXCP` against the access method (BX against B, 1.34 to 1.95 times) is an
  engineering result, not a format question; it needs UFSD to build channel
  programs from the DEB's extents. Not examined for authorization or recovery.

From part 2:

- **Only a 2 MiB image, one group, 4096/1024.** Several groups, other block
  sizes (the reader requires 4096), a triple indirect block and sizes above
  4 GiB were not built or read.
- **`makefs` is the MirBSD/Debian fork** of NetBSD's tool; `fsck_ffs` and Linux
  accepted its output. An image **UFSD** writes is untested (plan B.7). The
  fork writes two in-core pointers (`fs_csp`, `fs_maxcluster`) as host-order
  bytes, so images are not byte-reproducible; UFSD must not copy them.
- The format 1 refusal rests on the zero boot area. A UFS1 image with boot code
  there is refused with another `TYPE=`, and only a first word `0002 FFFD` would
  be taken for format 1. A boot block written by a BSD tool was not tried; the
  plan's fallback in B.3 costs nothing.
- Code page in bytes 120 to 123: `fsck_ffs` and Linux keep it; FreeBSD and
  OpenBSD tools were not available and not checked. Names stay as UFSD receives
  them (EBCDIC bytes on the host).
- Linux was mounted read-only only.

From part 3:

- **Spike code.** Left out and therefore in no number: cluster maps, quotas,
  credentials and the root bypass of `minfree`, rotational layout, soft
  updates, snapshots, truncate to a non-zero length. A production allocator is
  larger by that; no figure is claimed. `ffs_mapsearch` scans bits without
  lookup tables; its speed is unmeasured.
- **cc370 assembler error** on `ffsmkfs.c`: written as one function (about 5 KB
  of code) `ffs_mkfs` does not assemble ("Addressability error - no active USING
  covers the operand's section"); split into four functions it does. The cause
  was not isolated; a synthetic function of 5,700 assembler lines did assemble.
  Reproduce with `cc370 -O1 -std=gnu99 -DFFS_MONOLITH -c ffsmkfs.c` in
  `q3-size/`. Code taken from BSD sources contains long functions; expect the
  same trap.
- The MVS control suite had to be cut down (an earlier larger run ended S322;
  cc370 code runs 200 to 400 times slower than the host build under Hercules).
- Space figures are modelled, not measured on a real UFSD disk: format 1 as
  4096-byte blocks and 64-byte directory entries; no fast symlinks in the trees.
- Group size limits come from the spike's own `ffs_mkfs`, device geometry from
  published models.
- No consistency check on MVS: UFS1 without soft updates needs `fsck_ffs` after
  a crash, and `fsck_ffs` runs on the host. Format 1 has UFSD's own
  `REBUILD` of the free list. A UFS1 equivalent (the independent checker of part 3's test suite is a
  start) is production work and is in no estimate here.

From the combination (section 3):

- An image written by part 3's `ffs_mkfs` (1 MB pseudo cylinder, 16 MB groups,
  the newer superblock fields zero) against `fsck_ffs` and Linux (3.4, #4). If a tool rejects the pseudo geometry, the fallback is the
  geometry `makefs` writes; the cost is small with a bounded cache (3350 at BDAM
  capacity: 10,644 bytes for one cached group instead of 9,620, 24 groups of
  11 MB instead of 17; 3380: 47 instead of 33).
- A pseudo cylinder of 1 MB (256 blocks) is not a whole number of tracks on a
  3380 (10 blocks) or 3390 (12 blocks). Irrelevant for single-record requests;
  it matters only if UFSD later reads a whole track in one chain.
- Records per track of the 3330 and 3375 (3.3).
- The line for `upload-image.sh` in "Repeating" of part 2, named as missing when
  this document was ordered, is present on `main` (`q2-tools/RESULT.md`,
  line 397, since the part was merged). Nothing was changed there.

## 6. Recommendation

**UFS1, with one BDAM record per 4096-byte block, 4096/1024, 16 MB groups.**

For it:

1. The tools exist and work (part 2): `makefs` writes the image, `fsck_ffs`
   checks it, Linux and Sleuth Kit read it; the same bytes read on MVS with
   plain loads. An image that UFSD writes and `fsck_ffs` calls clean is a
   stronger test than any checker of our own. The fallback has none of this.
2. The allocator is small and correct on both sides (part 3): 16,984 bytes,
   9,620 bytes per mount, identical on the host and under cc370 on MVS.
3. B makes the format need nothing new in the I/O layer (part 1) and loses no
   capacity against format 1; fragments give 24 to 32 % less space on small
   files.
4. UFSD 1.6 refuses the data set cleanly; no change to format 1 is needed.

Against it, in the order that matters:

1. **UFSD-written images are unproven.** The first step of the production
   work should be cheap: let the allocator's `ffs_mkfs` write an image in the
   16 MB / 1 MB layout and run it through `fsck_ffs` and Linux, before the
   storage layer is built (3.4, section 5). If the 1 MB cylinder is refused,
   the `makefs` geometry costs little (section 5).
2. **B pays for updating part of a block**, 0.68 to 0.71 of the same path with
   one record per block, and the whole cost is unmeasured on a device with real
   timing. If sub-block writes dominate in practice, 2 KB records on `EXCP` are
   the fallback inside UFS1, at the price of the channel-program layer (part 1: 0.83 to 0.95 of BX on whole blocks, 1.26
   times on a fragment update, no capacity loss on a 3350, 10 % on a 3380, 17 %
   on a 3390).
3. **The allocator is spike code** and the production one larger by an unknown
   amount; the 11 % growth of the UFSD module is what the spike measured, not
   what production will be. cc370 failed to assemble a long function once.
4. **No consistency check on MVS** after a crash (section 5).

Corrections that follow (not made here): `plan-2.0.md` B.3 (where the magic
is), its open question for B.1, which now has the answers of sections 2 and 4,
and `ufsdisk-spec.md` 2.4 (blocks per track).

The fallback in `plan-2.0.md` (format 1's layout with UFS1's directory entries
and inode, bitmaps, a superblock copy and fast symlinks) is **not recommended**:
it keeps the cost of a format of our own (no host tool reads it, no `fsck`,
no Linux), gives up fragments, and the spike found nothing that makes UFS1
impractical. It stays the fallback if production work finds that UFSD-written
images cannot be made to pass `fsck_ffs` at acceptable cost.

## 7. What was checked for this document

- **Part 1:** `scripts/analyze.py --md` on `data/frag1024/run-*` and
  `data/frag2048/run-*` reproduces every table of the result file; the
  capacity table equals the `PROBE` lines of `data/probe-3350`, `-3380`,
  `-3390`; the six run jobs and the three probe jobs have the numbers named
  above; `bad=0` in all `VERIFY` lines.
- **Part 2:** `data/ufs1-be.img.gz` unpacks to the SHA-256 and CRC-32 in the
  result; `data/host/checks.txt` has the file hashes and CRC-32 values quoted;
  `data/mvs/read-JOB00044` and `imgsum-after-*` have the MVS values and return
  codes 4 (read) and 8 (format 1 control, JOB00043); the console files of
  STC00042 to STC00044 have the messages quoted.
- **Part 3:** `raw/structsizes.txt`, `raw/host-test.txt` (2,825,103 checks),
  `raw/tiny-host.txt` and `raw/tiny-mvs-job.txt` (44,573 checks, 30.97 s batch
  CPU), `raw/format1-map.txt` (module length `0x25B40`, `ufsd#sbl.o` `0x10A8`,
  `ufsd#ino.o` `0x2E4`), `raw/memsize.md`, `raw/group-limits.txt` and
  `raw/waste.md` agree with the result file; the percentages of section 2 were
  recomputed from `raw/waste.md` (24.4, 31.8, 24.2, 7.5, 24.5 % less than format
  1 at 4K/1K).
- **Section 3** adds two cross-checks that are not in the parts (3.3, 3.4):
  part 3's own geometry and storage programs run with the device sizes of
  part 1 (output in `data/bdam-capacity.tsv`: replace the `devs[]` list of
  `q3-size/ffsgeom.c` by the three BDAM sizes of section 3.3, build with
  `gcc -std=gnu99 -O1 ffsgeom.c ffsmkfs.c`, then run `memsize.py` on its
  output), and a comparison of the `offsetof` values of part 3's `struct fs` with
  `q2-tools/data/host/offsets.txt`, and a read of the `fs_id`, `fs_maxbsize`,
  `fs_sblockloc` and 64-bit size words of the image of record.
- No part directory was changed.

## 8. Addendum: step B1 (ufsd#230)

The first thing section 5 and 6 named is done: an image written by the
allocator, in the 16 MB / 1 MB-cylinder layout, is clean under `fsck_ffs` and
mounts read-only on Linux with the same tree, after a run that creates, grows,
truncates and removes files and directories. Neither tool refused the 1 MB
cylinders, so the `makefs` geometry is not needed as a fallback. The allocator
as merged was not clean: six defects in `ffs_mkfs` and `ffs_balloc` (section 3
of [`q4-allocator-check/RESULT.md`](q4-allocator-check/RESULT.md)), fixed in
`q3-size/`. Against it, point 1 of section 6 ("UFSD-written images are
unproven") is now "allocator-written images on the host pass"; an image written
by UFSD on MVS is still the test of `plan-2.0.md` B.7. Row 4 of the table in
3.5 (the pseudo cylinder and the superblock fields `ffs_mkfs` left zero) is
closed by this step; the other rows are unchanged. Section 7's "No part
directory was changed" described this document when it was written; `q3-size/`
has changed since, by the fixes above.

