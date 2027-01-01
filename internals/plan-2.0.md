# UFSD 2.0 — a filesystem for Unix on MVS 3.8j

Status: **plan**, December 2026. Tracking issue: #204.

UFSD is the filesystem server of MVS 3.8j. Its disks are BDAM data sets, and
any address space can reach them: FTPD, HTTPD, mvsMF and batch programs share
one tree. This plan turns UFSD into a filesystem that a Unix layer can sit on
without bringing a filesystem of its own:

- POSIX-style requests: rename, links, symbolic links, chmod, chown, utime,
  truncate, statfs;
- files and directories of practical size;
- names of up to 255 characters, in a proven disk format (4.4BSD UFS1);
- Unix permissions that are actually enforced, against an identity the caller
  cannot forge;
- callers that need no APF authorization.

The work comes in four steps. Step A changes no disk format and is built first.
Steps A, B and C all ship as UFSD 2.0.0: there is no release 1.6.0 or 1.7.0 in
between (board, 2026-12-22). Step D waits for a Unix layer that wants it.

| Step | Content | Disk format | Release |
|---|---|---|---|
| A | New requests, double indirect blocks, larger directories | unchanged | 2.0.0 |
| B | Disk format 2 is 4.4BSD UFS1, after a spike; UFSFMT writes format 2 by default | new | 2.0.0 |
| C | SVC transport replaces the SSI; identity from the caller's ACEE; permissions; file locks; 64 mounts | unchanged by C | 2.0.0 |
| D | mount, unmount and the mount list as requests | unchanged | after 2.0.0, on demand |

The disk format today is described in [`ufsdisk-spec.md`](ufsdisk-spec.md)
(called *format 1* below). Section numbers in this plan refer to it.

---

## Step A — requests and sizes on format 1 (2.0.0)

Nothing in step A changes what is on disk, so a disk written by 2.0.0 still
mounts on 1.5.x, with one exception named under A.2.

### A.1 New requests

Function codes continue the existing numbering in `include/ufsd.h`. Every
request takes paths relative to the session's working directory, like the
existing ones, and returns `rc` and `errno` the same way.

| Code | Request | libufs | Semantics |
|---|---|---|---|
| `0x0025` | `FTRUNCATE` | `ufs_ftruncate(fp, length)` | Set the size of an open file. Shrinking frees the blocks past `length`; growing leaves a hole that reads as zeros. |
| `0x0034` | `RENAME` | `ufs_rename(ufs, old, new)` | Rename within one filesystem. An existing `new` that is a file is replaced; a directory is replaced only when empty. Across mounts: `EXDEV`. A directory moved to another parent gets its `..` rewritten and both parents' `nlink` adjusted. Moving a directory below itself: `EINVAL`. |
| `0x0035` | `LINK` | `ufs_link(ufs, old, new)` | Hard link: a second directory entry for the inode of `old`, `nlink` + 1. Not for directories (`EPERM`). Across mounts: `EXDEV`. |
| `0x0036` | `SYMLINK` | `ufs_symlink(ufs, target, path)` | Create an inode of type `0xA000` whose data is the target string. The target is not checked. |
| `0x0061` | `READLINK` | `ufs_readlink(ufs, path, buf, size)` | Return the target of a symbolic link. |
| `0x0062` | `LSTAT` | `ufs_lstat(ufs, path, out)` | `STAT` without following a final symbolic link. |
| `0x0063` | `UTIME` | `ufs_utime(ufs, path, atime, mtime)` | Set access and modification time. |
| `0x0064` | `STATFS` | `ufs_statfs(ufs, path, out)` | Block size, total, free blocks, total and free inodes, maximum name length, mount flags of the filesystem that holds `path`. |

`CHMOD` and `CHOWN` are reserved now (`0x0065`, `0x0066`) and implemented in
step C, together with the permission checks that give them meaning.

**Symbolic links in path resolution.** Every request that takes a path follows
symbolic links in all components but the last; the last is followed except by
`LSTAT`, `READLINK`, `REMOVE`, `RENAME` and `SYMLINK`. A relative target is
resolved against the link's directory, an absolute one against the root of the
tree, and it may cross mounts. After 8 links in one resolution the request
fails with `ELOOP`. Each link costs one block read; the resolution keeps no
cache.

**Hard links and remove.** `REMOVE` already decrements `nlink` and frees the
inode only at zero (`src/ufsd#fil.c`), so nothing changes there. A file that is
still open when its last name goes keeps its blocks until the last close;
this is new and needs an in-core open count per inode.

### A.2 Double indirect blocks

`addr[17]` has been reserved for a double indirect block since the format was
written (section 5.5). UFSD will now follow it for read, write, truncate,
remove and the free block scan:

| Block size | Single indirect (today) | With double indirect |
|---|---|---|
| 1 KB | 272 KB | 64 MB |
| 4 KB | 4.06 MB | 4 GB (capped by the 32-bit `filesize`) |
| 8 KB | 16.1 MB | 4 GB (capped by the 32-bit `filesize`) |

A disk keeps format 1. A **file** larger than the single indirect range is
the exception mentioned above: UFSD 1.5.x and older read it only up to that
range. The release notes say so, and `ufsd-utils` learns to read the double
indirect block in the same release.

The free block scan (section 7.5) and `REBUILD` must mark the double indirect
block, each of its single indirect blocks and every entry of those as used.
Test case: a file that crosses the boundary, then a scan, then no block given
out twice.

### A.3 Larger directories

A directory today uses its 16 direct blocks only: 1,024 entries at 4 KB
(section 6). Directories will use the single indirect block exactly as files
do, which allows about 66,000 entries per directory at 4 KB. Lookup stays
linear; directories that large are rare enough not to need an index.

### A.4 Done when

- Each request has a host test and an MVS test with the error cases
  (`ENOENT`, `EEXIST`, `EXDEV`, `ENOTEMPTY`, `ELOOP`, `EISDIR`, `ENOTDIR`).
- A 100 MB file can be written, read back, compared, truncated and removed,
  and a scan afterwards finds every block free that should be.
- `ufsd-utils` reads files with double indirect blocks and symbolic links.
- The User's Guide, the Reference and `ufsdisk-spec.md` describe all of it.

---

## Step B — disk format 2: 4.4BSD UFS1 (2.0.0)

Format 2 is the **4.4BSD Fast File System in its UFS1 form**, the format
FreeBSD and NetBSD still read and write, stored big-endian. We do not design
a format of our own. UFS1 is published (McKusick, Joy, Leffler and Fabry,
*A Fast File System for UNIX*, 1984, and the 4.4BSD sources), it has been in
service for four decades, and it brings what format 1 lacks:

- inodes of 128 bytes with numeric uid and gid and a 64-bit size;
- 12 direct block pointers plus single, double and triple indirect blocks;
- directory entries of variable length with names of up to 255 characters;
- free space kept in **bitmaps per cylinder group** instead of a chain, so
  no block can be handed out twice by a damaged list;
- **copies of the superblock** in every cylinder group;
- **fragments**, so a small file does not take a whole block;
- **short symbolic links stored in the inode** ("fast symlinks").

It also gives us tools we did not write. NetBSD's `makefs` writes big-endian
UFS1 images, `fsck_ffs` checks them, and Linux mounts them read-only. An image
that UFSD wrote and `fsck_ffs` calls clean is a stronger test than any checker
of our own could be.

The 4.4BSD code is under the BSD licence. Where UFSD takes code from it, for
example the block allocator, the file names its origin and the repository
lists it among its third-party content.

### B.1 The spike comes first

Three questions decide whether UFS1 is practical under MVS. A spike answers
them with measurements before any production code is written:

1. **BDAM and fragments.** UFS1 addresses fragments (for example 1 KB
   fragments of a 4 KB block). Either a physical BDAM record is one fragment,
   and a block read is a chain of records in one `EXCP`, or a record is one
   block and writing a fragment means reading, changing and writing the block.
   Measure both on Hercules: blocks per second for sequential and random
   reads and writes, against format 1 with the same block size.
2. **Tools and byte order.** Create a big-endian UFS1 image with `makefs`,
   check it with `fsck_ffs`, mount it read-only on Linux. Then load the same
   bytes into a BDAM data set unchanged and read the superblock, the root
   directory and one file from MVS with a test program.
3. **Size.** Build the allocation part (cylinder group selection, block and
   fragment allocation and free, the bitmap updates) with cc370 for MVS and
   record its code size and the storage it needs per mounted filesystem in
   the 24-bit region.

The spike ends with a written result and a recommendation. If UFS1 is not
practical, format 2 falls back to format 1's layout with UFS1's directory
entries and inode, block bitmaps instead of the free chain, a copy of the
superblock and fast symlinks; that fallback is then specified here instead.

### B.2 One storage layer per format

UFSD gets an internal interface between the requests and the disk: lookup,
read and write inode, map a file block, allocate and free blocks and inodes,
read and write directory entries. Format 1 (the V7 layout of
`ufsdisk-spec.md`) and format 2 (UFS1) each implement it, and the requests,
sessions and permission checks above it do not know which one a disk uses.

This is the same seam a Unix kernel calls its VFS. It keeps the requests free
of `if (format == 2)` and leaves room for further filesystems later.

**Decision, 2026-12-24:** the 2.0.0 server carries format 2 only. Format 1 is
taken out of the load module (25,160 bytes less, measured on a throwaway
build; 512 bytes less address space per mount), so the identity work of step C
fits the limit. A format 1 disk is refused at mount with a message that names
UFSMIGR, and is never written; as root it ends the server cleanly. UFSMIGR
(B.6) converts an old disk. The text of this plan that speaks of format 1
working side by side with format 2 describes the interface; the server no
longer implements the format 1 side of it.

### B.3 Telling the formats apart

Format 1 carries its boot block in sector 0 with `type == 2`; UFSD before
2.0.0 refuses everything else with `UFSD044E` (section 11). A UFS1 disk keeps
its boot area unused and its superblock at byte offset 8192. The magic number
`0x00011954` is **not** at the start of the superblock: it is the last field,
`fs_magic`, at superblock offset 1372, so at **byte 9564** of the disk. With
4096-byte BDAM records that is record 2, offset 1372; UFSD reads by byte
offset, so the check does not depend on the block size of the data set. In the
spike image (`internals/spike-ufs1/q2-tools/data/ufs1-be.img.gz`) the word at
9564 is `00 01 19 54` and the bytes at 8192 are zero. The pattern occurs
once more, at byte 17756 (16384 + 1372): the backup superblock of cylinder
group 0, at `fs_sblkno` 16 x 1024. That copy repeats the magic; detection
reads only byte 9564.

UFSD 2.0.0 checks for the format 1 boot block first, only to refuse it with the
UFSMIGR message, then for the UFS1 magic at byte 9564 (`ufsd_fs_detect`). A disk that is neither is refused with
`UFSD044E`, and the message says what was found: the first two halfwords of
the boot block and the word at bytes 9564 to 9567, for example
`UFSD044E ddname: NOT A VALID UFS DISK (TYPE=0000 CHECK=0000, NO UFS1 MAGIC:
BYTES 9564-9567=00000000)`; a block that cannot be read says so instead.

**A UFSD before 2.0.0 refuses format 2, measured.** 1.x takes a disk for format 1 only
when its first word is `0002 FFFD`; it does not know the UFS1 magic. The
refusal was measured on a development build of `main` (at `4c25c92`, before
the storage layer, banner `UFSD 1.6.0-DEV (4C25C92)`), which reads format 1 only
like the 1.5.x line, in a throwaway container,
with the spike's makefs image (2 MiB, 512 records of 4096 bytes) as three data
sets and 64 KiB of zeros as a fourth, each mounted read-only and read/write by `F UFSD,MOUNT` and started as
the root file system:

| boot area of the image | what that build does |
|---|---|
| all zero, as UFSFMT leaves it and `makefs` writes it | `UFSD044E ... (TYPE=0000)`; as root `UFSD061E`, UFSD ends itself |
| 8192 bytes of data (a boot area in use) | `UFSD044E ... (TYPE=BDFD)`; the same |
| first word `0002 FFFD`, the worst case: the boot block of format 1 | taken for format 1, then the superblock check refuses it (`UFSD062E`, `UFSD124E`); as root `UFSD061E` |
| 64 KiB of zeros, no format at all | `UFSD044E ... (TYPE=0000)`; the same |

