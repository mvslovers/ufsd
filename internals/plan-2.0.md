# UFSD 2.0 — a filesystem for Unix on MVS 3.8j

Status: **plan**, December 2026. Tracking issue: #204.

UFSD is the filesystem server of MVS 3.8j. Its disks are BDAM data sets, and
any address space can reach them: FTPD, HTTPD, mvsMF and batch programs share
one tree. This plan turns UFSD into a filesystem that a Unix layer can sit on
without bringing a filesystem of its own:

- POSIX-style requests: rename, links, symbolic links, chmod, chown, utime,
  truncate, statfs;
- files and directories of practical size;
- names of up to 255 characters;
- Unix permissions that are actually enforced, against an identity the caller
  cannot forge;
- callers that need no APF authorization.

The work comes in four steps. Step A changes no disk format and ships first.
Steps B and C make UFSD 2.0.0. Step D waits for a Unix layer that wants it.

| Step | Content | Disk format | Release |
|---|---|---|---|
| A | New requests, double indirect blocks, larger directories | unchanged | 1.7.0 |
| B | Disk format 2: long names, numeric uid/gid, 64-bit sizes; UFSFMT writes format 2 by default | new | 2.0.0 |
| C | SVC transport replaces the SSI; identity from the caller's ACEE; permission enforcement | unchanged by C | 2.0.0 |
| D | mount, unmount and the mount list as requests | unchanged | after 2.0.0, on demand |

The disk format today is described in [`ufsdisk-spec.md`](ufsdisk-spec.md)
(called *format 1* below). Section numbers in this plan refer to it.

---

## Step A — requests and sizes on format 1 (1.7.0)

Nothing in step A changes what is on disk, so a disk written by 1.7.0 still
mounts on 1.6.x, with one exception named under A.2.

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
the exception mentioned above: UFSD 1.6.x and older read it only up to that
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

## Step B — disk format 2 (2.0.0)

Format 2 changes three structures: the boot block, the inode and the
directory entry. The superblock, the free block chain and the free inode
cache stay as they are.

### B.1 Telling the formats apart

| Field | Format 1 | Format 2 |
|---|---|---|
| boot `type` (0x00) | `2` | `3` |
| boot `check` (0x02) | `0xFFFD` | `0xFFFC` |
| boot `version` (0x18) | `0` or `1` | `2` |

UFSD before 2.0.0 accepts only `type == 2` (section 11), so it refuses a
format 2 disk with `UFSD044E` instead of misreading it. UFSD 2.0.0 accepts
both and keeps the format per mounted disk.

### B.2 Inode (128 bytes)

```
Offset  Size  Type       Field      Format 2 meaning
------  ----  ---------  ---------  ----------------------------------------
0x00    2     UINT16     mode       File type + permission bits (as format 1)
0x02    2     UINT16     nlink      Link count
0x04    4     UINT32     uid        Owner, numeric
0x08    4     UINT32     gid        Group, numeric
0x0C    2     UINT16     codepage   Code page (0 = default EBCDIC)
0x0E    2     UINT16     flags      Reserved, zero
0x10    8     UINT64     size       File size in bytes
0x18    8     time64_t   atime      Last access (ms since epoch)
0x20    8     time64_t   mtime      Last data change
0x28    8     time64_t   ctime      Last status change (Unix meaning)
0x30    76    UINT32[19] addr       16 direct, single, double, triple indirect
0x7C    4     BYTE[4]    spare      Zero
```

