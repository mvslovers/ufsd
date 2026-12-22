# UFS370 Disk Image Format Specification

**Version 1.2 — December 2026** (checked against ufsd 1.5.2; section 5.4.1 against the source of ufsd 1.7.0)

Complete specification of the UFS370 on-disk format. The format comes
from [ufs370](https://github.com/mvslovers/ufs370) and
[ufs370-tools](https://github.com/mvslovers/ufs370-tools), which are no
longer developed. It is written today by:

- **UFSD** (this repository): the server, and the formatter `UFSFMT`
  (`src/ufsfmt.c`, geometry in `src/ufsfmtg.c`);
- **[ufsd-utils](https://github.com/mvslovers/ufsd-utils)**, whose image
  writer (`pkg/ufs/image.go`) is the reference implementation that
  `UFSFMT` follows byte for byte.

The structure layouts below match `include/ufsd.h`. Where UFSD reads or
writes the format in its own way, a **UFSD implementation note** says so.
This document is sufficient to implement a standalone toolchain (mkufs,
fsck, mount) on macOS, Linux, or any POSIX platform — no MVS dependency
required.

**Changes in 1.2:** symbolic links (type `0xA000`) are described as UFSD 1.7.0
reads and writes them (section 5.4.1); so are the double indirect block and
holes (5.5), directories on the indirect blocks, the `..` entry after a rename
(6), the link count of a directory and a file that outlives its last name (5.1).
The disk format does not change.

**Changes in 1.1:** the free block chain (section 7) is described as
UFSD and `UFSFMT` actually lay it down and read it, including the inode
scan that UFSD falls back on; freed inodes are cleared on disk (section
8); the format algorithm (section 10) follows `UFSFMT`; the mount checks
(section 11) are listed; a block size must be a power of two to mount
(section 2.1).

---

## 1. Overview

UFS370 is a Unix V7-style filesystem originally designed for MVS 3.8j
running on Hercules (S/370 emulation). The on-disk format is stored in
a flat binary image ("BDAM dataset" on MVS, plain file on host systems).

All multi-byte integers are **big-endian** (S/370 native byte order).
All strings are **EBCDIC** on MVS, but a host-side tool would typically
convert to/from ASCII at the I/O boundary.

The image is divided into fixed-size **sectors** (physical blocks).
Sector 0 is the boot block, sector 1 is the superblock, sectors
2..datablock_start-1 are the inode list, and sectors
datablock_start..end are data blocks.

---

## 2. Disk Geometry

### 2.1 Sector Size (Block Size)

The sector size is set at format time and recorded in the boot block.
Valid values:

| Block Size | Inodes/Block | Dirents/Block | Typical Use |
|-----------|-------------|--------------|-------------|
| 512 | 4 | 8 | Minimal, testing |
| 1024 | 8 | 16 | |
| 2048 | 16 | 32 | Medium |
| 4096 | 32 | 64 | **Default of `UFSFMT`, recommended** |
| 8192 | 64 | 128 | Maximum |

`UFSFMT` accepts only the five sizes in the table. The superblock
records the block size only as `blksize_shift` (log2), and UFSD refuses
a mount when `1 << blksize_shift` differs from the block size of the
data set (`UFSD062E`, section 11). A block size that is not a power of
two (1536, 3072, ...) could be formatted by releases before 1.6.0 but
never mounted; `UFSFMT` now refuses it with `UFSFMT01E` before it writes
the disk. (`src/ufsfmtg.c`, `src/ufsfmt.c`, `ufsd_sb_read` in
`src/ufsd#sbl.c`.)

On MVS the block size of the disk is the `BLKSIZE` of the data set: UFSD
takes it from the data set label at open, not from the boot block.

### 2.2 Disk Layout

```
Sector   Contents
------   --------
  0      Boot Block (8 bytes) + Boot Extension (256 bytes)
  1      Superblock (512 bytes)
  2      Inode List start (sector 2 through datablock_start - 1)
  ...    Inode blocks
  N      First data block (sector N = sb.datablock_start_sector)
  ...    Data blocks
  END    Last sector (sector sb.volume_size - 1)
```

### 2.3 Sizing Formulas

Given a raw image of `total_blocks` sectors at `blksize` bytes each:

```
image_size_bytes   = total_blocks × blksize
inode_blocks       = floor(total_blocks / inodes_per_block × inode_pct / 100 + 0.5)
                     minimum 2
datablock_start    = 2 + inode_blocks
total_inodes       = inode_blocks × (blksize / 128)
total_data_blocks  = total_blocks - datablock_start
usable_bytes       = total_data_blocks × blksize
```

### 2.4 MVS DASD Capacity Reference

When allocating a BDAM dataset on MVS, the number of blocks depends on
the DASD device type and block size. This table shows blocks per track
and maximum blocks per single-volume dataset:

| Device | Track Size | Blk 512 | Blk 1024 | Blk 2048 | Blk 4096 | Blk 8192 |
|--------|-----------|---------|---------|---------|---------|---------|
| 3330 | 13,030 | 20 | 13 | 7 | 4 | 2 |
| 3340 | 8,368 | 12 | 8 | 4 | 2 | 1 |
| 3350 | 19,069 | 24 | 16 | 9 | 5 | 3 |
| 3375 | 35,616 | 32 | 22 | 14 | 8 | 5 |
| 3380 | 47,476 | 32 | 24 | 16 | 10 | 6 |
| 3390 | 56,664 | 32 | 27 | 18 | 12 | 7 |

Tracks per cylinder and cylinders per volume vary by device model.
For host-side images, there is no DASD constraint — use any size.

**Recommended host image sizes:**

| Use Case | Image Size | Blocks (4K) | Approx. Usable |
|----------|-----------|-------------|----------------|
| Minimal test | 1 MB | 256 | ~900 KB |
| Small website | 10 MB | 2,560 | ~9 MB |
| Medium project | 50 MB | 12,800 | ~45 MB |
| Large filesystem | 200 MB | 51,200 | ~180 MB |

---

## 3. Boot Block (Sector 0)

### 3.1 Boot Block Header (Offset 0x00, 8 bytes)

```
Offset  Size  Type    Field          Description
------  ----  ------  -----------    -----------
0x00    2     UINT16  type           Filesystem type
0x02    2     UINT16  check          Checksum: ~type (type + check == 0xFFFF)
0x04    2     UINT16  blksize        Physical block size in bytes
0x06    2     UINT16  padding        Alignment (zero)
```

Type values:
- `0x0000` — Raw/unformatted disk
- `0x0001` — Unknown disk type
- `0x0002` — UFS filesystem (**the only valid value for formatted disks**)

Validation: `boot.type + boot.check == 0xFFFF` and `boot.type == 2`.

### 3.2 Boot Block Extension (Offset 0x08, 256 bytes)

Present only on **version 1** disks (version field == 1). On version 0
disks, the area after the 8-byte header is undefined.

```
Offset  Size  Type      Field          Description
------  ----  --------  -----------    -----------
0x08    8     time64_t  create_time    Disk creation time (ms since epoch)
0x10    8     time64_t  update_time    Last update time (ms since epoch)
0x18    1     UINT8     version        Disk format version (0 or 1)
0x19    3     BYTE[3]   unused1        Reserved (zero)
0x1C    4     UINT32    unused2        Reserved (zero)
0x20    224   BYTE[224] unused3        Reserved (zero)
```

Total boot block area: 0x100 (256 bytes). Remainder of sector 0
(up to blksize) is zero-filled.

---

## 4. Superblock (Sector 1, 512 bytes)

```
Offset  Size  Type    Field                   Description
------  ----  ------  --------------------    -----------
0x000   4     UINT32  datablock_start_sector  First data block sector number
0x004   4     UINT32  volume_size             Total sectors on disk
0x008   1     BYTE    lock_freeblock          Free block lock (runtime only)
0x009   1     BYTE    lock_freeinode          Free inode lock (runtime only)
0x00A   1     BYTE    modified                Modified flag (runtime)
0x00B   1     BYTE    readonly                Read-only flag
0x00C   4     time_t  update_time             Update timestamp (V0: seconds since epoch, V1: 0)
0x010   4     UINT32  total_freeblock         Total free data blocks
0x014   4     UINT32  total_freeinode         Total free inodes
0x018   4     time_t  create_time             Create timestamp (V0: seconds since epoch, V1: 0)
0x01C   4     UINT32  nfreeblock              Entries in freeblock[] cache
0x020   204   UINT32[51]  freeblock           Free block cache (sector numbers)
0x0EC   4     UINT32  nfreeinode              Entries in freeinode[] cache
0x0F0   256   UINT32[64]  freeinode           Free inode cache (inode numbers)
0x1F0   4     UINT32  inodes_per_block        Inodes per sector (blksize / 128)
0x1F4   4     UINT32  blksize_shift           log2(blksize)
0x1F8   4     UINT32  ilist_sector            Inode list start sector (always 2)
0x1FC   4     UINT32  unused3                 Reserved (zero)
```

Total: 0x200 (512 bytes). Remainder of sector 1 is zero-filled.

**Note on timestamps:** On version 1 disks (boot extension present),
`update_time` and `create_time` in the superblock are set to 0.
The authoritative timestamps are in the boot extension (64-bit, ms).
On version 0 disks, the superblock timestamps are 32-bit `time_t`
(seconds since Unix epoch), which overflow after year 2106.

**UFSD implementation note (`unused3`, offset 0x1FC):** Although the
format defines this field as reserved/zero, UFSD stores in it the block
number at which its last free block scan (section 7.5) stopped, and
resets it to 0 on `F UFSD,REBUILD`. UFSD never reads the value back:
every scan starts at `datablock_start`. Because the superblock is
written back as a whole, a **non-zero** value can reach disk. A
host-side tool must not assume `unused3 == 0` and should ignore the
field on read.

**UFSD implementation note (stale cache entries):** a pop from either
cache zeroes the slot it took, but `UFSFMT` and ufsd-utils leave the
root directory's block number in `freeblock[nfreeblock]` on a fresh
disk. Only entries below `nfreeblock` / `nfreeinode` are meaningful.

---

## 5. Inodes (Sectors 2 through datablock_start - 1)

### 5.1 On-Disk Inode (128 bytes)

```
Offset  Size  Type       Field      Description
------  ----  ---------  --------   -----------
0x00    2     UINT16     mode       File type + permission bits
0x02    2     UINT16     nlink      Link count (dirs: child count + 2)
0x04    4     UINT32     filesize   File size in bytes
0x08    8     UFSTIMEV   ctime      Creation time
0x10    8     UFSTIMEV   mtime      Modification time
0x18    8     UFSTIMEV   atime      Access time
0x20    9     char[9]    owner      Owner user ID + NUL
0x29    9     char[9]    group      Group name + NUL
0x32    2     UINT16     codepage   Code page (0 = default EBCDIC)
0x34    76    UINT32[19] addr       Block address list
```

Total: 0x80 (128 bytes). Exactly `blksize / 128` inodes per sector.

**Link count (`nlink`).** For a file it is the number of directory entries
that name the inode (hard links). For a directory it is 2 plus the number of
its subdirectories: its own entry in the parent and its `.` make 2, and the
`..` of each subdirectory adds 1. UFSD keeps the count of a directory this way
from release 1.7.0 (`mkdir`, `rmdir` and `rename` of a directory adjust the
parents). The count of a directory is **not enforced on disks written before
1.7.0**: a directory made by an earlier release has the count 2 whatever it
holds. UFSD 1.7.0 raises the count by 1 for each subdirectory made later and
never lowers it below 2, so the count can be lower than 2 plus the
subdirectories. A reader must not rely on it.

**An inode with `mode != 0` and `nlink == 0`** is a file that was removed while
it was still open (UFSD 1.7.0: the inode and its blocks stay until the last
close). It is never a live file: every writer of this format (UFSD, UFSFMT and
`ufsd-utils`) writes a count of 1 or more for an inode that has a name. A scan
that decides which blocks are in use counts such an inode as in use, like any
inode with `mode != 0`, until the last close or until the next read/write mount
of the file system, which frees it (`UFSD160I`, `ufsd_nam_reclaim` in
`src/ufsd#nam.c`). A disk of this release mounts on UFSD 1.6.x: an inode left
there is only counted as in use.

### 5.2 UFSTIMEV — Dual-Format Timestamp (8 bytes)

The 8-byte timestamp field is a **union** supporting two formats:

**Version 1 (legacy):** `UFSTIMEV1`
```
Offset  Size  Type    Field      Description
0x00    4     UINT32  seconds    Seconds since Unix epoch (1970-01-01)
0x04    4     UINT32  useconds   Microseconds (0–999999)
```

**Version 2 (current):** `UFSTIMEV2` = `utime64_t` = `mtime64_t`
```
Offset  Size  Type      Field    Description
0x00    8     uint64_t  value    Milliseconds since Unix epoch (big-endian)
```

**Detection rule:** If the second 32-bit word (offset +4) is less than
1,000,000, it is a V1 timestamp (the useconds field of a valid V1
timestamp is always < 1,000,000). Otherwise, treat the full 8 bytes as
a V2 64-bit millisecond value.

**V1 to V2 conversion:**
```
v2_ms = (uint64_t)v1.seconds × 1000 + v1.useconds / 1000
```

**V2 to V1 conversion:**
```
v1.seconds  = (uint32_t)(v2_ms / 1000)
v1.useconds = (uint32_t)(v2_ms % 1000) × 1000
```

### 5.3 Inode Numbering

- Inode 0: Reserved (never used)
- Inode 1: BALBLK (monument, never used). `UFSFMT` and ufsd-utils fill
  its slot with `0xFF`, so its mode reads `0xFFFF` and no scan takes it
  for free; its `addr[]` entries are `0xFFFFFFFF`, beyond any volume,
  and are ignored.
- Inode 2: **Root directory** (always)
- Inode 3+: Available for allocation

An inode is **free** when its `mode` is 0. Section 8 says how UFSD
keeps that true.

Given an inode number `ino`:
```
sector = ilist_sector + (ino - 1) / inodes_per_block
offset = ((ino - 1) % inodes_per_block) × 128
```

Note: inode numbering is 1-based and there is **no physical slot for
inode 0**. Under the `(ino - 1)` mapping above, inode 1 (BALBLK)
occupies the first 128-byte slot in sector 2 (offset 0), inode 2 (root)
occupies the second slot (sector 2, offset 128), and inode 3 the third
slot (offset 256). The value 0 is never stored on disk — it is the
"no inode" sentinel used in directory entries. (This is consistent with
the formula above and with the reader algorithm in section 11.)

### 5.4 Mode Field (File Type + Permissions)

```
Bits     Mask     Value   Meaning
------   ------   ------  -------
15..12   0xF000           File type
                  0x1000  FIFO (named pipe, BSD extension)
                  0x2000  Character device
                  0x3000  Multiplexed char special (obsolete)
                  0x4000  Directory
                  0x6000  Block device
                  0x7000  Multiplexed block special (obsolete)
                  0x8000  Regular file
                  0xA000  Symbolic link (BSD extension)
                  0xC000  Socket (BSD extension)
8..6     0x01C0           Owner permissions (rwx)
5..3     0x0038           Group permissions (rwx)
2..0     0x0007           Other permissions (rwx)
```

Permission bits use the **standard Unix positions** (owner 8..6, group
5..3, other 2..0), consistent with the `0x01ED` default value below.

Default permission mask: `0755` (octal) = `0x01ED`.

> **UFSD implementation note:** UFSD never interprets the rwx permission
> bits — it only masks `mode & 0xF000` to obtain the file type. The
> permission bits are stored (directories are created `0x41ED`, regular
> files `0x81A4` = `0644`) but not enforced.

### 5.4.1 Symbolic Links

An inode whose type is `0xA000` is a symbolic link. Its data is the **target**,
a path. UFSD (from 1.7.0) makes such an inode as follows:

| Field | Value |
|-------|-------|
| `mode` | `0xA1FF` (`0xA000` + permissions `0777`) |
| `nlink` | 1 |
| `filesize` | the length of the target in bytes, without a terminating NUL |
| `addr[0]` | one data block that holds the target in its first `filesize` bytes; the rest of the block is zero |
| `addr[1..18]` | 0 |
| `owner`, `group` | those of the session that made the link |
| times | the time of creation, in all three |

The target is stored as the client gave it. UFSD neither converts nor checks
it: it need not exist, and it may name the link itself. A relative target is
resolved against the directory that holds the link, an absolute one against
the root of the tree through the mount table, so it may lead out of the
file system that holds the link. A directory entry that names such an inode
is an ordinary entry; nothing in the entry marks a link.

> **UFSD implementation note:** UFSD reads the target only from the block
> `addr[0]`, and only if `filesize` is from 1 to 255 and not larger than a
> block. A link inode with a size of 0 is answered as "not found" (rc 28). A link inode with a larger size,
> with `addr[0]` equal to 0, whose block cannot be read, or whose target holds a
> zero byte, is answered with rc 52 (I/O error): UFSD does not guess at another
> path. UFSD writes a target of at most 253 characters (target and path of one
> request have 254 together). A UFSD of release 1.6.0 or earlier does not know
> the type: it reads such an inode as a regular file of `filesize` bytes and
> does not follow it, so a disk that holds links can still be mounted by it.
> Removing a link frees its inode and its block. Source: `src/ufsd#sym.c`
> (`link_target`, `ufsd_sym_symlink`), `include/ufsd.h` (`UFSD_IFLNK`).

### 5.5 Block Address List (addr[0..18])

| Index | Purpose |
|-------|---------|
| 0–15 | Direct block addresses (16 × blksize bytes) |
| 16 | Single indirect block (points to block of UINT32 addresses) |
| 17 | Double indirect block (points to a block of UINT32 addresses of single indirect blocks; followed by UFSD from 1.7.0) |
| 18 | Triple indirect block (reserved; **not implemented in UFSD**) |

**Maximum file sizes (4096-byte blocks):**

| Addressing | Blocks | Max Size |
|-----------|--------|----------|
| Direct only (addr[0..15]) | 16 | 64 KB |
| + Single indirect | 16 + 1024 | 4.06 MB — UFSD 1.6 and older: effective maximum |
| + Double indirect | + 1,048,576 | 4.00 GB — **UFSD effective maximum from 1.7.0**, capped by the 32-bit `filesize` (4 GB − 1 bytes) |
| + Triple indirect | + 1,073,741,824 | 4.00 TB theoretical (format only; unimplemented in UFSD) |

An indirect block is a sector filled with UINT32 block addresses.
Entries per indirect block: `blksize / sizeof(UINT32)` = `blksize / 4`.

An address value of 0 means "not allocated" (sparse file / hole). UFSD 1.7.0
reads a hole as zeros up to `filesize` and `FTRUNCATE` to a longer size makes
one (the new range takes no block); see also the implementation note below.

Maximum file sizes by block size, with `n = blksize / 4` and
`16 + n + n²` blocks, capped at 4,294,967,295 bytes (UFSD 1.7.0):

| Block size | Blocks | Max size | UFSD 1.6 and older |
|-----------|--------|----------|--------------------|
| 512 | 16,528 | 8,462,336 bytes (8.07 MB) | 73,728 bytes |
| 1024 | 65,808 | 67,387,392 bytes (64.3 MB) | 278,528 bytes |
| 2048 | 262,672 | 537,952,256 bytes (513 MB) | 1,081,344 bytes |
| 4096 | 1,049,616 | 4,294,967,295 bytes (cap) | 4,259,840 bytes |
| 8192 | 4,196,368 | 4,294,967,295 bytes (cap) | 16,908,288 bytes |

> **UFSD implementation note (1.7.0):** UFSD reads and writes the direct
> (addr[0..15]), single-indirect (addr[16]) and double-indirect (addr[17])
> blocks, files and directories alike, through one block map
> (`src/ufsd#bmp.c`). The triple-indirect slot addr[18] is reserved by
> the format and never followed; a logical block past the double-indirect
> range is "no space" (return code 44) on write and a hole on read.
>
> - **Remove, truncation:** `ufsd_bmap_free_from` gives back every block
>   from a logical index on, with the single and double indirect blocks
>   that become empty. Removing a file or a directory and opening an
>   existing file for write (which empties it) free the whole map. It
>   reads every indirect block it will give back before it frees the
>   first one, so an unreadable indirect block changes nothing.
> - **Allocation** is all or nothing: when the volume is full or an I/O
>   fails while an indirect chain is built, every block the call took is
>   given back.
> - **Errors:** an indirect block that cannot be read is return code 52
>   (I/O error) in FREAD and FWRITE, not a short read.
> - **The 32-bit `filesize`:** FWRITE refuses a write that would pass
>   4 GB − 1 as a whole (return code 44, before it takes a block).
>
> **UFSD 1.6 and older** never followed addr[17]: block resolution
> returned 0 for any logical block beyond the single-indirect range, so
> a file written by another tool (or by UFSD 1.7.0) that uses the
> double-indirect block is **silently truncated on read**, the read
> stopping at that apparent hole. Their free block scan (7.5) does not
> mark the double-indirect block or the blocks behind it as used and can
> hand them out again. A disk with such a file must not be mounted by
> UFSD 1.6 or older. The disk format (format 1) does not change.

---

## 6. Directory Entries (64 bytes)

```
Offset  Size  Type     Field          Description
------  ----  -------  -----------    -----------
0x00    4     UINT32   inode_number   Inode number (0 = free/deleted entry)
0x04    60    char[60] name           Filename + NUL (max 59 chars)
```

Total: 0x40 (64 bytes). Entries per block: `blksize / 64`.

Directory data blocks contain a flat array of these entries. An entry
with `inode_number == 0` is free and can be reused.

Every directory contains at least two entries:
- `.` (self, points to own inode)
- `..` (parent, points to parent inode; root's `..` points to itself)

`.` and `..` are the first and the second entry of the first block of the
directory (`addr[0]`), and nothing removes them. When a directory changes its
parent (`rename`, UFSD 1.7.0), its `..` entry is rewritten in place to the
inode number of the new parent, and the link counts of both parents change
(5.1).

> **UFSD implementation note:** From 1.7.0 UFSD reads and writes the blocks
> of a directory through the same block map as a file (`src/ufsd#dir.c`,
> `src/ufsd#bmp.c`): direct, single and double indirect. A directory grows
> by one block when no entry is free, and the limits are those of a file
> (5.5). At a block size of 4096, the 1040 blocks of the direct and the
> single indirect blocks hold 66,560 entries. Lookup, add and remove walk
> the blocks from the first one: they stay linear. UFSD 1.6 and older used
> `addr[0..15]` only, so a directory held at most `16 × blksize / 64`
> entries, `.` and `..` included (1024 at a block size of 4096), and a
> directory written by another tool that uses its indirect block was not
> read past `addr[15]`.

### 6.1 Path Resolution

Paths are `/`-separated. Resolution starts at the root inode (2) for
absolute paths, or at the session's current working directory inode
for relative paths. Each component is looked up by scanning directory
entries (linear search). `UFS_NAME_MAX` = 59 characters.
`UFS_PATH_MAX` = 256 characters. (The UFSD client library sends a path
of at most 255 characters; see the _UFSD Reference_, "Limits".)

---

## 7. Free Block Management

Free blocks are managed as in Unix V7: a cache of up to 51 block numbers
in the superblock, and a **chain** of free-list blocks on disk that
refills it.

### 7.1 Superblock Free Cache

`sb.freeblock[0..nfreeblock-1]` holds up to 51 free block numbers. A
block is allocated by popping the **last** entry
(`freeblock[--nfreeblock]`), so the cache is a stack.

`sb.total_freeblock` is the count of free data blocks on the whole
disk, not only those in the cache.

### 7.2 Chain Block Format

A chain block is a free data block whose first 208 bytes hold the next
batch of free block numbers, in the same shape as the cache:

```
Offset  Size  Type       Field       Description
------  ----  ---------  ---------   -----------
0x00    4     UINT32     nfreeblock  Number of entries (1..51)
0x04    204   UINT32[51] freeblock   Free block numbers
```

The rest of the block is zero. `freeblock[0]` of each batch is the next
chain block, and it is also a free block in its own right.

### 7.3 Allocation Algorithm

```
1. block = sb.freeblock[--sb.nfreeblock]
2. If sb.nfreeblock == 0:
     read block; if it is a valid chain block, copy its nfreeblock and
     freeblock[] into the cache
3. return block        (the chain block itself is handed out as data)
```

The block taken last from a batch, `freeblock[0]`, is the next chain
block. Its contents are copied into the cache before the caller gets
the block and overwrites it.

A `freeblock[0]` of 0 is the **end-of-list mark**: the batch is the last
one and no chain block follows. V7's `mkfs` writes it into the last chain
block; UFSFMT does not (the `freeblock[0]` of its last chain block is a
block that was never written and reads as a chain with count 0).

> **UFSD implementation note (chain validation):** UFSD accepts a chain
> block only when `1 <= nfreeblock <= 51` and every entry is below
> `volume_size`. Anything else counts as a broken chain, and UFSD falls
> back on the scan of section 7.5. The last block of a disk whose free
> list fits entirely in the superblock is no chain block, and the scan
> takes over when that one is popped.
>
> **UFSD implementation note (end-of-list mark):** a popped 0 is not
> handed out; UFSD refills the cache by the scan of section 7.5 and pops
> again. The scan and a free into an empty cache (7.4) both leave a 0 at
> `freeblock[0]`, so only a chain block the formatter wrote is ever read
> as a chain. Without the mark, the lowest free block of the disk ends a
> scanned cache, and on a formatted disk that block can still be an
> intact chain block whose entries are in use by now (ufsd#171).

> **UFSD implementation note (mount, ufsd#201):** a read/write mount whose
> superblock list has entries and no end mark (`nfreeblock > 0`,
> `freeblock[0] != 0`) runs the scan of section 7.5 once and writes the
> superblock (`ufsd_sb_mount_check` in `src/ufsd#sbl.c`, called from
> `ufsd_disk_mount_dyn`): the work of `F UFSD,REBUILD`, then UFSD158I. The
> next mount finds the mark and does nothing. A read-only mount never
> scans or writes; an empty list is left to the first allocation. A scan
> that fails writes nothing (UFSD159W) and the disk still mounts. UFSFMT
> does not write the mark, so the first read/write mount of a new disk
> scans once, too.

### 7.4 Deallocation

Push the freed block number onto the superblock cache:
```
1. If sb.nfreeblock < 51:
     sb.freeblock[sb.nfreeblock++] = freed_block
2. Else:
     write sb.freeblock[] to freed_block (it becomes a chain block)
     sb.nfreeblock = 1
     sb.freeblock[0] = freed_block
```

> **UFSD implementation note:** UFSD does **not** implement step 2. On
> free-cache overflow (`nfreeblock == 51`) it drops the block number,
> but still counts it in `total_freeblock`. The block is found again by
> the next scan (section 7.5), not by a remount. UFSD therefore only
> *consumes* chain blocks and never *produces* them: chain blocks exist
> on disk only where the formatter wrote them.
>
> A free into an empty cache (`nfreeblock == 0`) first stores the
> end-of-list mark (`freeblock[0] = 0`, `nfreeblock = 1`) and then
> pushes the block: a freed block holds file data and must not be read
> as a chain block when it is popped last (7.3).

### 7.5 UFSD: The Free Block Scan

When the cache is empty on entry to an allocation, or the chain block
in step 2 of 7.3 is not valid, UFSD rebuilds the cache by scanning the
disk (`sb_scan_refill` in `src/ufsd#sbl.c`):

1. Mark blocks 0 and 1 and every inode-list block as used.
2. Read every inode from 1 to the last slot of the inode list. An inode
   with `mode == 0` and `nlink == 0` is free and skipped. For every
   other inode (an inode with `mode != 0` and `nlink == 0`, a file that was
   removed while open, included; see 5.1), mark its `addr[0..15]`, its single indirect block
   `addr[16]`, and every entry of that indirect block as used. From
   1.7.0 also its double indirect block `addr[17]`, each single indirect
   block listed in it, and every entry of those (`mark_inode_blocks`).
   Entries of 0 or not below `volume_size` are ignored.
3. Store the end-of-list mark (`freeblock[0] = 0`) and fill the cache
   above it, ascending from `datablock_start`, with the first (up to 50)
   blocks that are not marked. When none is found the cache stays empty.

The scan believes only the inode list **on disk**. Blocks that UFSD has
handed out but not yet written into an inode on disk are marked as well
(UFSD 1.5.2, ufsd#169):

- the block just popped in step 1 of 7.3, when the pop emptied the
  cache;
- the blocks of the file being written, held in its in-memory inode,
  including the entries of its indirect blocks. For that reason UFSD
  writes a new indirect block (zeroed) to disk before it allocates the
  first block it points to.

A scan that cannot read an indirect block gives up and leaves the cache
empty, so the allocation fails with "no space" rather than hand out a
block that may be in use.

`F UFSD,REBUILD` runs the same scan unconditionally, for both caches
(section 8), and writes the superblock only if the block scan succeeded.

The scan does not recompute `total_freeblock`; that count is kept only
by allocation and deallocation.

---

## 8. Free Inode Management

`sb.freeinode[0..nfreeinode-1]` caches up to 64 free inode numbers and
is popped from the end, like the block cache. There is no chain: when
the cache is empty, the inode list is scanned linearly for inodes with
`mode == 0`, and the first (up to 64) refill the cache.
`sb.total_freeinode` counts the free inodes of the whole disk; UFSD's
scan reads the whole inode list (skipping inode 1) and, when it finds
any, sets `total_freeinode` to the number it found.

> **UFSD implementation note (freed inodes are cleared):** since UFSD
> 1.5.1 (ufsd#130), removing a file or directory writes its inode back
> as 128 zero bytes before the number is pushed onto the cache. If the
> cache is full the number is dropped, and the scan finds the inode
> again by `mode == 0`. UFSD 1.5.0 and earlier did not clear the inode,
> so an inode dropped on overflow was lost for good; neither a scan nor
> `F UFSD,REBUILD` finds such an inode, and only a new format recovers
> it.

---

## 9. Multi-Disk and Mounting

> **Scope:** This section describes *runtime* mount and configuration
> behavior — **not** the on-disk format. The disk layout in sections 3–8
> is independent of how a system discovers and mounts images. The
> original ufs370 conventions are kept for reference; the current MVS
> server (UFSD) uses a different scheme, documented alongside each.

### 9.1 DD Name Convention

**ufs370 (legacy):** disks were referenced by fixed DD names `UFSDISK0`
through `UFSDISK9` (maximum 10 disks), with `UFSDISK0` as the root.

**UFSD (current):** UFSD supports up to **16** mounted filesystems
(`UFSD_MAX_DISKS`). It does not use fixed `UFSDISK` DDs; instead it
allocates each dataset dynamically via **DYNALLOC (SVC 99)**, generating
sequential DD names of the form `UFDnnnnn` (`UFD00001`, `UFD00002`, …).
The root filesystem is `disks[0]`, taken from the parmlib `ROOT`
statement and mounted on `/`.

### 9.2 Configuration (parmlib, not fstab)

**ufs370 (legacy):** additional mounts were listed in `/etc/fstab` on
the root disk (one `ddname=NAME  path  type` entry per line).

**UFSD (current):** UFSD does **not** read `/etc/fstab`. Mounts are
configured in a PARMLIB member `SYS1.PARMLIB(UFSDPRMx)` (or `SYS2`, per
the standard PARMLIB search order), read via `DD:UFSDPRM` at startup.
The member uses keyword statements; comments are `/* … */` blocks or a
line starting with `#`:

```
ROOT   DSN(UFSD.ROOT)       BLKSIZE(4096)
MOUNT  DSN(HTTPD.WEBROOT)   PATH(/wwwroot) MODE(RO)
MOUNT  DSN(USER.HOME)       PATH(/u/USER)  MODE(RW) OWNER(USER)
```

A single `ROOT` statement declares the root dataset (mounted RW at `/`),
and each `MOUNT` statement adds a filesystem (`DSN`, `PATH`, optional
`MODE(RO|RW)` defaulting to `RO`, optional `OWNER`). The mount-point
directory is created automatically on the appropriate parent filesystem
if it does not already exist.

### 9.3 Host-Side Mounting

For a host-side tool, multi-disk support means: open multiple image
files, mount each on a path in a virtual directory tree. The root
image provides `/`, additional images mount on subdirectories.

---

## 10. Creating a Disk Image

This is the algorithm of `UFSFMT` (`src/ufsfmt.c`, geometry in
`src/ufsfmtg.c`), which produces images byte-compatible with ufsd-utils
(`pkg/ufs/image.go`, `func Create`). A host-side tool that follows it
writes the same bytes.

### 10.1 Geometry

```
inodes_per_block = blksize / 128
inode_blocks     = max(2, round(total_blocks / inodes_per_block × inode_pct / 100))
inode_slots      = inode_blocks × inodes_per_block
datablock_start  = 2 + inode_blocks
data_blocks      = total_blocks - datablock_start        (at least 1)
blksize_shift    = log2(blksize)
```

`inode_pct` is the `INODES` parameter of `UFSFMT`: 1.0 to 50.0, default
10.0. It is a percentage of the blocks that would give every block its
own inode, not of the volume. `round` is round-half-up, computed in
this order (as `math.Round` in image.go). `UFSFMT` needs at least 8
blocks.

**Free block cache and root block.** The cache is seeded with the first
`min(51, data_blocks)` data blocks, ascending: `freeblock[i] =
datablock_start + i`. The root directory's block is then popped off the
top, so

```
nfreeblock      = min(51, data_blocks) - 1
root_block      = freeblock[nfreeblock]       (datablock_start + 50 when
                                                data_blocks >= 51)
total_freeblock = data_blocks - 1
```

The popped value stays in `freeblock[nfreeblock]` (see the note in
section 4).

**Free inode cache.** Slots 0 and 1 of the first inode block (inodes 1
and 2) are taken, so

```
freeinode       = 3, 4, 5, ...   (min(64, inode_slots - 2) entries)
nfreeinode      = min(64, inode_slots - 2)
total_freeinode = inode_slots - 2
```

### 10.2 The Order of the Writes

`UFSFMT` writes the boot block **last**. Until then sector 0 is zero,
and an interrupted format leaves a data set that UFSD will not mount
and `UFSFMT` will format again without `FORCE`.

1. **Fill:** zero the primary extent of the data set, block by block;
   the number of blocks written is `total_blocks`. `UFSFMT` stops with
   `UFSFMT24E` at 1,048,576 blocks, a safeguard of the program, not a
   limit of the format.
2. **Inode list:** sectors 2 to `datablock_start - 1`, all zero, except
   slots 0 and 1 of sector 2 (inodes 1 and 2), which are filled with
   `0xFF`.
3. **Free block chain:** the blocks from `datablock_start +
   min(51, data_blocks)` to the end are written into chain blocks
   (section 7.2) of up to 51 entries, ascending. The first chain block
   is stored in `datablock_start`, which is `freeblock[0]` of the
   superblock cache; each following one is stored in the lowest block
   (`freeblock[0]`) of the batch before it. The last batch may hold
   fewer than 51 entries. A disk whose free list fits in the superblock
   gets no chain block.
4. **Root directory:** read sector 2 back, set slot 1 (inode 2) to zero
   and then:
   - `mode = 0x41ED` (directory + 0755)
   - `nlink = 2`
   - `filesize = 128` (2 × 64-byte entries)
   - `addr[0] = root_block`
   - `ctime/mtime/atime = now` (V2, milliseconds)
   - `codepage = 0`
   - `owner` = the owner given to the formatter, NUL-padded, all-NUL
     when none was given (which means *unowned*)
   - `group` = likewise

   and write the root directory block: entry 0 `inode=2, name="."`,
   entry 1 `inode=2, name=".."` (the root is its own parent), the rest
   zero. Names are EBCDIC.
5. **Superblock** at sector 1, from the geometry: `datablock_start`,
   `volume_size = total_blocks`, the lock, modified and read-only bytes
   0, `update_time = create_time = 0`, the counts and caches of 10.1,
   `inodes_per_block`, `blksize_shift`, `ilist_sector = 2`.
6. **Boot block** at sector 0 — the commit point:
   ```
   bytes 0–1:    0x0002                    (UFS type)
   bytes 2–3:    0xFFFD                    (~0x0002)
   bytes 4–5:    blksize (big-endian)
   bytes 6–7:    0x0000                    (padding)
   bytes 8–15:   create_time (time64, ms since epoch, big-endian)
   bytes 16–23:  update_time (same as create_time)
   byte  24:     0x01                      (version = 1)
   bytes 25–end: 0x00
   ```

> **UFSD implementation note:** directories that UFSD itself creates
> at runtime — e.g. auto-created mount points via its internal
> `mkdir_p` — inherit `owner`/`group` from the directory they are
> created in, so a mount point carries the same owner as the rest of the
> parent filesystem. An empty owner is inherited as empty and means
> *unowned*; nothing substitutes a value for it. Neither field is read
> by any permission check — write access is decided by the mount's
> `OWNER()`.

---

## 11. Reading a Disk Image

```
1. Open image file
2. Read sector 0 → validate boot.type == 2, boot.type + boot.check == 0xFFFF
3. blksize = boot.blksize
4. Check boot extension version (byte 0x18)
5. Read sector 1 → superblock
6. inodes_per_block = sb.inodes_per_block (or blksize / 128)
7. Root inode = inode 2 at sector 2, offset 128
8. Resolve paths by scanning directory entries
9. Read file data via inode addr[] (direct + indirect)
```

> **UFSD implementation note (mount checks):** on MVS the block size
> comes from the data set label (the DCB after OPEN), not from the boot
> block. UFSD then refuses the mount when
> - the boot block's `type` is not 2 or `type + check` is not `0xFFFF`
>   (`UFSD044E`), or
> - the superblock fails any of: `volume_size != 0`,
>   `2 <= datablock_start < volume_size`, `inodes_per_block != 0`,
>   `blksize_shift != 0`, `1 << blksize_shift ==` the block size of the
>   data set, `nfreeblock <= 51`, `nfreeinode <= 64`,
>   `ilist_sector == 2` (`UFSD062E`, then `UFSD124E`).
>
> The superblock check is what refuses a data set whose `BLKSIZE`
> differs from the block size it was formatted with.

---

## 12. Character Encoding

All strings on disk are in **EBCDIC** (IBM Code Page 037 or 273).
A host-side tool must convert:
- Filenames: EBCDIC ↔ ASCII/UTF-8
- File content: depends on file type (binary files: no conversion;
  text files: EBCDIC ↔ ASCII line-by-line)

EBCDIC newline is `0x15` (NL) or `0x25` (LF). The UFS370 FTPD
performs EBCDIC↔ASCII conversion for TYPE A (text) transfers.

The inode `codepage` field (offset 0x32) can indicate a specific code
page. Value 0 means default (system EBCDIC).

---

## 13. Byte Order Summary

**Everything is big-endian.** All UINT16, UINT32, and time64_t values
are stored in S/370 native byte order (most significant byte first).
A host-side tool on x86/ARM must byte-swap all multi-byte fields.

---

## 14. Differences from Unix V7

| Feature | Unix V7 | UFS370 |
|---------|---------|--------|
| Block size | 512 fixed | 512–8192, configurable |
| Inode size | 64 bytes | 128 bytes |
| Dirent size | 16 bytes (14-char names) | 64 bytes (59-char names) |
| Timestamps | 32-bit seconds | 8-byte union (V1: sec+usec, V2: 64-bit ms) |
| Owner/Group | UID/GID (numeric) | 8-char string names |
| Code page | n/a | UINT16 per inode |
| Boot extension | n/a | 256-byte version/timestamp block |
| Free block chain | In superblock | In superblock + chain blocks (same as V7) |
| Symbolic links | n/a | Supported (BSD extension, mode 0xA000; UFSD from 1.7.0, section 5.4.1) |

---

## Appendix A: C Structure Quick Reference

```c
/* Boot Block (8 bytes) */
struct ufs_boot {
    UINT16  type;       /* 0x0002 = UFS */
    UINT16  check;      /* ~type         */
    UINT16  blksize;    /* block size    */
    UINT16  padding;
};

/* Boot Extension (256 bytes, version >= 1) */
struct ufs_boot_ext {
    time64_t create_time;   /* ms since epoch */
    time64_t update_time;
    BYTE     version;       /* 0 or 1         */
    BYTE     unused1[3];
    UINT32   unused2;
    UINT32   unused3[56];
};

/* Superblock (512 bytes) */
struct ufs_superblock {
    UINT32  datablock_start_sector;
    UINT32  volume_size;
    BYTE    lock_freeblock;
    BYTE    lock_freeinode;
    BYTE    modified;
    BYTE    readonly;
    UINT32  update_time;        /* V0 only, V1 = 0 */
    UINT32  total_freeblock;
    UINT32  total_freeinode;
    UINT32  create_time;        /* V0 only, V1 = 0 */
    UINT32  nfreeblock;
    UINT32  freeblock[51];
    UINT32  nfreeinode;
    UINT32  freeinode[64];
    UINT32  inodes_per_block;
    UINT32  blksize_shift;
    UINT32  ilist_sector;       /* always 2 */
    UINT32  unused3;
};

/* Inode (128 bytes) */
struct ufs_dinode {
    UINT16   mode;
    UINT16   nlink;
    UINT32   filesize;
    UFSTIMEV ctime;     /* 8 bytes: V1={sec,usec} or V2=time64 */
    UFSTIMEV mtime;
    UFSTIMEV atime;
    char     owner[9];  /* EBCDIC + NUL */
    char     group[9];  /* EBCDIC + NUL */
    UINT16   codepage;
    UINT32   addr[19];
};

/* Directory Entry (64 bytes) */
struct ufs_dirent {
    UINT32  inode_number;   /* 0 = free */
    char    name[60];       /* EBCDIC + NUL, max 59 chars */
};

/* Timestamp Union (8 bytes) */
union ufs_timeval {
    struct { UINT32 seconds; UINT32 useconds; } v1;  /* usec < 1000000 */
    uint64_t v2;  /* milliseconds since epoch */
};
```

---

## Appendix B: Host-Side FUSE Mount Sketch

A FUSE filesystem driver for macOS/Linux would:

1. Open the image file as a flat binary
2. Parse boot block → get blksize
3. Parse superblock → get geometry
4. Implement FUSE callbacks:
   - `getattr`: read inode, return stat
   - `readdir`: scan directory data blocks
   - `read`: resolve inode addr[] → read data blocks
   - `write`: allocate blocks, update inode
   - `mkdir/rmdir/unlink`: manipulate directory entries + inodes
5. Convert EBCDIC filenames to UTF-8 at the FUSE boundary
6. Optionally convert file content (text mode vs binary mode)

The `codepage` field in each inode indicates which EBCDIC variant to
use for that file's content. Code page 0 = system default.