In every case UFSD went on with its other disks (mount) or ended without an
abend (root), nothing abended, and the data set read back byte-identical (the
SHA-256 of the data set equals the one of the image). The spike's measurement
held. The third row is the only one that rests on something other
than the boot word: the superblock of format 1 is looked for in record 1,
which a UFS1 boot area leaves at zero. No UFSFMT change is needed: UFSFMT
leaves the boot area of a format 2 disk at zero, which a UFSD before 2.0.0 refuses, and a
boot block that a BSD tool writes would have to begin with `0002 FFFD` *and*
leave a valid format 1 superblock in record 1 to be misread. `test/stc/refuse.sh`
repeats the measurement on any build.

### B.4 Names and code pages

Names are stored as UFSD receives them, in EBCDIC. Host tools see the
structure of a UFSD-written image correctly and the names as EBCDIC bytes;
`ufsd-utils` converts them. The format 1 inode's code page field has no place
in UFS1; whether it is kept, for example in the inode's spare words, is part
of the spike's result.

### B.5 UFSFMT

- UFSFMT writes **format 2 by default**.
- Format 1 needs an explicit `FORMAT 1` statement in `SYSIN`. UFSFMT then says
  so in its listing, so a format 1 disk is never written by accident.
- New statements `UID n` and `GID n` set the numeric owner of the root
  directory on format 2. `OWNER` and `GROUP` keep working: on format 1 they
  are stored as today, on format 2 they name that uid and gid in the
  `/etc/passwd` and `/etc/group` UFSFMT writes (C.4).
- Fragment size and the size of a cylinder group get statements of their own,
  with defaults the spike sets.

Built (#237): `FORMAT 1|2`, `UID n`, `GID n`, `FRAGSIZE n` (bytes, default
1024), `GROUPSIZE n` (MB, default 16), and `INODES` as a percentage of the
space (for format 2 an inode is 128 bytes, so 1.5625 is one inode for each 8192
bytes, the default when `INODES` is not given). The writer is `src/ufsfmtf.c`
(portable, host-tested: `TSTUFSFM`, `tools/check-format2.sh`), the statements
are in `src/ufsfmt.c`. A statement of the other format is an error (UFSFMT104E)
and nothing is written: `OWNER` and `GROUP` name users, which format 2 stores as
numbers, so until step C writes `/etc/passwd` and `/etc/group` they belong to
format 1 only. A layout that cannot be written (a group block larger than one
block, more than 32767 inodes in a group, a fragment that is not a power of two
from 512 with at most 8 to a block) is refused before the data set is touched
(UFSFMT105E, UFSFMT102E, UFSFMT103E, UFSFMT01E). The block size of format 2 is
4096 or 8192; `BLKSIZE` keeps its default of 4096. A disk with `FORMAT 1` mounts
read-write; one with the default mounts read-only (UFSD164I) until the write
side of format 2 is built.

### B.6 ufsd-utils

`ufsd-utils` reads and writes both formats. `create` writes format 2 by
default and takes `--format 1`. A new `convert` command copies a format 1
image into a new format 2 image: names unchanged, owners mapped through a
`passwd` file, timestamps converted. Converting happens on the host because it
needs a second image anyway.

**UFSMIGR** (MVS, batch) does the same on the system, for an installation
that has no host to convert on. It is its own load module, not part of the
server, and runs without the server from the LINKLIB of the release. It reads
the format 1 disk only, never writes it, and copies into a format 2 data set
that UFSFMT made. Owner and group names become uid and gid as in
`ufsd-utils convert`; names without an entry are all listed before the first
write; a target that already holds files is refused. The old disk stays as it
is, which is the way back to the previous release.

Built (#324): `src/ufsmigr.c` (the job step: SYSIN `CHECK`, `NOBODY`, `QUIET`,
`VERBOSE`, `HELP`; DDs `SOURCE`, `TARGET`, optional `PASSWD` and `GROUP`),
`src/ufsmgrs.c` (the reader of format 1, read only, with no part of the server's
removed storage layer), `src/ufsmgri.c` (the names), `src/ufsmgrc.c` (plan and
copy). The target is written through `ufsd_fs_*` with the format 2 modules of
the server linked in, so what UFSFSCK checks afterwards is what the server
makes. The target must be empty but for the `/etc` UFSFMT writes; a source
`/etc` joins it, a source `passwd` or `group` there stops the run. The walk is
one pass that only looks (names, counts, room) and a second one that writes;
link counts come from the names found, not from the source. Return codes 0, 4
(objects left out, times after 2038), 8 (refused, nothing written), 12 (a read
or write failed). A small disk runs in the default region of 512 KB (measured, 412 KB of it, with a source of 6 MB;
the stack is set to 64 KB with `@@STKLEN`); the sample job asks for 2 MB, for the
tables of a disk with many files. Tests: `TSTUFSMG` (host), `test/stc/migrate.sh` (a
throwaway container, with `test/stc/f1cmp.py` as the reader that shares nothing
with the program).

### B.7 Done when

- UFSD 2.0.0 mounts format 2 disks and refuses format 1 disks, naming UFSMIGR, without writing them.
- A UFSD that has no format 2 refuses a format 2 data set (measured with the
  tree before step B, UFSD044E).
- An image written by UFSD on MVS, downloaded unchanged, passes `fsck_ffs`
  after a test run that creates, grows, truncates, renames and removes files
  and directories.
- An image made by `makefs` mounts on UFSD and lists the same tree.
- A format 1 image converted by `ufsd-utils convert` or by UFSMIGR mounts and
  lists the same tree, and UFSFSCK reports nothing.
- The upgrade from 1.x (stop, install, UFSFMT, UFSMIGR, UFSFSCK, PARMLIB, start,
  and the way back with the unchanged old disk) is played through in a throwaway
  container and written down in the book.

---

## Step C — SVC transport and permissions (2.0.0)

### C.1 Why the SSI goes

Today a client reaches UFSD through `IEFSSREQ` (subsystem `UFS1`). That call
requires an APF-authorized caller, and many clients authorize themselves at
run time to make it. A caller that can do that can do anything, so UFSD could
never enforce a permission: it has to believe whatever identity the client
claims (#67).

An SVC is the one MVS entry that an **unauthorized** problem-state program can
use to reach code running in supervisor state. UFSD 2.0.0 installs its own SVC
and **removes the SSI**: one entry, one place to check.

### C.2 The SVC

- **Number 238.** The slot is checked at start: it must still hold the
  invalid-SVC entry point, otherwise UFSD refuses to start rather than take a
  slot another product holds. The number is a start parameter (`SVC=238`) for
  sites that use 238 themselves.
- The STC loads the SVC routine into CSA, stores its entry into the SVC table
  in key 0, and restores the original entry at stop **and** in its ESTAE.
- **Type 3**, so it may issue `WAIT` and `POST`. It runs in the caller's
  address space.
- The caller issues the SVC with R1 pointing to the request parameter list in
  its own storage. The layout is the present `UFSSSOB`, so libufs changes only
  its transport, not its requests.

What the routine does, in order:

1. **Copy the parameter list in, in the caller's key.** Every fetch from and
   every store into caller storage uses the caller's storage key from
   `TCBPKF` (`MVCK`, or `SPKA` around the move), never key 0. Otherwise an
   unauthorized caller could have UFSD read or overwrite storage it may not
   touch. This includes the 4 KB transfer buffer `buf_ptr`.
2. **Validate lengths** (`data_len` at most 256, `buf_len` at most 4096)
   before any move.
3. **Stamp the identity** (C.3) into the request. The caller never supplies
   it.
4. **Queue the request** for the server, `WAIT` on the caller's ECB, then copy
   the result back in the caller's key.

An **authorized** caller is one whose job step is APF-authorized
(`JSCBAUTH`), or which issued the SVC in supervisor state or with a key from 0
to 7. Only authorized callers may use the requests that act for someone else
or change the server: `SETUSER`, `MOUNT`, `UNMOUNT` and the operator requests.

### C.3 Identity

Each session carries a **uid**, a primary **gid** and up to 16 supplementary
gids.

- **Unauthorized caller:** the SVC routine takes the user id from the ACEE of
  the caller's address space (`ASXBSENV`; MVS 3.8j has no `TCBSENV`, its TCB
  ends at X'128') and UFSD maps it through `/etc/passwd`. A caller without an
  ACEE, or with a user id that has no entry, runs as `nobody` (uid and gid
  65534). The owner name of the session is the user id of the ACEE in any case.
