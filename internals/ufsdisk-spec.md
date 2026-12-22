# UFS370 Disk Image Format Specification

**Version 1.0 — March 2026**

Complete specification of the UFS370 on-disk format as implemented in
[ufs370](https://github.com/mvslovers/ufs370) and
[ufs370-tools](https://github.com/mvslovers/ufs370-tools).
Sufficient to implement a standalone toolchain (mkufs, fsck, mount)
on macOS, Linux, or any POSIX platform — no MVS dependency required.

---

## 1. Overview

UFS370 is a Unix V7-style filesystem originally designed for MVS 3.8j
running on Hercules (S/370 emulation). The on-disk format is stored in
a flat binary image ("BDAM dataset" on MVS, plain file on host systems).

All multi-byte integers are **big-endian** (S/370 native byte order).
All strings are **EBCDIC** on MVS, but a host-side tool would typically
convert to/from ASCII at the I/O boundary.

The image is divided into fixed-size **sectors** (physical blocks).
Sector 0 is the boot block, sector 1 is the superblock, sectors 2..N
are the inode list, and sectors N+1..end are data blocks.

---

## 2. Disk Geometry

### 2.1 Sector Size (Block Size)

The sector size is set at format time and recorded in the boot block.
Valid values:

| Block Size | Inodes/Block | Dirents/Block | Typical Use |
|-----------|-------------|--------------|-------------|
| 512 | 4 | 8 | Minimal, testing |
| 1024 | 8 | 16 | Default (FORMAT tool) |
| 2048 | 16 | 32 | Medium |
| 4096 | 32 | 64 | **Recommended for 3390** |
| 8192 | 64 | 128 | Maximum |

`UFSFMT` accepts only the five sizes in the table. The superblock
records the block size only as `blksize_shift` (log2), and UFSD refuses
a mount when `1 << blksize_shift` differs from the block size of the
data set (`UFSD062E`). A block size that is not a power of two (1536,
3072, ...) could be formatted by releases before 1.5.3 but never
mounted; `UFSFMT` now refuses it with `UFSFMT01E` before it writes the
disk (`src/ufsfmtg.c`, `src/ufsfmt.c`).
The recommended size for modern use is **4096 bytes**.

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
format defines this field as reserved/zero, UFSD reuses it at runtime as
a free-block scan cursor. Because the superblock is written back as a
whole 512-byte block, a **non-zero** value can reach disk. A host-side
tool must not assume `unused3 == 0` and should ignore the field on read.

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
- Inode 1: BALBLK (monument, never used)
- Inode 2: **Root directory** (always)
- Inode 3+: Available for allocation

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

### 5.5 Block Address List (addr[0..18])

| Index | Purpose |
|-------|---------|
| 0–15 | Direct block addresses (16 × blksize bytes) |
| 16 | Single indirect block (points to block of UINT32 addresses) |
| 17 | Double indirect block (reserved; **not implemented in UFSD**) |
| 18 | Triple indirect block (reserved; **not implemented in UFSD**) |

**Maximum file sizes (4096-byte blocks):**

| Addressing | Blocks | Max Size |
|-----------|--------|----------|
| Direct only (addr[0..15]) | 16 | 64 KB |
| + Single indirect | 16 + 1024 | 4.06 MB — **UFSD effective maximum** |
| + Double indirect | + 1,048,576 | 4.00 GB (format only; unimplemented in UFSD) |
| + Triple indirect | + 1,073,741,824 | 4.00 TB theoretical (format only; unimplemented in UFSD) |

An indirect block is a sector filled with UINT32 block addresses.
Entries per indirect block: `blksize / sizeof(UINT32)` = `blksize / 4`.

An address value of 0 means "not allocated" (sparse file / hole).

> **UFSD implementation note:** UFSD reads and writes only direct
> (addr[0..15]) and single-indirect (addr[16]) blocks. The addr[17] and
> addr[18] slots are reserved by the format but never followed, so the
> effective maximum file size under UFSD is **4.06 MB** (16 direct +
> 1024 single-indirect blocks at 4 KB). A file written by another
> format-compliant tool that uses double- or triple-indirect blocks is
> **silently truncated on read** by UFSD: block resolution returns 0 for
> any logical block beyond the single-indirect range, and the read stops
> at that apparent hole.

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

### 6.1 Path Resolution

Paths are `/`-separated. Resolution starts at the root inode (2) for
absolute paths, or at the session's current working directory inode
for relative paths. Each component is looked up by scanning directory
entries (linear search). `UFS_NAME_MAX` = 59 characters.
`UFS_PATH_MAX` = 256 characters.

---

## 7. Free Block Management

Free blocks are managed via a **chained free-block list** rooted in
the superblock's `freeblock[]` cache.

### 7.1 Superblock Free Cache

`sb.freeblock[0..nfreeblock-1]` contains up to 51 free block numbers.
When a block is needed, pop from this cache. When empty, the first
entry in the cache points to a **chain block** on disk containing the
next batch.

### 7.2 Chain Block Format

A chain block has the same structure as the first 208 bytes of the
superblock's free area:

```
Offset  Size  Type       Field       Description
------  ----  ---------  ---------   -----------
0x00    4     UINT32     nfreeblock  Number of entries (max 51)
0x04    204   UINT32[51] freeblock   Free block numbers
```

`freeblock[0]` is the next chain block. When `nfreeblock` entries are
consumed, read the block at `freeblock[0]` to refill the cache.

### 7.3 Allocation Algorithm

```
1. If sb.nfreeblock > 0:
     block = sb.freeblock[--sb.nfreeblock]
     return block
2. Else:
     chain_block = sb.freeblock[0]
     read chain_block into buffer
     copy buffer's freeblock[] and nfreeblock into sb
     goto step 1
```

A `freeblock[0]` of 0 is the **end-of-list mark**: the batch is the last
one and no chain block follows. V7's `mkfs` writes it into the last chain
block; UFSFMT does not (the `freeblock[0]` of its last chain block is a
block that was never written and reads as a chain with count 0).

> **UFSD implementation note (end-of-list mark):** a popped 0 is not
> handed out; UFSD refills the cache by a scan of the inode list for
> unreferenced blocks (`sb_scan_refill` in `src/ufsd#sbl.c`) and pops
> again. The scan and a free into an empty cache (7.4) both leave a 0 at
> `freeblock[0]`, so only a chain block the formatter wrote is ever read
> as a chain. The scan puts the end mark first and then up to 50 blocks;
> when it finds none the cache stays empty. Without the mark, the lowest
> free block of the disk ends a scanned cache, and on a formatted disk
> that block can still be an intact chain block whose entries are in use
> by now (ufsd#171).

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
> free-cache overflow (`nfreeblock == 51`) it simply drops the freed
> block (leaked until the next remount or a REBUILD scan) instead of
> spilling the cache into a chain block. UFSD therefore only *consumes*
> V7 chain blocks — refilling the superblock cache when it empties (see
> 7.3) — and never *produces* them. Chain blocks exist on disk only if
> they were created at format time by `mkufs`.
>
> A free into an empty cache (`nfreeblock == 0`) first stores the
> end-of-list mark (`freeblock[0] = 0`, `nfreeblock = 1`) and then
> pushes the block: a freed block holds file data and must not be read
> as a chain block when it is popped (7.3).

> **UFSD implementation note (mount, ufsd#201):** a read/write mount whose
> superblock list has entries and no end mark (`nfreeblock > 0`,
> `freeblock[0] != 0`) runs the scan once and writes the superblock
> (`ufsd_sb_mount_check` in `src/ufsd#sbl.c`, called from
> `ufsd_disk_mount_dyn`): the work of `F UFSD,REBUILD`, then UFSD158I. The
> next mount finds the mark and does nothing. A read-only mount never
> scans or writes; an empty list is left to the first allocation. A scan
> that fails writes nothing (UFSD159W) and the disk still mounts. UFSFMT
> does not write the mark, so the first read/write mount of a new disk
> scans once, too.

---

## 8. Free Inode Management

Similar to free blocks. `sb.freeinode[0..nfreeinode-1]` caches up to
64 free inode numbers. Unlike blocks, there is no chain — when the
cache is empty, the inode list is scanned linearly for `mode == 0`
entries to refill.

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

## 10. Creating a Disk Image (Host-Side Algorithm)

### 10.1 Phase 1: Zero-Fill

Create a file of `total_blocks × blksize` bytes, all zeros.

### 10.2 Phase 2: Write Boot Block

At sector 0:
```
bytes 0–1:   0x0002                    (UFS type)
bytes 2–3:   0xFFFD                    (~0x0002)
bytes 4–5:   blksize (big-endian)
bytes 6–7:   0x0000                    (padding)
bytes 8–15:  create_time (time64, ms since epoch, big-endian)
bytes 16–23: update_time (same as create_time)
byte  24:    0x01                      (version = 1)
bytes 25–255: 0x00                     (reserved)
```

### 10.3 Phase 3: Write Superblock

Calculate:
```
inode_blocks = max(2, round(total_blocks / inodes_per_block × inode_pct / 100))
datablock_start = 2 + inode_blocks
total_inodes = inode_blocks × inodes_per_block
total_data_blocks = total_blocks - datablock_start
```

Write 512 bytes at sector 1 with the `ufs_superblock` structure.
Set `update_time = 0`, `create_time = 0` (version 1 uses boot extension).

### 10.4 Phase 4: Write Inode Blocks

For each inode block (sectors 2 through datablock_start - 1):
- Fill with 0xFF (marks uninitialized)
- For each inode slot: clear to 0x00 (marks as free, `mode == 0`)
- Exception: inode 0 and inode 1 remain 0xFF (reserved)

### 10.5 Phase 5: Build Free Block Chain

Starting from `datablock_start`, build the chain:
1. Fill `sb.freeblock[]` with up to 51 block numbers
2. For remaining blocks: write chain blocks (each containing up to 51
   pointers, with `freeblock[0]` pointing to the next chain block)
3. Update `sb.total_freeblock` and `sb.nfreeblock`

### 10.6 Phase 6: Create Root Directory

1. Allocate inode 2 (root) from free inode cache
2. Allocate one data block for the root directory
3. Write root inode:
   - `mode = 0x41ED` (directory + 0755)
   - `nlink = 2`
   - `filesize = 128` (2 × 64-byte entries)
   - `addr[0] = allocated_block`
   - `ctime/mtime/atime = now` (time64 format)
   - `owner` = the owner given to the formatter, all-NUL when none was
     given (which means *unowned*)
   - `group` = likewise, all-NUL when none was given
   - (UFSD note: directories that UFSD itself creates at runtime — e.g.
     auto-created mount points via its internal `mkdir_p` — inherit
     `owner`/`group` from the directory they are created in, so a mount
     point carries the same owner as the rest of the parent filesystem.
     An empty owner is inherited as empty and means *unowned*; nothing
     substitutes a value for it. Neither field is read by any permission
     check — write access is decided by the mount's `OWNER()`.)
4. Write root data block:
   - Entry 0: `inode=2, name="."`
   - Entry 1: `inode=2, name=".."` (root parent is itself)
5. Write back superblock (freeblock/freeinode caches updated)

### 10.7 Phase 7: Verify

Read back boot block, superblock, and root inode. Verify checksums,
counts, and root directory structure.

---

## 11. Reading a Disk Image (Host-Side Algorithm)

```
1. Open image file
2. Read sector 0 → validate boot.type == 2, boot.check == ~type
3. blksize = boot.blksize
4. Check boot extension version (byte 0x18)
5. Read sector 1 → superblock
6. inodes_per_block = sb.inodes_per_block (or blksize / 128)
7. Root inode = inode 2 at sector 2, offset 128
8. Resolve paths by scanning directory entries
9. Read file data via inode addr[] (direct + indirect)
```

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
| Symbolic links | n/a | Supported (BSD extension, mode 0xA000) |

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