Timestamps are always milliseconds since the epoch (format 1's `UFSTIMEV2`);
the dual-format detection of section 5.2 does not apply. `ctime` follows Unix:
it changes with the inode, not only at creation.

`addr[18]`, the triple indirect block, stays unused in 2.0.0. With 4 KB and
8 KB blocks the double indirect range already exceeds the largest filesystem
UFSFMT writes; with 1 KB blocks a file is limited to about 64 MB.

### B.3 Directory entry, variable length

Format 2 uses the 4.2BSD layout: records of variable length that never cross
a block boundary.

```
Offset  Size     Type    Field    Description
------  -------  ------  -------  ---------------------------------------
0x00    4        UINT32  ino      Inode number; 0 = unused record
0x04    2        UINT16  reclen   Length of this record, a multiple of 4
0x06    1        UINT8   type     File type (same values as mode >> 12)
0x07    1        UINT8   namelen  Length of name, 1..255
0x08    namelen  char    name     EBCDIC, followed by at least one NUL
```

- The minimum record is 12 bytes; a 255-character name takes 264.
- The last record of a block extends to the end of the block.
- Removing an entry adds its `reclen` to the record before it, or sets
  `ino = 0` when it is the first in the block.
- A new entry goes into the first record whose slack, `reclen` minus the
  space its own name needs, is large enough; it splits that record.
- `type` lets a directory listing show file types without reading each
  inode.

A 4 KB block holds 60 entries of 59-character names (format 1: 64) and about
200 entries of names of 11 characters or fewer.

### B.4 UFSFMT

- UFSFMT writes **format 2 by default**.
- Format 1 needs an explicit `FORMAT 1` statement in `SYSIN`. UFSFMT then says
  so in its listing, so a format 1 disk is never written by accident.
- The root directory and its `.` and `..` are written in the layout of the
  format chosen.
- New statements `UID n` and `GID n` set the numeric owner of the root
  directory on format 2. `OWNER` and `GROUP` keep working: on format 1 they
  are stored as today, on format 2 they name that uid and gid in the
  `/etc/passwd` and `/etc/group` UFSFMT writes (C.4).

### B.5 ufsd-utils

`ufsd-utils` reads and writes both formats. `create` writes format 2 by
default and takes `--format 1`. A new `convert` command copies a format 1
image into a new format 2 image: names unchanged, owners mapped through a
`passwd` file, timestamps converted. Converting happens on the host because
it needs a second image anyway.

### B.6 Done when

- UFSD 2.0.0 mounts format 1 and format 2 disks, side by side.
- UFSD 1.7.0 refuses a format 2 disk with `UFSD044E` (measured).
- Host tests cover directory records: insert, remove, coalesce, a block that
  fills up exactly, names of 1 and 255 characters.
- A format 1 image converted by `ufsd-utils convert` mounts and lists the same
  tree.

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

- **Unauthorized caller:** the SVC routine takes the user id from the caller's
  ACEE (the task's `TCBSENV`, otherwise the address space's `ASXBSENV`) and
  UFSD maps it through `/etc/passwd`. A caller without an ACEE, or with a
  user id that has no entry, runs as `nobody` (uid and gid 65534).
- **Authorized caller:** may set uid, gid and the supplementary groups of its
  session with `SETUSER`. This is how FTPD, HTTPD and a Unix kernel act for a
  user they have signed on themselves. The format 1 form of `SETUSER`, a user
  id and a group name, stays and is mapped through the same files.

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

On a **format 1** disk the same rules apply. The stored owner and group names
are mapped to numbers through the same tables, and `CHOWN` stores a name.

The mount option `OWNER(user)` of `UFSDPRM` stays, as a coarse limit on top of
the permission bits. On format 2 disks it is no longer needed.

### C.6 Memory

Per session: 72 bytes of identity (uid, gid, 16 groups), 4.6 KB for 64
sessions. The user and group tables: at most about 40 KB. The SVC routine
and its copy of the anchor address: under 4 KB of CSA.

### C.7 What clients must do

- Relink with libufs 2.0.0. The library issues the SVC instead of
  `IEFSSREQ`. Its function calls are unchanged; new ones are added.
- A client that authorized itself only to reach UFSD no longer needs to.
- A client acting for other users (FTPD, HTTPD, mvsMF) calls `SETUSER` with
  the identity it signed on, and is told by `EACCES` when that user may not
  do what was asked.
- A client linked with an older libufs finds no subsystem `UFS1`, so it fails
  cleanly at session open rather than doing anything wrong. UFSD 2.0.0 and
  the products that link libufs are released together.

### C.8 Done when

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
on that filesystem) and `NOEXEC`. The limit of 16 mounts is reviewed in the
same step.

Step D starts when a Unix layer that will use it is ready to.

---

## Decisions

| Decision | Choice |
|---|---|
| Transport | SVC only; the SSI is removed in 2.0.0 |
| SVC number | 238 (default, changeable at start) |
| Identity of an unauthorized caller | ACEE user id mapped through `/etc/passwd`, else `nobody` |
| Who may set identity | Authorized callers only, with `SETUSER` |
| Permission model | POSIX mode bits; uid 0 is root; no RACF check per operation |
| Mount configuration | `UFSDPRM` stays; no `/etc/fstab` in UFSD |
| Default disk format of UFSFMT from 2.0.0 | Format 2; format 1 with `FORMAT 1` |
| Version | Step A: 1.7.0. Steps B and C: 2.0.0 |

## Open questions

- Whether the 16-mount limit is raised in 2.0.0 already, and to what (memory
  per disk table entry).
- Whether `/etc/passwd` should also be readable from a PDS member, for a site
  that starts UFSD before its root filesystem is set up.
- Whether file locking (`fcntl`-style advisory locks) belongs in 2.0.0.