- **Authorized caller:** may set uid, gid and the supplementary groups of its
  session with `SETUSER`. This is how FTPD, HTTPD and a Unix kernel act for a
  user they have signed on themselves. Until it calls `SETUSER` an
  authorized caller is `nobody`: its ACEE is not read, because `ASXBSENV` is one
  slot of the address space that every thread of an authorized server may swap
  (the S0C4 of ufsd#10), and the routine does not follow a pointer another task
  can free.

### C.4 `/etc/passwd` and `/etc/group`

They live in the root filesystem and use the Unix format:

```
/etc/passwd   name:x:uid:gid:comment:home:shell
/etc/group    name:x:gid:member,member,...
```

- `name` matches the MVS user id without regard to case, so `ibmuser` in
  `/etc/passwd` is `IBMUSER` in the ACEE.
- UFSD reads both files at start and on `F UFSD,REFRESH`, not per request. The
  table lives in UFSD's private storage: 1,024 users and 256 groups at most.
  The files are found as a client would find them, through the mount table:
  `/etc` of the root, or a filesystem mounted at `/etc`. The root is read-only
  for clients once UFSD is up (AP-3a), so a read-write mount at `/etc` is how
  an administrator edits them on a running server.
- When the files are missing, every unauthorized caller is `nobody` and UFSD
  says so at start. When a line is malformed, UFSD names the file and the
  line and skips it.
- UFSFMT writes a minimal `/etc/passwd` and `/etc/group` (root, `nobody`, the
  owner given to it) when it formats a root filesystem in format 2.

### C.5 Permission checks

One function, called at one place in the request dispatcher before any
request runs, decides every check. A request that needs a check it does not
get fails closed. The rules are the POSIX ones:

- **uid 0** passes every check except execute on a file with no execute bit
  at all.
- Otherwise the owner bits apply if the uid matches, else the group bits if
  the primary or a supplementary gid matches, else the other bits.
- Every directory on the path needs **search** (`x`).
- Read and write on a file need `r` and `w`; listing a directory needs `r`.
- Create, remove and rename need `w` and `x` on the parent directory; with
  the sticky bit (`/tmp`), removing and renaming also need ownership of the
  entry or the directory.
- `CHMOD`: owner or uid 0. `CHOWN`: uid 0 only. A change of group by the
  owner, to a group the owner belongs to, is allowed.
- New files and directories get the session's uid, the parent directory's
  gid, and the mode asked for minus the session's create mask
  (`ufs_set_create_perm`, a umask).
- The setuid, setgid and sticky bits are stored and returned. UFSD runs no
  programs; what setuid means is up to the layer that does.

The mount option `OWNER(user)` of `UFSDPRM` stays, as a coarse limit on top of
the permission bits. On format 2 disks it is no longer needed.

### C.6 File locks

Advisory locks on whole files, in the manner of `flock()`:

| Code | Request | libufs | Semantics |
|---|---|---|---|
| `0x0026` | `FLOCK` | `ufs_flock(fp, op)` | `op` is shared, exclusive or unlock, with or without waiting. A conflicting lock without waiting fails with `EWOULDBLOCK`. |

- A lock belongs to an open file of a session. It is released when that file
  is closed, when the session ends, and when the client's address space ends,
  so a client that abends cannot leave a file locked.
- Locks are advisory: a client that does not ask for one is not stopped.
- A waiting request does not block the server: it is parked and resumed when
  the lock is released.
- Byte-range locks (`fcntl`) are not part of 2.0.0. They come when a client
  needs them.
- As built (#290): a held lock is two flag bits of the file table entry and the
  lock table holds only the requests that wait, 16 at most, because each parked
  request keeps one of the 32 request blocks in common storage and the requests
  that unlock must still find one (the 17th waiting call is answered
  `UFSD_RC_NOREQ`). Nothing in the server tells it that a client's address space
  has ended, so it looks at the owners of the sessions (`ufsd_sess_cleanup`, the
  test of `SESSIONS PRUNE`) when a lock conflicts, before it refuses or parks,
  and every 5 seconds while a request is parked. A parked request of a client
  that has ended is dropped without a post and its request block goes back to the
  pool. `FLOCK` reads and writes no disk block, so a parked request holds no
  cylinder group and no indirect buffer.

### C.7 Mounts

The limit of 16 mounted filesystems, the root included, rises to 64, the
number of sessions: `UFSD_MAX_DISKS` is 64, and the member may hold 63 `MOUNT`
statements (`UFSD_CFG_MAX_MOUNTS`, one less, so that the root and the
statements fill the table; at 16 the 16th statement was read and its mount
failed). A mounted format 1 filesystem costs 912 bytes, so 64 of them cost
58,368; a format 2 one adds at most 4,096, and its cylinder groups come from
the one cache of all mounts, so 64 of them cost 320,512 and the cache (Memory
budget). The table of mounts (`disks[]` and `mountpt[]`, 16 bytes an entry, from
`sizeof` by cc370) is 1,024 bytes inside the `UFSD_STC` that `main()` holds.

`UFSDPRM` was read into a stack local that was 3,064 bytes at 16 mounts and
would be 12,088 at 64, and no stack frame may pass 4 KB. `UFSD_CONFIG` is now 72
bytes (the root, the two buffer bounds, a count and a pointer), and the `MOUNT`
statements are one heap table that grows 8, 16, 32, 63 entries as they are read
(188 bytes each, 11,904 asked for at the limit) and is freed before the first
request. A refused statement takes no entry; no storage ends the start with
`UFSD107E`. The largest frame of the server is now 1,312 bytes (`main()`, with
the table of mounts); it was 3,376, `ufsd_ufs_init`.

Measured (throwaway container, `test/stc/mount64.sh`; 63 data sets of 1 to 2 MB,
the odd ones format 2 with groups of 1 MB, `CGBUF(4)`): the server's own mount
function called 64 times in a batch step took 122,880 bytes of the free private
area (30 pages, 1,951 bytes a mount on average, the cache of 4 groups included),
1,260 bytes of the TIOT and 96 bytes of LSQA for each DEB (6,048 for 63); all of
it comes back at the unmount. Disks of a few megabytes have 2 to 4 groups, so
the format 2 fixed part is a quarter of the 4,096 the budget keeps for a large
disk. Started with a parmlib of the root and 63 mounts, UFSD says
`UFSD040I 64 FILESYSTEM(S) MOUNTED`, a file of 5,000 bytes and a directory on
every mount read back as the mount's own, and still do after a stop and a start.
The root needs a free inode for each mount point it holds.

### C.8 Memory

The numbers, measured and limited, are in **Memory budget** below. What step
C adds to it: 72 bytes of identity (uid, gid, 16 groups, a count and a source)
in each session slot and 16 (the user id of the ACEE and a flag) in each request
block, the user and group tables, the lock state, and the SVC routine in CSA (4,096 bytes at most; the SSI router, 28,240 bytes of CSA
today, goes).

### C.9 What clients must do

- Relink with libufs 2.0.0. The library issues the SVC instead of
  `IEFSSREQ`. Its function calls are unchanged; new ones are added.
- A client that authorized itself only to reach UFSD no longer needs to.
- A client acting for other users (FTPD, HTTPD, mvsMF) calls `SETUSER` with
  the identity it signed on, and is told by `EACCES` when that user may not
  do what was asked.
- A client linked with an older libufs finds no subsystem `UFS1`, so it fails
  cleanly at session open rather than doing anything wrong. UFSD 2.0.0 and
  the products that link libufs are released together.

### C.10 Done when

- An unauthorized program, not linked `AC(1)`, opens a session, reads a file
  it may read and is refused one it may not.
- An unauthorized program that passes an address it may not access gets an
  `0C4` in its own task, and UFSD keeps running (measured with a key 8 caller
  pointing into key 0 storage).
- A `SETUSER` from an unauthorized caller fails with `EPERM`.
- The SVC slot is restored after a stop, after an abend of the server, and
  after a cancel (measured each time).
- A security review of the SVC routine has been done and its findings
  addressed.

## Memory budget (2.0.0)

UFSD runs on systems with a few MB of main storage, and storage is the first
requirement of this plan. This section fixes what 2.0.0 may cost, in bytes,
next to what UFSD costs today. **Every PR of step B and C quotes the output of
`tools/mem-budget.py --peaks --check` against it, and QA checks the quote.**

**Ist** is `main` at `7755f3eb388dd30fd77901db43a560279ea6be93` (`BASE_COMMIT` in
`tools/mem-budget.py`): all of step A, `FTRUNCATE` (#214) included, and the
first code of step B (reading format 2, #233, and the shared group cache, #254).
2.0.0 ships A, B and C together, so no tag stands for the Ist. The script's
`BASE_UFSD` and `BASE_LIBUFS` are the lengths of this commit, measured on it
(199,048 and 26,816 bytes).

The code limits are absolute, not a delta over this commit. Since 2.1.0 they
are **196,608** bytes for the UFSD module (`LIMIT_UFSD`) and **32,768** for
libufs (`LIMIT_LIBUFS`), see below. For 2.0.0, the board's fixed upper bound for
the UFSD module was 233,472 bytes (set on 2026-12-23, lowered on 2026-12-24;
see "Rules", 1); `LIMIT_UFSD` was that figure until S3, 225,280 from S3 and
192,512 from S4. It is a total and does not move with the base commit, so the
step B code that the commit already holds (#233, #254) is inside it and not
counted twice. At the base 34,424 bytes were left for the rest of steps B and C
(233,472 - 199,048 = 34,424). libufs in 2.0.0: the allowance of 25,000 + 4,096
that the plan set at `b6cce58`, moved only by what `FTRUNCATE` added (measured
the same way at `829b404`, the commit before its merge: 26,384; libufs +432), so
29,096 + 432 = 29,528. If the base moves, measure the new commit the same
way and replace the Ist column, the SHA here and the three base lines in the
script together; the limits change only with a decision recorded here.

**Both code limits raised for 2.1.0 (#645, board, 2027-01-01).** The reason is
the four calls that open and remove relative to an open directory:
`ufs_ldiropen`, `ufs_diropenat`, `ufs_removeat` and `ufs_rmdirat`. Measured
with `tools/mem-budget.py --peaks --check`, bytes:

| Figure | `main` at `8519c62` | with the four calls | Limit before | Limit since 2.1.0 |
|---|---|---|---|---|
| `code.UFSD` | 192,192 | 192,680 (+488) | 192,512 | **196,608** (48 pages of 4,096) |
| `code.libufs` | 29,552 | 31,192 (+1,640) | 29,528 | **32,768** (8 pages) |

libufs was already 24 bytes over its limit on `main`; nothing showed it, because
CI did not run the script. No other limit changes, and every other figure is
within its limit. 3,928 bytes are left under the UFSD limit and 1,576 under the
libufs limit. **The limits are not targets**: storage stays the first
requirement, and every further rise needs a decision of the board again. CI is
to check the limits on every pull request before 2.1.0 is released (#466).

**Format 1 leaves the server (#322, board 2026-12-24).** The base above is
what the plan's tables were measured against and stays so; what the load module
measures now is a different matter. On `main` at `17f61d8` it was 242,224 bytes,
352 under the limit, and 248,744 with the identity work of step C (#288), 6,168
over. With format 1 out of the server it is 216,200 on `main` at `fa2c482` and
222,576 with #288 on top: 26,032 bytes less (the V7 storage layer and its users
25,160, as measured on a throwaway build, and the rebuild and the reclaim at
mount, which only format 1 had), and 20,000 bytes of room under the limit for the
permission checks of step C. The limit itself is not raised. One mount takes 400
bytes of the server's storage (the handle 256, its DCB 128, 16 in the table), 592
with the geometry of the format 2 superblock, and 512 bytes less address space
than before (`UFSD_DISK` lost the superblock copy); 64 mounts take 328,704 bytes
of address space, 32,768 less. The peaks per request (`--peaks`) are measured on
a format 2 disk only, over the sources of `TSTUFSW2`: format 1 and its free
list scan are gone from the script, and `request.peak.max` with them.

**The console formatter leaves the module (S3, ufsd#330).** libc370 2.30.0
formats `wtof()` messages with a small formatter of its own, so the `printf`
engine is no longer linked into UFSD. With cc370 1.6.5 on both sides the module
went from 228,144 bytes (libc370 2.29.2) to 220,392 (2.30.0): 7,752 bytes less,
and `UFSDCLNP` from 44,680 to 31,120. `UFSFMT` and `UFSMIGR`, which keep
`printf` for their reports, carry the second formatter beside it and are about
4,700 bytes longer. `tools/check-wtof-formats.py` refuses the conversions the
new formatter does not do.

**The stdio block leaves the module (S4, ufsd#339).** `DD:UFSDPRM` is read with
BSAM and `UFSDSVC` is loaded without `__loadhi()`, so no file function of
libc370 is linked into UFSD. Both sides built with cc370 1.6.5 and libc370
2.30.0: 222,992 bytes before, 185,432 after, 37,560 less. How it was found and
what it changes: `internals/size-s4-stdio.md`.

**Reproduce** (host only, no MVS; needs mbt, cc370, ld370 and gcc):

```
python3 tools/mem-budget.py --peaks --check   # everything below; exit 1 over a limit
python3 tools/mem-budget.py --mvs-probe F.c   # the MVS heap probe of "Pages"
```

The job `memory-budget` of `.github/workflows/build.yml` runs the first command on
every pull request, on the merge with `main`, and on every push to `main`.

The script runs `mbt clean` and `mbt build --all -v` (it removes `build/` and `dist/`
and rebuilds `build/`), then repeats each
`cc370` with `-S` and each `ld370` with `--map`, and reads: module lengths
from the map; `sizeof` of every control block from a probe file compiled by
cc370 (not the host compiler); every stack frame (`PDPPRLG ... FRAME=n`) and
every data area (`DS XLn`) from the assembler text; every `malloc`, `calloc`,
`realloc` and `getmain` in `src/` and `client/`; and, with `--peaks`, the heap
peak of each request in a host build of the real file layer over a RAM volume
(the sources of `TSTUFSW2`), counting every allocation as libc370 would hand it
out. A new buffer therefore shows up in a diff of the script's output. Each
table below says in its heading how its Ist figures came about: **S** sizeof by
cc370, **M** load map, **H** host probe, **V** measured on MVS in a throwaway
container. A limit is a design figure (**E**) unless its basis says otherwise.

### Pages: what a `malloc` costs

libc370's `malloc` is one `GETMAIN` of (size + 8) bytes rounded up to 64
(`@@getm.asm`). MVS then gives out pages. Measured on MVS 3.8j (a batch step
in a throwaway container, JOB00041, 24 blocks per size, the commonest distance
between consecutive blocks; the program is `--mvs-probe`):

| `malloc(n)` | distance between blocks |
|---|---|
| 2,048 to 4,088 | 4,096 |
| 4,089 to 8,184 | 8,192 |
| 8,185 to 12,280 | 12,288 |
| 12,281 to 16,376 | 16,384 |
| 16,377 to 20,472 (16,384 measured) | 20,480 |
| 32,760 | 32,768 |
| 32,768 and 35,584 | 36,864 |

That is ceil((n + 8) / 4096) pages from about 2 KB up; smaller blocks are
packed. The 4,032 bytes a 4,160-byte request leaves in its second page are
reused by later small allocations (32 of forty 1,000-byte blocks landed inside
the span of forty 4,096-byte blocks, JOB00037), but only if there are any. The rules
that follow from it, and the script's `vsize()`:

- A block buffer of 4,096 bytes costs **8,192**, one of 4,088 costs 4,096.
  Block buffers are not taken one `malloc` at a time: eight of them in one
  allocation cost 36,864, eight single ones 65,536.
- A table is sized so that n + 8 ends at or just under a page boundary.
- The client's `UFSFILE` (8,228 bytes: two 4,096-byte buffers and 36 bytes)
  takes 12,288 per open file; at 8,184 bytes or fewer it would take 8,192.

### Rules

1. **Code**: the UFSD load module is at most 196,608 bytes (`LIMIT_UFSD`, 48
   pages of 4,096) and libufs at most 32,768 (`LIMIT_LIBUFS`, 8 pages), both
   since 2.1.0 (board, 2027-01-01, above). **They are not targets, and every
   further rise needs a decision of the board again.** The fixed upper bound the
   board set for 2.0.0 was 233,472; S3 (220,392 measured) and S4 (185,432)
   lowered the UFSD limit from there to 192,512 by the rule at the end of this
   item. The bound was higher on 2026-12-23 (the 172,944 of `b6cce58` plus step
   B at most 57,344 plus step C at most 12,288) and the board lowered it on
   2026-12-24 so that the saving of the stdio step (S4) is not given away. A
   limit is a total and does not move with the base commit: step B code that the
   base already holds (#233, #254, #235) and `FTRUNCATE` (+2,624) are inside it.
   **Every PR that saves code (S3, S4) lowers `LIMIT_UFSD` in the same PR to the
   measured length rounded up to the next page, plus one page**
   (`--peaks --check` must stay green). If a bug fix breaks a limit, that goes
   to the board as a decision; a limit is never raised silently.
2. **No static data area and no stack frame above 4,096 bytes** (checked:
   `frame.max`, `data.max`). Today the resident modules have no writable static
   (`tools/check-module-data.py`), the largest data area of any module is 4 bytes,
   and the largest frame is 1,312 bytes (`main`, which holds the table of
   mounts; `ufsd_ufs_init` held the 3,072 bytes of `UFSD_CONFIG` until #291).
3. **Format 2 holds cylinder group data, bitmaps and buffers only when a
   request needs them, and in one place for all mounts**: per mount only the
   fixed part stays (the in-core superblock and 16 bytes per group, the
   cylinder group summary; at most 4,088 bytes in one allocation). The
   cylinder groups in use live in **one cache shared by all mounts**, with
   the one indirect block buffer of the allocator in the same allocation;
   its size is the start parameter `CGBUF(n)`, default 8 (see "The group
   cache"). No group is reserved for a mount, so the storage does not grow
   with the number of mounts.
4. **No growth per session or per open file** beyond the rows below.
5. **Block buffers and tables follow "Pages"**.

### Ist and limits

**Code** (bytes; M)

| Row | Ist | Limit | Basis of the limit |
|---|---|---|---|
| UFSD load module (private region) | 199,048 (own objects 105,392, libc370 93,284) | 196,608 (`LIMIT_UFSD`) since 2.1.0; before: 233,472 as set by the board, 192,512 since S4 | below; 2.1.0: the four calls relative to an open directory (#645) |
| UFSDSSIR (loaded into CSA) | 28,240 (libc370 24,864) | gone with the SSI; the SVC routine is at most 4,096 | C.2, C.8 |
| UFSDCLNP, UFSFMT (batch, not resident) | 43,256; 112,432 | reported, not limited: a batch job has a region of its own | |
| libufs, in every client program | 26,816 (own 15,520) | 32,768 (`LIMIT_LIBUFS`) since 2.1.0; 29,528 in 2.0.0: 29,096 + 432 for `FTRUNCATE` | 2.0.0: the new calls `ufs_flock`, `chmod`, `chown`, the SVC transport; 2.1.0: the four calls relative to an open directory (#645) |

How the first limit of 40,960 for the UFSD module compared with what was known (bytes; the limit is 69,632 since 2026-12-23, below):

| Part | Lower bound | Basis |
|---|---|---|
| UFS1 allocator: group choice, block and fragment allocation and free, bitmaps, block mapping, mount, group cache | 16,984 | measured, spike part 3, cc370 -O1; spike code |
| UFS1 directory entries, inode access, the storage layer interface (B.2), format detection | 4,260 | measured analogues in format 1: `ufsd#dir` 2,784, `ufsd#ino` 740, `ufsd#blk` 736 |
| **Step B, lower bound** | **21,244** | |
| **Step B, limit** | **28,672**, since 2026-12-23 **57,344** | 7,428 for what the spike left out (cluster maps, truncate to a length, hardening), which it says makes the production allocator larger, without a figure; raised after the measurement of the write step |
| `/etc/passwd` and `/etc/group` reader, tables (C.4) | 2,588 | measured analogue: the parmlib reader `ufsd#cfg` |
| Permission check (C.5), identity and `SETUSER` (C.3) | 2,500 | E |
| `FLOCK` and parked waiters (C.6) | 3,000 | E; built in #290: +4,952 (UFSD 232,336 to 237,288), of which the check that the owner of a waiter is still there is 480 and the due time of the look at the owners 680 |
| **Step C, lower bound** | **8,088** | identity built (#288): see "Step C, identity: as built" |
| **Step C, limit** | **12,288** | 4,200 reserve |

**Start-up allocations and CSA** (bytes asked for; S. The pages in brackets are
what the address space grows by; V)

| Row | Ist | Limit 2.0.0 |
|---|---|---|
| Session table, 64 slots | 64 x 588 = 37,632 (40,960) | 64 x 660 = 42,240 (45,056): +72 identity per slot. The limit was 64 x 628 = 40,192 (40,960) when the plan counted 556 bytes a slot; #228 (`UFSD_OWNER`, +32) made it 588 before step C began, and the 628 was not moved with it |
| Global file table, 256 entries | 256 x 32 = 8,192 (12,288) | 256 x 40 = 10,240 (12,288): +4 position, +4 lock state (built in #290: the lock state is two flag bits of the existing word, so +0) |
| Lock table (C.6) | none | at most 4,080 (4,096); built in #290: 216 (256 by the malloc rule), 16 waiters of 12 bytes and a 24-byte header |
| User and group tables (C.4) | none | one allocation of at most 36,856 (36,864): 1,024 users x 16, 256 groups x 16, at most 4,094 memberships x 4. Built (#288): 24 + 1,024 x 16 + 256 x 4 + 4,094 x 4 = 33,808 (36,864) at the limits (a group is its gid, 4 bytes; its name is not kept), and what the files hold otherwise: 24 + 16 a user + 4 a group + 4 a membership |
| Mount table inside `UFSD_STC` | 16 x 16 = 256 | 64 x 16 = 1,024 (measured: 16 x 64 = 1,024, `mount.table.all`) |
| `UFSDPRM` as read at start | stack local, 3,064 | stack local `UFSD_CONFIG` 72 (limit 128); the statements one heap table of at most 63 x 188 = 11,904 (12,288), freed before the first request |
| CSA: anchor | 192 | 192 |
| CSA: 32 request blocks | 32 x 304 = 9,792 | 32 x 392 = 12,608: the identity (72) was to be stamped into the request; +8 the JES job id of a session open (#228), +8 the ECB and the state the SVC routine needs (C1, #287). Built (#288): the routine stamps the user id of the ACEE and a flag, 16 bytes, and UFSD maps it into the session: 32 x 336 = 10,752 (10,816 by `getmain`), 1,792 bytes under the limit |
| CSA: 16 buffers of 4,100 | 65,664 | 65,664 |
| CSA: trace ring | 4,160 | 4,160 |
| CSA: router or SVC routine | 28,240 | at most 4,096 |
| **CSA total** | **108,048** | **86,720** |

Page rounding in CSA (subpool 241) was not measured; the figures are what
`getmain` is asked for. The startup banner of the image's UFSD 1.4.0 says
`78K CSA` for pools of 9K, 64K and 4K, which fits.

**One mount** (bytes asked for; S)

| Row | Ist | Limit 2.0.0 |
|---|---|---|
| Format 1: `UFSD_DISK` 728 (768; 4 bytes for the pointer to the block buffer, which is NULL here), `DCB` 104 (128), table slot 16 | 912 | 912 |
| Format 2, fixed part | not there | 4,088 asked for as one allocation (4,096), plus the 912 above |
| Format 2, cylinder groups and indirect block buffer | not there | none per mount: the one cache of all mounts, below |

The fixed part of a format 2 mount is the spike's formula without its group
buffers and its indirect buffer: 1,416 bytes of in-core state (the in-core
superblock is 1,380 of them) plus 16 bytes per group, in whole fragments. It
is **2,440 bytes asked for on any volume up to 64 groups (1 GB), 3,464 up to
128 groups** (the 3390 data set limit is 96). Either is one page (4,096)
as `malloc` hands it out. It is not measured on production code, which does
not exist yet; the limit of 4,088 leaves 624 bytes over the worst case for
what production needs beyond the spike. The 912 of format 1 may be folded
into the same allocation (3,352 on 17 groups, below 4,088), which saves 912
per mount; the limit does not demand it.

| Volume groups | Asked for | One allocation takes |
|---|---|---|
| up to 64 (17 on a 3350) | 2,440 | 4,096 |
| 96 (3390 limit) | 3,464 | 4,096 |

What the board decided on 2026-12-22, and what it replaces: the draft counted
the group buffers (3,084 each) and the 4,096-byte indirect buffer per mount,
which made 12,288 with one cached group and 16,384 with two, so 64 format 2
mounts took 1 MB. Both are now shared (next section), and a mount's limit is
its fixed part alone.

The mount's cost in system storage (TIOT and JFCB entries from `DYNALLOC`, the
DEB from `OPEN`) is not UFSD's own `GETMAIN` and was not measured; see "Not
measured".

**The block buffer** (format 2 only; bytes asked for; S, cc370; V is the page
rule of "Pages", not a new measurement)

Format 2 stores one BDAM record per 4,096-byte block and a fragment is an
offset in it, so changing a fragment reads the record, changes it and writes it
back. `include/ufsdbc.h` holds the buffer that absorbs the read half, and the
write half when the caller lets a record wait. One buffer serves all mounts; it
is one allocation, taken at the first format 2 mount and released at the last
unmount, so a site with format 1 only pays nothing.

| Row | Bytes | Limit 2.0.0 |
|---|---|---|
| Header, once | 48 | |
| Each buffer: slot 16 + record 4,096 | 4,112 | |
| **n = 8 (the default of `BLKBUF`)**: asked for 32,960 with the alignment, taken | **36,864** (9 pages) | 36,864 |
| n = 64 (the hard bound): asked for 263,232, taken | 266,240 | 266,240 |
| Per session, per open file | 0 | 0 |
| Static buffers or tables | none | none; no frame above 4,096 |

Eight single 4,096-byte buffers would take 65,536, so the buffer is one
allocation. The bound is the start parameter `BLKBUF(n)` on the `ROOT`
statement, 1 to 64, default 8; the number that is needed is the number of
files being written at the same time (measured below). The UFSD module grows by
4,736 bytes for the buffer, the parameter and the unmount and stop hooks.

*Result (`TSTUFSBC`, records moved by 10,000 requests, one 1,024-byte
fragment each, 4,096-byte records; the same code with and without the buffer;
host counts, no device time):*

| Work | No buffer reads / writes | 8 buffers, flushed after every request | flushed at the end |
|---|---|---|---|
| Append to one file | 7,500 / 10,000 | 0 / 10,000 | 0 / 2,500 |
| Update in place, 4 records | 10,000 / 10,000 | 4 / 10,000 | 4 / 4 |
| Update in place, 64 records at random | 10,000 / 10,000 | 8,682 / 10,000 | 8,670 / 8,670 |

Appending by n files in turn needs n buffers: with n files and at least n
buffers the reads are 0; with fewer buffers than files almost every append
reads again (7,488 of 7,500). The write count depends on when the buffer is
flushed, not on its size: a flush after every request (what the storage layer's
sync does today on format 1) writes a record per request, as without the
buffer, so then the buffer only removes the reads. It is not a periodic flush:
UFSD has no timer, it syncs after each writing request, at unmount and at stop.

Do sub-block writes justify 2 KB records? No, on these counts. The reads are
the part that 2 KB records were to shorten, and the buffer takes them away for
appends and for any working set that fits (4 reads for 10,000 updates), without
the channel program layer and without the 10 to 17 % of a 3380 or 3390 track
that 2 KB records cost. What stays is a random update of a record that is not
in storage: one read and one write, and 2 KB records do not remove that, they
only make the transfer half as long. The time of a read-modify-write on a real
device (a revolution) is not measured: the guest is CPU bound.

**The group cache** (format 2 only; bytes asked for; S for the sizes of the
parts, V is the page rule of "Pages", not a new measurement)

The allocator of format 2 works on one cylinder group at a time: it reads the
group's block (the inode and fragment bitmaps and the counts), changes it and
writes it back. The spike's per-mount cache (`ffs_cgget`) already hands out one
group, valid until the next `ffs_cgget`; the production design keeps that rule
and lets all mounts share the buffers. The spike names this ("one pool for all
mounts", part 3, section 6) and did not build it. This section is the contract
that step B's code is written against: format 2 reading (#233) and writing
(the write step) take groups and the indirect buffer from it and from nowhere else.
The module is `ufsd#cgc.c` with `include/ufsdcg.h`, host-tested like the block
buffer (`TSTUFSCG`); it exists (#254), and the prototypes below are what that
header says.

*Storage.* One allocation, taken at the first format 2 mount and released at
the last unmount (a site with format 1 only pays nothing), holds the header, n
slots, n group buffers of 4,096 bytes and **one indirect block buffer** of 4,096
bytes:

| Row | Bytes | Limit 2.0.0 |
|---|---|---|
| Header, once | 48 | |
| The table of the mounts that use the cache: 64 entries of 16 (disk, number of groups, locator, groups lost) | 1,024 | |
| Each slot: owner, group number, time of use, dirty = 16, and its group buffer 4,096 | 4,112 | |
| The one indirect block buffer, for all mounts | 4,096 | |
| **n = 8 (the default of `CGBUF`)**: 48 + 1,024 + 8 x 4,112 + 4,096 + 8 = 38,072 asked for, taken | **40,960** (10 pages) | 40,960 |
| n = 64 (the hard bound): 268,344 asked for, taken | 270,336 | 270,336 |
| n = 1 (the lower bound): 9,288 asked for, taken | 12,288 | |
| Per mount, per session, per open file | 0 | 0 |

The sizes are cc370's, taken from `include/ufsdcg.h` by `tools/mem-budget.py`
(`cgc.*`). The table of mounts is how the cache knows, per mount, how many
groups the volume has and where a group lies; it is in the allocation, not in
the mount, so the 4,088 of a mount's fixed part stay what they were. The
table is why `ufsd_cg_attach` takes the geometry (below).

A group buffer is 4,096 bytes, the block size, not the 3,072 of the spike's
proposed layout, because `fs_cgsize <= fs_bsize` is all that holds for every
volume UFSFMT can write, and a slot that is too small for a mount would mean
that mount cannot work. A format 2 volume whose block size is not 4,096 or
whose `fs_cgsize` exceeds 4,096 is refused at mount (the message is the mount
PR's). The unused 1,024 bytes of a slot are the price. The indirect buffer is
in the same allocation because a separate 4,096-byte allocation would take
8,192.

*Start parameter.* `CGBUF(n)` on the `ROOT` statement, next to `BLKBUF(n)` and
read the same way: 1 to 64, default 8; a missing parameter, 0 or a value
without a leading digit gives the default; a value above 64 is cut to 64 and
UFSD says so (`UFSD164W PARMLIB: CGBUF(n) ABOVE 64, USING 64`, next to
`UFSD162W` of `BLKBUF`). **The
minimum is 1**: with one group buffer, every mount works. There is no group
reserved for a mount, and no relation between `CGBUF` and the number of
mounts.

*Interface* (`ufsdcg.h`; the names follow `ufsdbc.h`, `UFSD_RC_*` as there):

```
/* at the first and the last format 2 mount */
int   ufsd_cg_attach(UFSD_STC *stc, UFSD_DISK *disk, const UFSD_CGGEO *geo);
         /* creates the cache at the first.  geo says how many groups the volume
            has, how large a group block is (fs_cgsize) and gives the function
            that turns a group number into a record number: the cache does not
            know UFS1.  UFSD_RC_NOSPACE if the storage is not there, the table
            of 64 mounts is full, or the volume does not fit a slot (block size
            not 4,096, fs_cgsize above 4,096); UFSD_RC_INVALID for no groups,
            no function, or a disk that is attached already */
int   ufsd_cg_detach(UFSD_STC *stc, UFSD_DISK *disk);
         /* writes disk's groups, drops its slots, destroys the cache at the
            last; UFSD_RC_IO if a write failed (the slots are dropped anyway) */

/* request and release */
void *ufsd_cg_get(UFSD_DISK *disk, unsigned cgx, int *err);
         /* the group block of group cgx of disk, read if it is not in storage.
            The group is held until ufsd_cg_put; at most one group is held at a
            time, by any mount.  NULL and *err = UFSD_RC_BUSY if one is held,
            UFSD_RC_INVALID if disk is not attached or cgx is not a group of
            it, UFSD_RC_IO if the read failed, the group has no record, no slot
            can be freed or an earlier write of this disk's groups was lost */
int   ufsd_cg_put(UFSD_DISK *disk, void *cgp, int modified);
         /* releases the group; modified = 1 marks its slot dirty (UFSD_RC_IO on
            a read-only disk, the slot stays clean; UFSD_RC_INVALID if cgp is
            not the group held).  The group stays in storage until its slot is
            needed */
int   ufsd_cg_release(UFSD_STC *stc);
         /* the guard the dispatcher calls when a request ends: 1 if a group
            was still held (released and marked dirty), else 0 */

/* write back, at every sync of the storage layer */
int   ufsd_cg_flush(UFSD_DISK *disk);
         /* writes every dirty slot of disk; UFSD_RC_IO if one failed (the
            others are still written) or if a group of disk was lost, below */

/* the one indirect block buffer, UFSD_CG_SLOT (4,096) bytes */
void *ufsd_cg_ibuf(UFSD_STC *stc);

void  ufsd_cg_stat(UFSD_STC *stc, UFSD_CGSTAT *out);
         /* hits, misses, reads, writes, evictions, dirty, lost, held, nbuf */
```

*Eviction.* `ufsd_cg_get` of a group that is not in a slot takes an empty slot,
or else the least recently used slot of any mount that is not held. A dirty
victim is written to **its owner's** disk first, then the slot is read for the
caller. If that write fails, the slot stays dirty and the next least recently
used slot is taken instead, so one failing volume cannot stop the other mounts;
the failure is reported to the owner by its next `ufsd_cg_flush` or detach
(`UFSD_RC_IO`), and the dirty slot is written again at each flush. If every slot
is dirty and cannot be written (always so with `CGBUF(1)`, where there is no
other slot), the oldest of them is **dropped unwritten**: another mount's
request must not wait for a volume that cannot be written. The owner is marked
as having lost a group. From then on its `ufsd_cg_get`, `ufsd_cg_flush` and
`ufsd_cg_detach` answer `UFSD_RC_IO` until it is unmounted, because the groups
on its disk no longer match what it did. `ufsd_cg_get` fails for the caller
only when no slot can be freed at all (the read of its own group failed). A slot
belongs to the disk that read it (key: disk, group number), so a group of one
mount is never handed out for another. A held group is never a victim (while one is held, every other `ufsd_cg_get`
answers `UFSD_RC_BUSY`); that is why one group is held at a time, and why the
minimum of 1 works. A caller that
needs two groups at the same time must say so here first, and the minimum
becomes 2. The storage layer calls `ufsd_cg_flush` at every sync, as it does
`ufsd_bc_flush`, so a group written by one request is on disk when the request
ends and an eviction between requests finds clean slots; a request that touches
more groups than the cache has makes eviction write.

*Held, and the two points the module settles.* **Busy:** `UFSD_RC_BUSY` (92,
already in `ufsdrc.h`) is the answer to a second `ufsd_cg_get` while a group is
held. It is an internal code: no request returns it to a client, and an
allocator that gets it has a defect (it nested two group fetches) and fails
its request with `UFSD_RC_IO`. **No group across a parked request:** a group is
held only between `ufsd_cg_get` and `ufsd_cg_put` inside one allocator call,
which does not return to the dispatcher in between, so a request that is parked
(C.6) never holds one. `ufsd_cg_release` is the guard: the dispatcher calls it
when a request ends; if it finds a group held it releases it, marks it dirty
(what was done to it is not known) and says so, and the defect is the code that
took the group. The first write step wires the call into the dispatcher.

*The indirect buffer.* The dispatcher is single-threaded and an allocator call
does not return to it before it is done, so one buffer is enough for all
mounts. `ufsd_cg_ibuf` is valid inside one allocator call: the contents are
undefined on entry, are not kept from one request to the next, and are not held
across a parked request that is resumed later (C.6). `ufsd_cg_get` does not
touch it, so an allocator may hold the buffer across a group fetch.

*What must be tested* (`TSTUFSCG`, with the cache module): more mounts than
slots (64 mounts on 1 and on 8 slots) each allocating and freeing, and every
volume is correct afterwards; a dirty victim goes to its owner, not to the
caller's volume; a failing owner does not fail another mount's request, with
two buffers and with one; detach of one mount leaves the groups of the others
alone; the storage of the allocation is the figure in the table. All of it is
in `test/host/tstufscg.c` (395 assertions, 64 mounts on 1, 8 and 64 buffers
against a model, seeded).

*Result* (`tools/mem-budget.py`, address space, each mount with the 912 of
format 1; the per-mount design is the spike's formula at 17 groups, one
allocation of fixed part, indirect buffer and two groups):

| Format 2 mounts | One shared cache (8 buffers) | One cache of 2 groups per mount |
|---|---|---|
| 1 | 45,968 | 17,296 |
| 6 | 71,008 | 103,776 |
| 16 | 121,088 | 276,736 |
| 64 | 361,472 | 1,106,944 |

With one mount the shared design costs more, because its cache is sized for
several mounts; from 4 mounts on it costs less, and each further mount adds
5,008 instead of 17,296.

**One session** (bytes asked for; S)

| Row | Ist | Limit 2.0.0 |
|---|---|---|
| Server: slot in the session table 556 (with 64 file slots of 8) + `UFSD_UFS` 276 (320) | 876 | 628 + 320 = 948 |
| Client: `UFS` 296 (320) | 320 | 320 |

**One open file** (bytes; S)

| Row | Ist | Limit 2.0.0 |
|---|---|---|
| Global: entry in the global file table | 32 | 40 |
| Per session: file slot (`UFSD_FD`) | 8 | 8 |
| Client: `UFSFILE` handle, asked for (pages) | 8,256 (12,288) | 8,256 |
| Client: an open directory, `UFSDDESC` 144 (192) + 112 per entry, all entries read at open | 192 + 112 x n | no growth |

The last row is a finding, not a limit: `ufs_diropen` reads the whole directory
into the client's heap. With step A.3 a directory can hold 66,000 entries, which is
7.4 MB in the client's address space (and the doubling `realloc` briefly more).
A streaming `ufs_dirread` is a question for the library, not part of this plan.

**One request in the server** (transient; the high-water of heap asked for, and
the pages; H)

| Request | Ist | Limit 2.0.0 |
|---|---|---|
| `FWRITE` across the double indirect block: 6 block buffers | 24,960 (49,152) | at most 8 buffers, 33,280 asked for (65,536 as single allocations, 36,864 from one arena) |
| `FWRITE` on a volume without a free chain: scan, 9 allocations | 34,368 (66,624) on 32 MB | format 1 as today; the scan's bitmap is one bit per block: 8,384 (12,288) on a 3350, 16,640 on a 3380, 49,216 (53,248) on a volume of the 3390 data set limit |
| `FREAD`, 4 | 16,640 (32,768) | 8 buffers |
| `REMOVE`, 3; `DIRREAD`, 2; every other request 1 | 12,480; 8,320; 4,160 | 8 buffers |

Format 2 must not scan a volume: its bitmaps are read one group at a time, so
no request needs more than the group in hand.

**What a small site pays** (6 mounts, 8 sessions, one write in flight; address
space of the private region; the script prints this as "Profile"):

| | As built | At the limits (format 2) |
|---|---|---|
| UFSD load module | 199,048 | 233,472 |
| Session and file tables | 49,152 | 94,208 |
| 6 mounts (format 2: fixed part) | 5,472 | 30,048 |
| 8 sessions | 2,560 | 2,560 |
| One write in flight | 49,152 | 65,536 |
| Block buffer, shared (format 2 only) | 0 | 36,864 |
| Group cache, shared (format 2 only) | 0 | 40,960 |
| **Sum** | **305,384** | **486,704** |

CSA, client storage and system storage come on top. The mounts were the large
step (79,200 at the limits with one cached group each, 103,776 with two);
with the fixed part alone per mount and the shared block buffer and group
cache, six format 2 mounts and both shared areas take 107,872 (30,048 +
36,864 + 40,960) against 5,472 today.

### What the measurement changes in the starting point

- **Code +24 KB** is not enough. What is measured or measurable from the
  existing code sums to 21,244 for step B and 8,088 for step C, 29,332 together
  (24 KB is 24,576), before the part the spike left out. The limit is **+40
  KB** (40,960, +23.7 %), split by step (28,672 and 12,288); the write step
  then measured 56,504 for step B alone and the board set step B to 57,344,
  the total to 69,632 (+40.3 %); the board lowered it on
  2026-12-24 to 233,472 (+60,528 over `b6cce58`). The script checks
  the total; a PR of step B or C states the growth of the module against its
  step's share, and a step that stays below its share does not hand the rest
  to the next one without a new decision here. The UFSD limit is absolute (233,472, the board's
  figure; see "Ist" above), not a delta over the base commit.
- **Format 2 mount at most 12 KB with one cached group** is replaced (board,
  2026-12-22): the group cache is one pool for all mounts and the limit of a
  mount is its fixed part, 4,088 bytes in one allocation (4,096 taken). Two
  cached groups per mount would have made 16 KB and 1 MB at 64 mounts.
- **No growth per session and per open file** holds apart from 72 bytes of
  identity per session (and per request in CSA, which C.8 had not counted) and
  8 bytes per global file entry.
- **Not in the starting point**: the 12,088-byte `UFSD_CONFIG` of 64 mounts,
  the whole-directory read of `ufs_diropen`, and the page cost of `UFSFILE`.

### Step B, reading format 2: as built (#233)

What the first production code of format 2 costs. The Ist is `main` at 738b3dd
(UFSD 178,376, libufs 25,000, `UFSD_DISK` 728), the figures after are the
output of `tools/mem-budget.py --peaks --check` on the branch; every limit above
holds.

| What | Before | After | Limit |
|---|---|---|---|
| UFSD load module | 178,376 | 190,464 (+12,088: `ufsd#u1.o` 7,824, the rest the dispatch in `ufsdfs.h`, `DIRNAME`, longer names) | 28,672 for step B in all (of the 40,960) |
| libufs, in every client | 25,000 | 26,312 (+1,312) | 29,528 (`LIMIT_LIBUFS`) |
| One format 1 mount | 912 | 912 (`UFSD_DISK` 732, still 768 as allocated) | 912 |
| One format 2 mount | not there | 976: the 912 and `UFSD_F2`, 56 bytes (64 as allocated) | 12,288 with one cached group, plus the 912 |
| One session, one open file (server) | 876; 32 | the same | no growth |
| An open directory (client): `UFSDDESC` | 144 (192) | 344 (384) | |
| An open directory: each entry | 112 | 48 and the name, `strlen + 1` bytes in one buffer | no growth: 48 + 63 characters is 112 |

No cylinder group data, no bitmap and no group cache is held: the read path needs
none. Inodes are found from `fs_iblkno` and `fs_ipg`, and `STATFS` reads the
totals of the superblock, so the "cached groups" of the rules above come with
the first request that allocates. The mount takes one block buffer for the
superblock, which it gives back at once.

**Requests on format 2** (the host build over the images of `TSTUFSF2`, every
`malloc` of the server counted as libc370 would hand it out): `FREAD` of a file
that needs the double indirect block 16,640 asked for (4 buffers: the block, the
staging buffer, the single and the double indirect block; 32,768 pages), a file
that needs the triple indirect block 20,800 (5 buffers, 40,960 pages; counted, no file
of the images is that large);
`DIRREAD`, `DIRNAME`, `FOPEN`, `STAT` and every other request one buffer, 4,160
(8,192), a directory of more than 12 blocks two. All are within the 8 buffers.

### Step B, UFSFMT: as built (#237)

UFSFMT is a batch step with a region of its own, so its figures are reported,
not limited; UFSD, libufs and every per-mount, per-session and per-open-file
figure are unchanged (`tools/mem-budget.py --peaks --check`, every limit holds,
`UFSD` 196,424 as on `main` before, `libufs` 26,384).

| What | Before | After |
|---|---|---|
| UFSFMT load module | 112,432 (own objects 17,684) | 134,360 (own objects 39,276: `ufsfmtf.o` and the new statements) |
| UFSFMT heap while it writes format 2 | the format 1 buffer, 4,096 | one allocation inside `ufsfmt_f2_write`, freed at its end: two blocks (a record to merge into, a group block), a superblock (2,048) and the summary area (16 bytes a group, rounded to a fragment): 11,264 asked for on a disk of one group at 4096-byte blocks, 12,288 in pages |
| Static data | none | none; no stack frame above 768 bytes (`write_root`) |

The format 2 write is one call: a group block and a superblock copy for every
group (a read-modify-write of the record unless it fills it), the summary area,
the root, the superblock. On a disk of 100 MB (25,600 records, 7 groups) that is
18 record writes (host test, `TSTUFSFM`), 6 on a disk of one group; the fill
phase before it writes every record of the data set once.

### Step B, writing format 2: as built (#235)

What the write step costs. The Ist is `main` at f8eded6 (UFSD 199,384, with
FTRUNCATE); the figures after are the output of `tools/mem-budget.py --peaks
--check` on the branch. Every limit holds. The code of the UFSD module is
above the limit the plan first set (213,904) and below the one the board set
on 2026-12-23 after this measurement: step B up to 57,344 over the 172,944 of `b6cce58`,
step C 12,288 as before, 69,632 in all, **the fixed upper bound for 2.0.0
until the board lowered it to 233,472 on 2026-12-24**.

| What | Before | After | Limit |
|---|---|---|---|
| UFSD load module | 199,384 | **229,488** (+30,104) | 172,944 (`b6cce58`) + 69,632 = 69,632 over it then, 233,472 in all since 2026-12-24. Step B is 56,544 over the 172,944 (229,488 - 172,944), 800 under its 57,344: **13,088 bytes are left for step C, whose share is 12,288** |
| of which, new: allocator `ufsd#u1a.o` | | 9,380 | |
| inode, block map, truncate, file data, sync `ufsd#u1w.o` | | 12,652 | |
| directories and symbolic links `ufsd#u1d.o` | | 5,008 | |
| mount (`ufsd#u1.o`: group summaries, more fields; the read code is unchanged) | 8,624 | 8,472 | |
| the rest: `ufsd#fs.o` +1,016 (the format 1 file write moved there), `ufsd#fil.o` +544, `ufsd#ini.o` +364, `ufsd#que.o` +124 | | about 2,050 | |
| libufs, in every client | 26,384 | 26,384 | `BASE_LIBUFS` + 4,096 |
| One format 2 mount | 976 | 1,104 (`UFSD_F2` 196 and 16 a group, 64 as allocated, plus 912) | 4,088 as one allocation, plus 912 |
| One session, one open file, a block buffer, the group cache | | no change | |
| Largest stack frame | 3,376 | 3,376 | 4,096 |
| Largest static data area | 4 | 4 | 4,096 |

**Why the code is larger than the plan said.** The lower bound of 21,244 for
step B was the spike's allocator (16,984, measured with the groups in host
byte order) and analogues of format 1 for the rest. What the spike did not
contain is most of what a server needs: writing the inode with times and owner,
the block map with its undo, truncate to a length, the file write, the
directory operations, symbolic links, the summaries and the superblock at
sync. cc370 turns what the spike measured into more code once every field is
read and written big-endian from a buffer: a field of a group or an inode is
one load on MVS (`f2_get32` in `ufsdf2.h` is a plain load there; 40 bytes of
code a field when it is assembled from bytes, which saved 5,800 bytes in this
change), but the arithmetic on fragments, the divisions the compiler cannot
turn into shifts and the error paths remain. What was done to keep it down:
the write modules take the block size as the constant 4,096 (the group cache
needs it anyway), fragment arithmetic is shifts, the time conversion and the
owner parsing are functions that are not inlined, and BSD's rotation of a big
file through the groups (`fs_maxbpg`) and its switch between time and space
optimization are left out (placement quality, not correctness). The two
largest remaining items are the block map with its undo path (`bal_*`, 3,900)
and `ufsd_f2_ino_write` (1,300).

**What a read/write mount refuses**, and mounts read-only instead with
`UFSD164I`: a block size other than 4,096, a group block above 4,096 bytes,
superblock values that must agree and do not (a group or inode area that does
not start on a block is refused at the mount, `UFSD124E`), a disk with cluster maps
(`fs_contigsumsize` above 0: what `makefs` writes by default; UFSFMT writes
none, and `test/host/data/nocluster.py` takes them out of the test images).

**Requests on format 2** (the host probe of `tools/mem-budget.py --peaks`
over the image of `TSTUFSW2`, mounted read/write with the real allocator and
the caches at their defaults; every `malloc` of the server counted as libc370
would hand it out; the buffers of the two caches are taken at the mount,
outside any request). Asked for, and in pages: `FWRITE` 4,160 (8,192), one
block buffer, also across the double indirect block and while the tail of a
file moves; `FOPEN` that creates a file and enters its name 8,320 (16,384),
two (the directory block, and the inode read for the type of the entry; the
directory grew past its first block during the run); `MKDIR`, `RMDIR`,
`REMOVE` (also of a file with a double indirect tree), `RENAME`, `LINK`,
`SYMLINK`, `UTIME`, `FTRUNCATE` (shorter, then longer) 4,160 (8,192); `FREAD`
of a file that needs the double indirect block 16,640 (32,768), four, as on
format 1. The largest is the read, 16,640, within the eight buffers (33,280)
of the limit above: the write path needs at most two.

**Tests.** `TSTUFSW2` (host, 208 assertions): the groups, summaries and totals
against the bitmaps and the inodes after every scenario (including FTRUNCATE
to nine lengths, shorter and longer), and `fsck_ffs`
(`test/host/f2fsck.sh`) over the 32 images the scenarios leave: all clean, and
`fsck_ffs -y -f` twice on the image after the unmount changes nothing. On MVS
(`test/stc/f2write.sh`, throwaway container, one CPU): `TSTUFSWR` writes two
disks through the running server, both are unmounted, downloaded unchanged
(with `.` and `..` made ASCII for `fsck_ffs`), and `fsck_ffs -n -f` is clean on
both. Not done, and not asked for here: UFSFMT, `ufsd-utils`, permissions
(step C). An inode that lost its last name while a file was open and the
server stopped before the close stays allocated on a format 2 disk (`fsck_ffs`
reclaims it); format 1 reclaims at mount.

### Step B, the consistency check: as built (#238)

A format 2 disk written without soft updates needs a check after a stop that
was not clean, and until now only `fsck_ffs` on a host could do it. UFSFSCK
does it on MVS: a **batch program**, `PGM=UFSFSCK`, the counterpart of
`MODIFY REBUILD`, not an operator command. Three reasons it is not in the
server: the UFSD module has 800 bytes left of step B and 13,088 for step C (the
table of #235); a check needs a disk nobody writes, which is what `DISP=OLD`
gives; and a pass over the whole disk would hold the one dispatcher. So the
budget of the server, of libufs, of a mount, a session and an open file does not
move (`tools/mem-budget.py --peaks --check`: every limit holds, `UFSD` 230,344
as on `main` before, `libufs` 26,816).

**What it checks, and what it repairs** (`src/ufsfsckf.c`, portable C like
UFSFMT's `ufsfmtf.c`, so a host test runs the same code over image files). Four
passes over the whole disk, in this order, so that a repair never contradicts a
later pass:

| Pass | Reads | Finds | Repairs |
|---|---|---|---|
| links | every directory, a window of inodes at a time | a wrong link count, an inode no directory names, an entry that names a free inode or one off the disk, an unreadable directory chunk | the link count; a lost file goes to `/lost+found` as `#inode` (an existing directory with room, it is not grown), an inode with no link or no data is freed |
| inodes | each group's inodes, one group block at a time | an unknown file type, a half-allocated inode, a pointer outside the data area, `di_blocks`, a size that ends before the last block, a directory size that is no multiple of 512; the group's inode map and its directory and free inode counts | `di_blocks`, the inode map and the counts, a half-allocated inode (cleared) |
| blocks | every inode's pointers into a used map of a window of groups, then each group block | a fragment claimed twice (and by whom), a fragment in use marked free (the dangerous one), a free one marked in use, wrong free block, fragment, run and cylinder counts | the fragment map and the counts, from the inodes |
| summary | the summary area and the superblock | a wrong summary of a group, wrong totals | both; `fs_clean` is set only when nothing is left |

Not repaired, only reported (return code 8): a fragment two files claim, a block
pointer outside the disk, a file type that does not exist, an entry that names a
free inode, a directory nobody names, a size that ends before the blocks, an
unreadable directory chunk. They are decisions about data, not arithmetic on
the inodes. Where `fsck_ffs` clears such an inode and frees its blocks, UFSFSCK
keeps the blocks allocated (a damaged mode or pointer must not free what the
inode may own); `f2check.py` lists these differences, with the reason. Beyond
putting lost files into `/lost+found`, directories are not touched.

`REPAIR` writes only what changed (a repair that finds nothing writes no
record). A disk with cluster maps (`makefs`' default), with rotational
positions other than one, or a layout the group block does not fit, is checked
and not repaired; the report says so.

**Storage.** No group's data and no map of the disk is held. The program takes
one allocation, `7 x block size + work area + 8` (the superblock record, an inode
block, a group block, a directory or map block and three indirect blocks, then
the work area, 16 KB unless `WORK n` says otherwise), and 16 bytes for each
group. What `fsck_ffs` keeps for the whole disk (a bit for each fragment, a
count for each inode) is held a window at a time: the used map of as many whole
groups as fit the work area (a 16 MB group of 1 KB fragments is 2 KB), or the
reference counts of as many inodes as fit (17 bits each). A disk larger than the
window takes more passes over the inode table, never more storage. No static
data, no stack frame above 624 bytes (`ufsfsckf.c`, `ufsfsck_run`), recursion at
most three deep (the indirect blocks).

| What | Figure |
|---|---|
| UFSFSCK load module (own load module, AC 0) | 116,472 (own objects 38,496, libc370 77,728) |
| UFSD, libufs, one mount, a session, an open file, the group cache | unchanged |
| Heap, block size 4096, work area 16 KB, 5 groups | 45,144 asked for (the 45,064 of the one allocation take 12 pages, 49,152, and 80 bytes for the summaries); with `WORK 4` 32,856 |
| Region of the job step (measured) | `VIRT 460K` of 512K with `WORK 16`, 448K with `WORK 4` |
| Largest static data area, largest stack frame | none, 624 |

**Measured on MVS** (throwaway container, one CPU, UFSFMT formatted 65 MB: 5
groups of 16 MB, 10,240 inodes, empty): `CHECK` with `WORK 16` reads 1,616
records in 2 passes over the directories and 1 over the blocks, 0.85 s CPU;
with `WORK 4` 3,539 records in 6 and 3, 2.01 s CPU, the same findings (none).
The 40 MB image of two groups: 71 records, 0.09 s. The figures are those of an
empty disk, where nearly every inode is free: the inode table is read in full
each pass, the pointers of the files that exist are read each pass over the
blocks. A disk with 100,000 files is not measured.

**Tests.**
- `TSTUFSCK` (host, 795 assertions): every layout `TSTUFSFM` writes (block sizes
  4096 and 8192, fragments of 512 to 4096, groups of 8 to 32 MB, one to 100 MB)
  is clean, also with the least work area (passes counted); the two `makefs`
  images are clean; each of 26 damages is found by `CHECK` (nothing written),
  repaired by `REPAIR` (the repaired image is the original, byte for byte, where
  the inodes decide), and clean afterwards; what is not decided stays, with
  RC 8 and a superblock that is not clean.
- `test/host/f2check.sh`: the same damaged images, `fsck_ffs -n -f` against
  UFSFSCK: the same classes of findings on every image (the five of the issue:
  block marked free but used, block used twice, wrong link count, lost inode,
  wrong group summary), and every image that is repaired completely is clean
  under `fsck_ffs`. The 37 images that `TSTUFSW2` leaves (written by UFSD
  itself, after every scenario) are all clean under UFSFSCK. Not comparable:
  a group block with a wrong magic number, where `fsck_ffs` ends with a
  segmentation fault.
- `test/stc/f2check.sh` (throwaway container, the load module, as a job): the
  makefs images and a disk UFSFMT formats on MVS: `CHECK` finds nothing; seven
  damaged copies (EBCDIC names): `CHECK` 8, `REPAIR` 4, `CHECK` 0, and `fsck_ffs`
  calls the downloaded data set clean (the duplicate block: 8, 8, 8).

Not done: a disk written by UFSD on MVS and checked on MVS in one run (the
host test checks what the same code writes; `f2write.sh` writes on MVS), a disk
over 100 MB, a real device, a mount of a repaired disk by UFSD. UFSD's own
message after a stop that was not clean does not name UFSFSCK (that would be
server code and bytes of the budget).

### Step C1, the SVC transport: as built (#287)

The transport of C.1 and C.2, and nothing of C.3 to C.7: no identity, no
permission check, no lock, no mount change. `internals/svc-transport.md` is the
reference; what differs from what the plan above says, and why:

- **The SSCT stays, as `UFS2`, without an SSVT.** The plan removes the SSI and
  says a client of 1.x "finds no subsystem `UFS1`", but a client has to learn the
  SVC number (`SVC NUMBER()`) and the next start has to find an orphan after an
  abend. Both are one SSCT carrying the anchor, as in oftpd. Nothing is routed
  through it.
- **The ECB the caller waits on is in the request block (CSA), not "the caller's
  ECB".** A WAIT in key 0 on an address the caller named is a store into any
  storage at the caller's choice. `UFSREQ` gained `ecb` and `state`.
- **The server wakes the parked callers** (stop, ESTAE, reclaim) by walking the
  pool by `state`; the routine has no timed wait.
- **The routine decides before it claims.** A range the caller's key refuses is
  touched in the caller's key, which is the `0C4` of C.10, with nothing claimed;
  a range that is only not in real storage is made present and passes (the first
  version refused it: `TPROT` answers CC 3).
- **The abend path shuts the door in this order:** `ACTIVE` off, the slot back,
  the parked callers told; measured, see the document.
- **Memory.** `UFSDSSIR` (28,552 bytes of CSA on `main` at this step, 28,240
  in the table above) is replaced by `UFSDSVC` (1,592). A request block grew
  from 304 to 312 bytes with the JES job id of a session open (#228, in `main`
  before this step) and to 320 with `ecb` and `state`; the limit of
  `csa.reqpool` in `tools/mem-budget.py` and the row of the table above are
  32 x (304 + 8 + 8 + 72), the two 8s being the only change to that table, and
  the CSA total limit follows (86,720). `csa.total` is 81,912 (108,616 on
  `main` before this step); `code.UFSD` is 235,840 (limit 233,472 now) and
  `code.libufs` 27,040 (limit 29,528).
- **Done when (C.10), the transport's part:** an unauthorized program opens a
  session and does I/O (`LIBUFTST`, batch and TSO); a key 8 caller pointing
  into key 0 storage gets `0C4` in its own task and UFSD keeps running
  (`TSTUFSSV`); the slot is restored after a stop, after an abend of the
  server, after a cancel and after an orphan that still holds it
  (`test/stc/svcslot.sh`); a client of 1.x fails cleanly at open. The security
  review of the routine is open; the points it should start from are in
  section 5 of `svc-transport.md`.

### Step C, identity: as built (#288)

What the SVC routine stamps and what UFSD does with it. `include/ufsdidn.h`,
`src/ufsd#idn.c` (the files into a table, portable, `TSTUFSID`), `src/ufsd#idr.c`
(the byte source: the two paths resolved as a client would resolve them),
`src/ufsd#ids.c` (the identity of a session: open, `SETUSER`), `F UFSD,REFRESH`
in `ufsd#cmd.c`, `UFSREQ_GETUSER` for a client to ask who it is.

- **The routine looks before it claims.** `UFSDSVC` decides, before it takes a
  request block, whether the caller is authorized (the SVC was issued in
  supervisor state or with a PSW key 0 to 7, which it reads from `RBOPSW` of
  the RB its SVRB links back to, not from its own SVRB, whose `RBOPSW` is
  the entry PSW of the routine; or the job step is APF authorized,
  `JSCBAUTH`) and, if it is not, takes the user id from the ACEE of the
  address space (ASCB, ASXB, `ASXBSENV`, eye catcher `ACEE`, length, 8
  bytes). Any pointer that is not what it should be leaves no user id, which
  the server maps to `nobody`. The result goes into `UFSREQ.client_user` and
  `client_flags` (`UFSREQ_CF_AUTH`) after the claim, in key 0; the caller
  supplies none of it. 208 bytes more routine: 1,776 in all.
- **The server maps it once, at `SESS_OPEN`.** The user id through the table
  into uid, gid and the groups the user is a member of (the primary group is
  not repeated), the owner name of the session is the user id. A session of an
  authorized caller starts as `nobody` with no owner name. The identity
  is stored in the session (`uid`, `gid`, `groups[16]`, `ngroups`, `idsrc`;
  `idsrc` 0 nobody, 1 from the ACEE, 2 set by `SETUSER`), and `GETUSER`
  answers that run of bytes, 92, as it stands.
- **`SETUSER`** answers `UFSD_RC_PERM` (EPERM) to a caller whose request is not
  stamped authorized, before it changes anything. The names form (18 bytes: user
  id and group name) maps the user id through the files, the group name is
  kept as given; the numeric form (30 bytes and 4 for each group) takes the
  uid, gid and groups as they are (`ufs_setids`). Any other length, or more
  than 16 groups, or a length that does not fit the count, is `INVALID`.
- **`F UFSD,REFRESH`** builds a new table beside the old, replaces the old
  when it is complete (`UFSD176I`), and keeps the old one when there is no
  storage (`UFSD179E`) or when one of the two files cannot be read, in either
  pass (`UFSD185W`, #421); a file that is not there is read as empty. At the
  start there is no old table, and the server starts with what it could read.
  A session that is open keeps the identity it was
  given; the next open gets the new one. The server runs one request or one
  command at a time, so no request sees half a table.
- **What is said.** `UFSD176I` what was read (users, groups, memberships,
  bytes); `UFSD177W` a file that is not there or cannot be read, and every
  unauthorized caller is then `nobody`; `UFSD178W` a line that is skipped, with
  file, line number and the reason (too few fields, bad name, bad number, line
  over 255 characters, table full, too many memberships); `UFSD179E` no storage;
  `UFSD185W` a `REFRESH` that kept the table in use.
- **UFSFMT** writes `/etc/passwd` and `/etc/group` on a new format 2 root
  (`ufsfmt_f2_write_etc`): `root`, `nobody`, and the `OWNER` and `GROUP` of the
  job with the `UID` and `GID` of the root directory; `fsck_ffs` is clean on the
  images (`tools/check-format2.sh`). `OWNER` and `GROUP` are no longer refused on
  format 2.
- **Memory.** `code.UFSD` 220,824 (limit 233,472 now, 12,648 under; 214,448 on
  `main` at `ceebf92` with format 1 out of the server, so the identity costs
  6,376, 6,848 before `ufsd#csa` gave back): `ufsd#idn` 3,960, `ufsd#idr` 1,440, `ufsd#ids` 1,168; `ufsd#csa`
  gives back 472 (`ufsd_req_alloc` and `ufsd_req_free`, which nothing has called
  since the SSI router went). `code.libufs` 28,264 (limit 29,528; 27,448 on `main`). `sess.slot` 660
  (the limit moves from 628, see the table). `csa.reqpool` 10,816, `csa.total`
  82,608 (81,888 on `main`; limit 86,720). The table of the files: 33,808 bytes at the limits.
  What was left out to stay inside the limit of the module: the name of a group
  (the group of a session is the name it is given, nothing is looked up by it),
  and the mapping of the sessions that are open at `REFRESH`.
- **Measured** (container, MVS/CE, `test/stc/identity.sh` and `mbt test --mvs`):
  an unauthorized batch job is IBMUSER, uid 1000, gid 100 and the two groups
  of its file, and `nobody` when the file has no line for it or there is no
  file; its `SETUSER` and `SETIDS` are refused with 84; an authorized job is
  `nobody` until `SETUSER`; `REFRESH` reads an edited file; two malformed lines
  are named. Not measured: TK5, a task that is cancelled while it waits (#307).
  (A caller that is not authorized with a PSW key below 8 cannot arise from
  user code: measured with `JSCBAUTH` cleared, key 8 is refused, supervisor
  state and problem state key 0 are authorized.)
- **What "only an authorized program may say who it acts for" rests on.** It holds
  only where a program cannot authorize itself, which needs SVC 244 secured by
  RAKF (FACILITY `SVC244`, MVS/CE default). Measured in a container: a normal
  user gets rc 4 from `__autask()` and stays unauthorized; an ADMIN user gets rc 0.
  Whoever has READ on `SVC244` (ADMIN, STARTED, STCGROUP) can authorize a program and
  then `SETUSER` any user id, uid 0 included: for UFSD that user is root, as
  intended. With SVC 244 unsecured (delivered TK3) any program can. The ACEE is as
  trustworthy as RAKF's own; UFSD adds no check. Not measured: TK5. The integrity
  of `/etc/passwd` rests on the mode bits of step C3 now (root's files, `rw-r--r--`),
  and on `/etc` being on the root or on a mount with `OWNER()`. A line `root`
  with uid 0 in `/etc/passwd` gives that uid
  to an MVS user `ROOT`, if one ever exists. Measured as well: in a TSO session
  and in batch (also under `IKJEFT01`) the step stays unauthorized while a user
  program runs; a store into the ACEE from key 8 ends in `S0C4`.

### Step C3, permissions: as built (#289)

C.5 as written, with what differs and why:

- **One module decides, the handlers ask.** `ufsd#prm.c` (`include/ufsdprm.h`) holds
  every decision: `ufsd_prm_check` (the POSIX bits of one inode for one session),
  `ufsd_prm_dirmod` (write and search on a directory, and the sticky rule),
  `ufsd_prm_owner`, `ufsd_prm_new`, `ufsd_prm_chmod`, `ufsd_prm_chown`. It touches
  no disk and no control block but the identity of the session and the inode it is
  handed, and fails closed (no session, no inode, an owner or group that is not a
  number of up to eight digits, a uid that does not fit the text of an inode).
  The plan said "one function, called at one place in the dispatcher before any
  request runs". That cannot be: what the check needs, the inode, is known only
  after the path is resolved, and the resolver is in the handlers. So the one
  decision is called from the places that act on an inode, and the places are these:
  `ufsd_resolve` (search on every directory a name is looked up in), `do_fopen`
  (read, write, and the directory a name is created in), `do_diropen` (read),
  `do_chgdir` (search), `do_mkdir`, `do_rmdir`, `do_remove`, `ufsd_sym_symlink`
  (`ufsd_parent_check`), `do_link`, `do_rename`, `do_utime`, `do_chmod`, `do_chown`.
  `do_stat`, `do_statfs` and `READLINK` ask nothing but the search of the path, as
  in Unix. A request on an open file (`FREAD`, `FWRITE`, `FTRUNCATE`, `FLOCK`,
  `DIRREAD`, `DIRNAME`, `DIRCLOSE`, `FCLOSE`, `GETCWD`) asks nothing: `FOPEN` and
  `DIROPEN` were the check, and the session bound to its job (#309, #313) is the
  only one that can use the handle. `TSTUFSPM` runs every request that names a
  path behind a directory without search and wants each refused.
- **`ufsd_resolve` takes the session** (`who`; NULL for the server's own reads of
  `/etc/passwd`, `ufsd#idr.c`). The start of a walk, a root or the working
  directory, and each directory entered after it are checked for search; the
  directory the answer names is not. A symbolic link does not open a directory its
  caller could not search: the walk of an absolute target checks the root again.
  A path that starts with a mount path is walked from the root of what is mounted
  there, so `walk_mountpath` first checks search on `/` and on each directory of
  the mount path that exists on the filesystem holding it (the mount point need not
  exist, UFSD126W: the check ends at the first missing name). `/priv/m/x` is refused
  where `/priv/x` is, when `/priv` is closed (security review of #352).
  Cost: one inode read for the start of a walk; each directory entered is the inode
  the walk reads anyway. `frame.max` is 1,488 (1,312 before; the walk).
- **Owners are numbers.** The inode of format 2 carries uid and gid; `UFSD_DINODE`
  has them as decimal text (`owner[9]`, `group[9]`), which is how the storage layer
  built them already and how `ufsd_f2_ino_write` writes them back (digits only).
  New objects get `ufsd_prm_text(uid)` and the group text of the parent directory;
  before this step the session's user id text was put there, which the writer did
  not parse, so a new file on a format 2 disk was uid 0. A name that does not fit
  (a uid over 99,999,999) creates nothing (`UFSD_RC_EACCES`).
- **Create mask: the plan's "mask" is the mode asked for.** `ufs_set_create_perm`
  was a value of the handle that mvsMF sets to the mode a client wants
  (`ussapi.c`, 0755 at the start), which cannot be a mask (a file would then be 0022).
  It is the permission of what is created, sent in the mode word of `FOPEN`
  (`UFSD_OPEN_PERM`, bits 8 to 19) and behind the NUL of the path of `MKDIR`, from
  the first call of the setter on. Until it is called nothing is sent and a file is
  `0644`, a directory `0755`, as before. A path of 252 to 255 characters (one byte
  of mode) creates a file with the default; `MKDIR` of such a path with the bits set
  is `INVALID`. A real umask, session state, would be a new request.
- **CHMOD and CHOWN** as in C.5; `CHMOD` of a caller outside the file's group drops
  setgid, and a change of owner or group of a regular file drops setuid and setgid,
  for uid 0 as well (Linux clears them for any caller on a regular file). A mode
  of more than twelve bits is `INVALID`, a uid or gid of nine digits is `INVALID`.
- **`UTIME`**: given times need the owner or uid 0, the current time also write.
- **Sticky**: the entry's owner or the directory's owner, else `UFSD_RC_PERM`
  (Linux; POSIX allows `EACCES` or `EPERM`). `RENAME` over a name applies it to the
  replaced entry too, and a directory that changes its parent needs write on itself.
- **`ufs_diropen` stores the code UFSD answered** (it did not, so a refused
  `DIROPEN` could not be told from any other failure). Noted for the books.
- **Not in 2.0.0**: ACLs, a umask in the session, `access()` with the real uid
  (UFSD has one uid), a limit on hard links to files the caller does not own
  (Linux `protected_hardlinks`).
- **Memory.** `code.UFSD` 227,168 (limit 233,472 now; 220,824 before this step: 6,344
  for `ufsd#prm.c`, the checks and the two requests); `code.libufs` 29,312 (limit
  29,528; 28,264 before); `sess.slot` 660, `csa.*` and `request.peak.f2` as before.
  A request block, a session and the control blocks in common storage do not
  change.
- **Tests.** `TSTUFSPM` (host): the decision for 512 modes x 7 accesses x 5 kinds of
  caller, its edges, `CHMOD` and `CHOWN` rules, then the scenarios of
  `test/common/prmbat.h` as five users over a RAM volume: each rule let through once
  and refused once. `TSTUFSPR` (MVS) runs the same scenarios against the server as
  an authorized task taking the identities with `ufs_setids`. `TSTUFSPU` (MVS): an
  unauthorized program reads a file it may read and is refused one it may not, and
  `test/stc/perm.sh` adds files of root's (an authorized job seeds them). The
  tests that are about the disk, not the permissions (`TSTUFSLS`, `TSTUFSWR`,
  `TSTUFSMX`, `TSTUFSFN`, `TSTUFSDB`, `TSTUFSDH`, `TSTUFSFH`), take uid 0.

### Not measured

- **System storage per mount** (`DYNALLOC`, `OPEN`): outside UFSD's own `GETMAIN`.
  Measured in the first PR of C.7 (#291), on test disks of 1 to 2 MB: 64
  mounts take 122,880 bytes of the free private area, 1,260 bytes of the TIOT
  and 96 bytes of LSQA a DEB (see C.7). Not measured: a large format 2 disk,
  where the fixed part is up to 4,096 bytes a mount.
- **Real storage** (frames in use) as against address space: the figures above are
  address space; a page that is never touched costs no frame, and the 64-byte
  spill of a 4,160-byte block makes both of its pages touched.
- **CSA page rounding**, and the stack depth of the deepest call chain (the spike
  measured 1,104 bytes for the allocator alone).
- The format 2 figures of the tables above are the spike's, not production code's; the read side as built is in "Step B, reading format 2".

---

## Step D — mounting from a Unix layer (on demand)

`UFSDPRM` remains the equivalent of `/etc/fstab`: the root filesystem cannot
be described by a file on itself. A Unix layer that reads its own
`/etc/fstab` at boot needs three requests, all for authorized callers only:

| Request | Meaning |
|---|---|
| `MOUNT dsn path mode [options]` | Same as `F UFSD,MOUNT`. Lasts until UFSD stops; only `UFSDPRM` mounts are permanent. |
| `UNMOUNT path` | Same as `F UFSD,UNMOUNT`. `EBUSY` while a file is open on it. |
| `MOUNTLIST` | The mount table, for `/etc/mtab` and `df`. |

Two options join `MODE` and `OWNER`: `NOSUID` (setuid and setgid are ignored
on that filesystem) and `NOEXEC`.

Step D starts when a Unix layer that will use it is ready to.

---

## Decisions

| Decision | Choice |
|---|---|
| Transport | SVC only; the SSI is removed in 2.0.0 |
| SVC number | 238 (default, changeable at start) |
| Identity of an unauthorized caller | ACEE user id (of the address space) mapped through `/etc/passwd`, else `nobody` |
| Who may set identity | Authorized callers only, with `SETUSER`; until then they are `nobody` |
| Permission model | POSIX mode bits; uid 0 is root; no RACF check per operation |
| Mount configuration | `UFSDPRM` stays; no `/etc/fstab` in UFSD |
| Disk format 2 | 4.4BSD UFS1, big-endian, if the spike (B.1) confirms it is practical |
| Default disk format of UFSFMT from 2.0.0 | Format 2; format 1 with `FORMAT 1` |
| Storage layer | One per format behind an internal interface (B.2); the server carries format 2 only (board, 2026-12-24) |
| Format 1 in the server | Removed in 2.0.0. A format 1 disk is refused with a message that names UFSMIGR and is never written. UFSMIGR, a batch program that runs without the server, copies it to a format 2 disk (board, 2026-12-24) |
| Memory limits of the code | Since 2.1.0: UFSD load module 196,608 bytes, libufs 32,768 (board, 2027-01-01). 2.0.0: 233,472 for UFSD (lowered by the board, 2026-12-24), 225,280 from S3, 192,512 from S4; libufs 29,528. Every further rise needs a decision of the board |
| `/etc/passwd` source | `/etc` as a client sees it: the root, or a filesystem mounted at `/etc`; it holds no passwords, those stay with RAKF |
| File locks | Whole-file advisory locks in 2.0.0; byte ranges later |
| Mount limit | 64 in 2.0.0 |
| Version | Steps A, B and C: 2.0.0, one release (board, 2026-12-22) |
| Storage | The limits of "Memory budget"; every PR of steps B and C quotes `tools/mem-budget.py --peaks --check` |
| Group cache and indirect block buffer of format 2 | One for all mounts, a start parameter `CGBUF(n)` (1 to 64, default 8), no group reserved for a mount; a mount's own limit is its fixed part (board, 2026-12-22) |

## Open questions

- The results of the spike (B.1): record size against fragment size, the
  defaults for fragment and cylinder group size, where the code page goes.
- `UFSFILE` takes 12,288 bytes of address space per open file, 4,096 more than
  a size of 8,184 bytes would, and `ufs_diropen` reads a whole directory into
  the client's heap (112 bytes per entry): whether libufs changes is not decided
  here, the budget only says "no growth".
