# Changelog

UFSD is a virtual file system server for MVS 3.8j: a started task that owns
the disks of a Unix-like file system and serves it to programs in other
address spaces through the `libufs` client library.

Earlier releases are described on their GitHub release pages.

## 2.1.0

**2.1.0 replaces 2.0.0 directly** (ufsd#641). The release has the FMID `TUFS210`.
A system on 2.0.0 (`TUFS200`), on any release of the 1.5.x line (`TUFS150` to
`TUFS154`), or on a release candidate of 2.0.0, 2.0.0-rc1 (`TUFS2R1`) or
2.0.0-rc2 (`TUFS2R2`), upgrades directly: 2.1.0 deletes these eight functions
and nothing older (see `docs/installation.md`, section 10).

### Added

- **Open and remove relative to an open directory** (ufsd#645). `libufs` has
  four new functions. `ufs_diropenat`, `ufs_removeat` and `ufs_rmdirat` take
  an open directory and the name of one entry in it, so that what they act on
  stays the same when that directory, or one above it, is renamed and
  something else takes its name. `ufs_ldiropen` is `ufs_diropen` that does not
  follow a symbolic link in the last component of the path.
  - The name is exactly one entry: an empty name, `.`, `..` or a name with a
    `/` is refused ("invalid", 20), by the server as well. Names of 255
    characters work.
  - A symbolic link is never followed: `ufs_removeat` removes the link itself,
    `ufs_diropenat` and `ufs_rmdirat` answer "not a directory" (36).
  - On a mount point `ufs_diropenat` answers 80, `ufs_rmdirat` 20 and
    `ufs_removeat` "is a directory" (40).
  - If the open directory has been removed the answer is "not found" (28), if
    its filesystem has been unmounted "I/O error" (52).
  - Permissions and read-only mounts apply as for `ufs_diropen`, `ufs_remove`
    and `ufs_rmdir`, and are checked on every call.
  - The structures of `libufs.h` are unchanged, so a program built with
    `libufs` 2.0 keeps working. A program that uses the new functions needs a
    UFSD 2.1.0 server; a 2.0.0 server answers them with "not implemented" (24).

## 2.0.0

There is no release 1.6.0 and no release 1.7.0: what was planned for them
ships with 2.0.0. A system on any release of the 1.5.x line (`TUFS150` to
`TUFS154`), or on a release candidate, 2.0.0-rc1 (`TUFS2R1`) or 2.0.0-rc2
(`TUFS2R2`), upgrades directly: 2.0.0 deletes these seven functions and nothing
older (see `docs/installation.md`, section 10).

**SMP installs the load library through a DD name of its own** (ufsd#413).
`UFSD.LINKLIB` keeps its name, but SMP now knows it as `UFSLINK` instead of
`LINKLIB`, the name the SMP procedures use for `SYS1.LINKLIB`. With the old
name a later SMP run of those procedures, without a statement for the library,
acted on the system library. The shipped install and accept jobs need no edit.
An SMP job of your own for release 2.0.0 (`RESTORE`, for example, or a removal
job taken from an earlier release) needs
`//HMASMP.UFSLINK DD DISP=SHR,DSN=UFSD.LINKLIB`; the removal jobs of
`docs/uninstall.md` carry it. A removal job that lacks it ends with
`HMA2833 ** UFSLINK DDCARD MISSING`: read the section on that message there
before you submit anything again.

**Already released in 1.5.3.** The check of #195, by which `UFSFMT` refuses a
block size that is not a power of two, is not new in 2.0.0; format 2 takes 4096
or 8192 only. The other fixes of 1.5.3 (#171, #201) concern the free block list
of format 1. The server of 2.0.0 does not use that list: it mounts format 2
only, and a disk of 1.x has to be converted with `UFSMIGR` before it can be
mounted. All three are described in the section 1.5.3 below.

**Already released in 1.5.4.** The fixes of 1.5.4 are not new in 2.0.0 either.
The section 1.5.4 below describes them. The rows under "Fixed" here for
ufsd#376, #393, #402, #409, #462, #467, #509 and #553 are about faults that
1.5.4 has fixed too. 2.0.0 has these fixes of 1.5.4, though the commands,
messages and return codes are not the same everywhere (see below): #392, #398,
#401, #411, #416, #432, #461, #469, #500, #514, #567 and #569. The other two do
not apply to the server of 2.0.0: #453, because it searches no inode list for
free blocks, and #486, because it mounts format 2 only, whose superblock it
checks in its own way. `UFSMIGR` refuses a disk of format 1 whose inode count
does not fit the block size.

Where 2.0.0 behaves differently from what the section 1.5.4 says:

- A name below a regular file is answered with "not a directory" (36), where
  1.5.4 says it is not found (#392).
- A file that was removed while it was open is released by its last close, by
  `P UFSD` and by `F UFSD,UNMOUNT`, as in 1.5.4. After an abend or `FORCE`
  its space stays in use until `UFSFSCK` with `REPAIR` frees it, not
  `MODIFY UFSD,REBUILD` (#398). When `P UFSD` or `UNMOUNT` cannot release such
  a file, the disk is not marked clean and `UFSD182W` is issued (ufsd#589).
- A directory is searched up to the first block that cannot be read. A name
  behind that block is answered with "I/O error" (52), also where 1.5.4 would
  have found it (#416).
- `rmdir`, and `rename` onto a directory, can answer "not empty" (60) instead of
  52 when a directory cannot be read. Nothing is removed (#432).
- A data set with a block size below 4096 is not mounted. There is no scan for
  free inodes: format 2 keeps a map of them (#500).
- The first extra block of a large file is needed after 12 blocks (48 KB at a
  block size of 4096), not after 16 (#567).
- Where the section 1.5.4 says that `MODIFY UFSD,REBUILD` releases blocks or
  lets them be used again, check the disk with `UFSFSCK` instead: `REBUILD`
  skips a disk of format 2 (`UFSD072I`).

`UFSMIGR` copies what the old disk holds. Damage that an earlier release did
there, as the section 1.5.4 describes it under "The upgrade does not repair", is
not repaired by the conversion.

### Added

- **Disk format 2, the UFS file system of 4.4BSD (UFS1)** (ufsd#233, ufsd#235,
  ufsd#237). It is the only format UFSD 2.0.0 mounts, and `UFSFMT` writes it
  unless `FORMAT 1` is given. A file name may have 255 characters (59 before),
  and a file may grow to 4 GB − 1 (4,259,840 bytes before, at a block size of
  4096). Owners and groups are numbers on the disk. `UFSFMT` takes the new
  statements `FORMAT`, `UID`, `GID` (both 0 unless given), `FRAGSIZE` (1024)
  and `GROUPSIZE` (16 MB), and without `INODES` it sets up one inode for each
  8192 bytes. The block size is 4096 or 8192; UFSD writes to a disk of 4096
  only and mounts one of 8192 read-only (`UFSD164I`). The new parameters
  `BLKBUF(n)` and `CGBUF(n)` of the `ROOT` statement set how many block
  buffers and cylinder group buffers UFSD keeps for the disks it writes (1 to
  64, 8 each by default). With the longer names, `name` in `UFSDLIST` holds 256
  bytes where it held 60.

- **UFSMIGR, the conversion of a disk of format 1 to format 2** (ufsd#324).
  UFSD 2.0.0 mounts format 2 only (`UFSD041E`); a disk that UFSD 1.x wrote is
  copied by this batch program into a disk of format 2 that `UFSFMT` made. It
  runs without the server, from the load library of the release, and never
  writes the old disk, which stays as the way back to the release you came
  from. Files, directories, hard links and symbolic links keep their
  contents, permission bits, code pages and times (a time after January 2038,
  which format 2 cannot hold, becomes 2038-01-19 03:14:07, as in `ufsd-utils
  convert`, and the report counts them). The owner and the group of a file
  are names in format 1 and numbers in format 2: each name is looked up in
  `/etc/passwd` and `/etc/group` of the target, which `UFSFMT` wrote, and in
  the data sets `PASSWD` and `GROUP` of the job, by the rules of `ufsd-utils
  convert`. The program looks at everything first, and writes nothing when a
  name has no entry (every such name is listed, return code 8; `NOBODY` maps
  them to 65534 instead), when the target holds more than the `/etc` of
  `UFSFMT`, or when the target is too small. `CHECK` does all of that without
  the copy. The member is `UFSMIGR` of `UFSD.LINKLIB`, a sample job is in
  `UFSD.SAMPLIB(UFSMIGR)`. Return codes: 0 converted, 4 converted with objects
  left out or times cut, 8 refused (nothing written), 12 a read or write
  failed (a target that was written to is formatted again).

- **UFSFSCK, the check and repair of a disk of format 2** (ufsd#238). A batch
  program that runs without the server, from the load library of the release; a
  sample job is in `UFSD.SAMPLIB(UFSFSCK)`. Allocate the data set `DISP=OLD`
  and run it only while UFSD does not have the disk mounted. `CHECK`, the
  default, reports and writes nothing; `REPAIR` sets right what the inodes
  decide. Return codes: 0 consistent, 4 everything found was repaired, 8
  something is wrong or left over (the report says what), 12 nothing could be
  checked. It takes the place of `MODIFY UFSD,REBUILD`, which skips a disk of
  format 2.

- **Symbolic links** (ufsd#212): the new requests `SYMLINK` (`0x0036`),
  `READLINK` (`0x0061`) and `LSTAT` (`0x0062`) with the library functions
  `ufs_symlink`, `ufs_readlink` and `ufs_lstat`. A path follows the links it
  crosses, at most 8 in one path, then the new code `UFSD_RC_LOOP` (76) is
  returned. `ufs_stat`, `ufs_fopen`, `ufs_chgdir` and `ufs_diropen` follow a
  link in the last name too; `ufs_lstat`, `ufs_readlink`, `ufs_remove` and
  `ufs_symlink` do not.

- **Rename, hard links, file times and file system totals** (ufsd#213): the new
  requests `RENAME` (`0x0034`), `LINK` (`0x0035`), `UTIME` (`0x0063`) and
  `STATFS` (`0x0064`) with the library functions `ufs_rename`, `ufs_link`,
  `ufs_utime` and `ufs_statfs`. `ufs_rename` renames or moves a file or a
  directory within one file system and replaces an existing file or empty
  directory. `ufs_link` gives a file a second name; a directory gets none.
  `ufs_utime` sets the access and the modification time, and `ufs_statfs`
  returns the block size, the blocks and inodes (total and free), the longest
  name and the mount flags. Two paths on different file systems get the new
  code `UFSD_RC_XDEV` (80); `UFSD_RC_PERM` (84), `UFSD_RC_MLINK` (88) and
  `UFSD_RC_BUSY` (92, a mount point) are new too.

- **A new request, `FTRUNCATE` (`0x0025`), and the library function
  `ufs_ftruncate(fp, length)`** (ufsd#214). It sets the size of a file that is
  open for writing. A shorter size gives back the blocks past the new end, with
  the indirect blocks that become empty, and zeros the rest of the block that
  ends the file, so that the cut data does not come back when the file grows
  again. A longer size sets the size and takes no block: the new range is a hole
  that reads as zeros. The position of the handle does not move. The library
  sends the text collected by `ufs_fputs` and `ufs_fputc` first, and drops the
  bytes that `ufs_fgets` and `ufs_fgetc` have read ahead and not returned. The
  return codes are in the _UFSD Reference_ (the entry `ufs_ftruncate`).

- **A new request, `FLOCK` (`0x0026`), and the library function
  `ufs_flock(fp, op)`** (ufsd#290). It locks the whole of an open file, shared
  (`UFS_LOCK_SH`) or exclusive (`UFS_LOCK_EX`), or releases the lock
  (`UFS_LOCK_UN`), with or without waiting (`UFS_LOCK_NB`). The lock is
  advisory: a program that does not ask is not stopped. It belongs to the open
  file, not to the program, so two handles of one file conflict even in one
  session. It ends with the unlock, with `ufs_fclose`, with the end of the
  session, and when the client's address space ends: a client that abends
  leaves nothing locked. A call that must wait is parked in the server, which
  goes on serving others, and returns when the lock is granted, in the order the
  calls arrived; at most 16 calls wait at a time (the 17th gets `UFSD_RC_NOREQ`).
  Without `UFS_LOCK_NB` a conflict makes the call wait; with it the call returns
  the new code `UFSD_RC_WOULDBLOCK` (96). The server notices an address space
  that has ended when a lock conflicts and, every 5 seconds, while a call is
  parked: it then releases the session as `SESSIONS PRUNE` does (`UFSD052I`).
  A call whose job has ended is never granted the lock or answered in between.
  The lock table is one allocation of 216 bytes at start; a held lock takes no
  storage of its own. There are no byte-range locks.

### Changed

- `UFSFMT` refuses a format 2 layout of more than 240 groups (ufsd#273): UFSD
  mounts at most 240 (`UFSD124E`), and `UFSFMT` used to format such a disk with
  return code 0. It ends with `UFSFMT105E GROUPSIZE n GIVES n GROUPS ... GIVE A
  GROUPSIZE OF AT LEAST n` and return code 8, before it writes a byte: it reads
  the data set to learn its size, so a file system that was on it is still there.
  At the defaults 240 groups are 983,040 blocks of 4096 bytes (3840 MB); a data
  set of up to 983,295 blocks still gives 240 groups, because a last group that
  is too small is dropped, and 983,296 blocks are refused. With `GROUPSIZE 1` the
  limit is about 240 MB. The limit of UFSD is unchanged.
- **A disk is marked clean only when every write at the close went through**
  (ufsd#370). At `UNMOUNT` and at the stop of the server, the clean mark of a
  disk mounted read/write is written last and on its own, after everything else
  is on the disk. When such a write fails, `UFSD130W` is issued and the disk stays
  not clean: check it with `UFSFSCK`.
- **A request that failed half way is not forgotten at the unmount**
  (ufsd#374, ufsd#378, ufsd#390). A request on a disk mounted read/write can
  end half done: a change does not reach the disk (a write fails, or the block
  that is to be changed cannot be read), a block cannot be read, or the server
  gets no storage for a work buffer of the request. Half of the request may
  then be on the disk. The disk is not marked clean at `UNMOUNT` or at the
  stop, however well the later requests go, and `UFSD182W`
  (`NOT MARKED CLEAN AFTER AN I/O OR STORAGE ERROR`) is issued in the place of
  `UFSD131I`: check the disk with `UFSFSCK`. A read error or a shortage of
  storage counts also when the request only read, or had not written anything
  yet: it costs one run of `UFSFSCK`. A disk mounted read-only is not
  affected. When the clean mark cannot be taken off at the mount, the disk is
  mounted read-only, with `UFSD181W` and `UFSD164I`; before, it was mounted
  read/write and still said "clean".
- **A disk that gets no storage for its buffers is mounted read-only**
  (ufsd#381). A disk mounted read/write is written through two buffers in the
  storage of the server. Without the block buffer it was mounted read/write all
  the same, and one failed write of an inode could then leave a file
  inconsistent. It is now mounted read-only and not changed, as a disk without
  the other buffer already was. Both cases say so with
  `UFSD183W dsn: NOT ENOUGH STORAGE FOR THE DISK BUFFERS` before `UFSD164I`:
  give the server a larger `REGION` or smaller `BLKBUF` and `CGBUF` values, and
  start it again (all three are read at the start). `UFSMIGR` ends with
  `UFSMIG026E` in that case.
- **UFSD mounts disks of format 2 only** (ufsd#322). A disk of format 1, the
  layout of every release before 2.0.0, is refused when it is mounted, as the
  root or by `MOUNT`, with `UFSD041E ddname: FORMAT 1 DISK, CONVERT IT WITH
  UFSMIGR`. It is only read to tell what it is, never written. A refused root
  ends the server (`UFSD061E`); a refused `MOUNT` leaves the server as it was.
  The code for format 1 is no longer in the load module, 26,032 bytes less
  (`tools/mem-budget.py`), and a mount takes 512 bytes less address space.
  With it go the free list scan (`UFSD070I`, `UFSD076I`), the rebuild at mount
  (`UFSD158I`, `UFSD159W`), `F UFSD,REBUILD` for a format 1 disk (`UFSD073I`,
  `UFSD074I`, `UFSD075E`: the command now only skips every disk with
  `UFSD072I`) and the reclaim of unlinked inodes at mount (`UFSD160I`,
  `UFSD161W`): a format 2 disk is checked with `UFSFSCK`. `UFSFMT` still writes
  format 1 when `FORMAT 1` is given, and says so in `UFSFMT18I`.
- The load module `UFSD` is 1,752 bytes shorter (ufsd#330): the DD name of a
  mount (`UFD00001`, `UFD00002`, ...) is built by hand, and the C library's
  formatted-output code is no longer linked into the module for it. The names
  are the same as before. After 99,999 mounts in one run the number wraps to
  `UFD00000` and on; the old code wrote one byte past its buffer there.
- The load module `UFSD` is 952 bytes shorter (ufsd#330): five functions that
  nothing in the product called any more are gone from it (the counters of the
  block buffer and of the cylinder group cache, the second name of the indirect
  buffer, the dropping of one cached block, and the C copy of the client's push
  onto the request queue). Only the host tests used them; they carry what they
  need themselves. Nothing a program or an operator sees changes.
- The load modules `UFSD` and `UFSDCLNP` are 7,752 and 13,560 bytes shorter
  (ufsd#330): UFSD is built with LIBC/370 2.30.0, whose console formatter does
  not bring the formatter of `printf` with it. The console messages read the
  same. `UFSFMT` and `UFSMIGR` are about 4,700 bytes longer, because they keep
  `printf` for their reports. Building UFSD from source now needs CC/370 1.6.5
  and LIBC/370 2.30.0 or later.
- The load module `UFSD` is about 37,500 bytes shorter (ufsd#339): the server reads
  `DD:UFSDPRM` with BSAM and loads the SVC routine `UFSDSVC` without the C
  library's file functions. A member is read as before, lines longer than 511
  characters included, and `UFSDSVC` still comes from `STEPLIB` only. Two
  things are different. A concatenated `UFSDPRM` DD is now read to its end,
  where only the first data set was read before; the data sets need the same
  record format and length and the largest block size first. A block that does
  not fit ends the start with `UFSD106E`, but not every violation of this rule
  is reported. And a spanned record, one that a `VS` or `VBS` data set splits
  into segments, is not read any more and ends the start with `UFSD106E`.
- `FREAD` reads zeros through a hole, up to the size of the file. It used to end
  the read at the first block-map entry of 0 inside the file.
- The request block in common storage grows from 304 to 312 bytes, for the JES job id of
  a `SESS_OPEN` (ufsd#228), to 320 with the SVC transport and to 336 with the user id of
  the caller's ACEE (below). The pool of 32 blocks takes 1,024 bytes more CSA. Only UFSD and UFSDSVC, always from one install, use that
  layout; `libufs` and its clients do not see it. The session table in the server's heap
  grows by 32 bytes a slot, and by 72 with the identity.
- The text of the help line for `SESSIONS PRUNE` (`UFSD020I`) says "ADDRESS SPACE OR JOB ENDED".
- **Up to 64 file systems can be mounted, the root included** (ufsd#291). The limit was
  16, and the 16th `MOUNT` statement of the member already failed with
  `UFSD061E MOUNT: DISK TABLE FULL (16 SLOTS)`. The member may now hold 63 `MOUNT`
  statements; the 64th and later ones get `UFSD101W PARMLIB: TOO MANY MOUNT STATEMENTS
  (MAX 63)`. The file systems share the one group cache of `CGBUF(n)`, which can be
  smaller than the number of mounts. Each mount costs 592 bytes of the server's storage,
  and 16 of them are the entry in the table of mounts. UFSD reads `UFSDPRM` into a heap table
  that grows with the statements and is freed before the first request; it used to read
  it into a stack local of 3,072 bytes, which would have been 12,088 at 64. A system with
  too little storage for that table stops at start with the new message `UFSD107E`.
- **Clients reach UFSD through an SVC, not through the subsystem interface**
  (ufsd#287). UFSD installs SVC 238 when it starts (`SVC NUMBER(n)` in the
  parameter library names another, 200 to 255), checks that the slot is free,
  and gives it back when it stops, when it abends and when it is cancelled.
  A program no longer has to be authorized to open a session and use it: the
  routine reads and writes the caller's storage in the caller's own storage key,
  so a program can only name storage it may use itself, and a pointer into
  storage it may not use ends the calling task with `S0C4` and not UFSD. The
  load module `UFSDSSIR` (28,240 bytes of common storage) is replaced by
  `UFSDSVC` (1,776 bytes with the identity below). The subsystem is now `UFS2`, a name and nothing
  else. See "Read this first".
- **A program that is not authorized runs as the user of its ACEE, and only an
  authorized program may say who it acts for** (ufsd#288). The SVC routine reads
  the user id of the ACEE of the caller's address space and tells UFSD whether the
  caller is authorized (APF-authorized step, supervisor state or PSW key 0 to 7);
  the program supplies neither. UFSD maps the user id through `/etc/passwd` and
  `/etc/group` into a uid, a gid and up to 16 other groups, which the session
  carries; a program with no ACEE or with no line in `/etc/passwd` is `nobody` (uid
  and gid 65534), and its session is named for its user id all the same.
  `SETUSER` from a program that is not authorized fails with `UFSD_RC_PERM`;
  an authorized program (FTPD, HTTPD, a Unix layer) is `nobody` until it calls
  `SETUSER`, which maps a user id through the same files or takes the numbers it is
  given (`ufs_setids`). `ufs_getuser` says who the session is. The files are read
  at start and on `F UFSD,REFRESH` (`UFSD176I`); a file that is not there is said
  (`UFSD177W`), a line that is not a line is named and skipped (`UFSD178W`).
  `F UFSD,REFRESH` replaces the tables only when both files could be read: after
  a read error it keeps the ones in use and says
  `UFSD185W IDENTITY NOT REFRESHED, THE TABLE IN USE IS KEPT` instead of
  `UFSD176I`; a file that is not there is no read error. At the start there are
  no older tables, and a file that cannot be read counts as empty (ufsd#421). They
  are found as a client finds them: in the root, which is read-only for clients, or
  in a file system mounted read-write at `/etc`. `UFSFMT` writes both files, with
  `root`, `nobody` and the `OWNER` and `GROUP` of the job, on a new format 2 root, and
  no longer refuses `OWNER` and `GROUP` there. The tables take what the files hold
  (24 bytes and 16 for a user, 4 for a group, 4 for a membership: 33,808 at the
  limits of 1,024 users, 256 groups and 4,094 memberships); a session takes 72
  bytes more, 64 slots 4,608. See "Read this first".

  What this relies on: "only an authorized program may say who it acts for" holds
  only where a program cannot authorize itself. UFSD needs SVC 244 secured by RAKF
  (the FACILITY profile `SVC244`, the default on MVS/CE): a user without READ
  access to it gets return code 4 from `__autask()` and stays unauthorized. Whoever
  has READ access (the ADMIN, STARTED and STCGROUP groups on MVS/CE) can authorize a
  program and then call `SETUSER` for any user id, uid 0 included, so for UFSD
  that user is root, as intended. Where SVC 244 is not secured, any program can
  do it. The user id of an ACEE is as trustworthy as the ACEE RAKF builds; UFSD
  adds no check of its own. Not measured: TK5. The integrity of `/etc/passwd`
  rests on the mode bits below: keep both files owned by root and not writable
  by others (`UFSFMT` writes them `rw-r--r--`). A line `root` with uid 0 in
  `/etc/passwd` gives uid 0 to an MVS user `ROOT`, should there ever be one.

- **UFSD enforces Unix permissions** (ufsd#289). One module decides every check
  against the identity of the session (uid, gid, up to 16 other groups) and the
  owner, group and mode of the inode; every request that names a path asks it.
  The rules are the POSIX ones. Uid 0 passes every check, except execute on a
  file that has no execute bit at all. Anybody else is judged by the owner bits
  when the uid is the owner's, else by the group bits when the primary gid or
  one of the other groups is the file's group, else by the other bits. Every
  directory of a path needs search (`x`), a file needs `r` to be opened for
  reading and `w` to be opened for writing (also to be truncated), a directory
  needs `r` to be listed and `x` to be made the working directory; a name is
  made, removed, renamed or linked in a directory that has `w` and `x`; a
  directory that changes its parent needs `w` itself. With the sticky bit on a
  directory, removing or replacing an entry needs ownership of the entry or of
  the directory (`UFSD_RC_PERM`, as on Linux). A refusal is `UFSD_RC_EACCES` (72)
  and nothing was changed. A path that goes through a symbolic link is walked
  with the same rights: a link does not open a directory its caller could not
  search. The `OWNER()` limit of a mount stays, as a coarse limit on top.
  New objects belong to the uid of the session and to the group of the directory
  they are made in (the owner of a new file on a format 2 disk was uid 0 before,
  as the user id was text and the disk stores numbers). A request on a file that
  is already open (`FREAD`, `FWRITE`, `FTRUNCATE`, `FLOCK`, `DIRREAD`) asks
  nothing more: it was checked when the file was opened, and a mode taken away
  from an open file does not close it.
- **Two new requests, `CHMOD` (`0x0065`) and `CHOWN` (`0x0066`), and the library
  functions `ufs_chmod(ufs, path, mode)` and `ufs_chown(ufs, path, uid, gid)`**
  (ufsd#289). `CHMOD` sets the twelve permission bits (setuid, setgid, sticky and
  `rwxrwxrwx`; UFSD stores and returns them and runs no programs, so what setuid
  means is for the layer above); the owner and uid 0 may, anybody else gets
  `UFSD_RC_PERM`; a caller who is not uid 0 and not in the file's group loses the
  setgid bit. `CHOWN` sets owner and group (`UFS_NOID` leaves one as it is): only
  uid 0 may change the owner; the owner may give the file to a group that is its
  primary or one of its other groups; anything else is `UFSD_RC_PERM`. A regular
  file whose owner or group changes loses its setuid and setgid bits. Both follow
  a symbolic link in the last component, set the change time, and are refused on a
  read-only mount and by `OWNER()` like every other write. `UTIME` with times needs
  the owner or uid 0, with the current time also write permission.
- **`ufs_set_create_perm` is sent to UFSD** (ufsd#289). Until it is called, a
  file is created `rw-r--r--` and a directory `rwxr-xr-x`, as before. After it,
  the value (the twelve bits, setuid and sticky too) is the permission of every
  file and directory the handle creates, except that setgid is dropped unless the
  caller is in the group of the directory (as `CHMOD` does). The setter returns
  the old value, and `ufs_get_create_perm` says 0755 at the start although a
  handle that never set it creates files `rw-r--r--`: 0755 is the value to hand
  back. Setting 0755 while the handle still runs on its start (set a value,
  create, set 0755 "to restore") puts it back on the defaults, so the next file
  is `rw-r--r--` again. There is no separate mask. A path of 252 to 255
  characters creates with the default even after the setter, as its request has
  no room for the bits.

### Fixed

| Before | Now |
|---|---|
| A client that was cancelled, detached or abended while its call was in the SVC routine left its request block, its transfer buffer and its count of requests in flight behind for the life of the server, and the server posted an ECB that no one waited on any more. Any program could use up the 32 request blocks that way, and a later `P UFSD` ended with `UFSD098W` and kept the common storage (ufsd#307). | The routine establishes a recovery before it takes anything. The block, the buffer and the count come back, either at once or when the server has finished with the request; a request it has not started is not carried out, and a waiting `FLOCK` is not granted. The routine is 2,488 bytes (1,776 before), and each call establishes and removes its recovery. A call for which MVS cannot establish it returns `UFSD_RC_NOREQ` (4) and does nothing. `UFSREQ`, `UFSCALL` and the `libufs` interface are unchanged. |
| `F UFSD,SESSIONS PRUNE` asked only whether the address space of the session's owner still existed. A batch job runs in the address space of its initiator, and the initiator keeps it when the job ends. So the session of a job that was cancelled, and of a program that ended normally without `ufs_fclose()` and `ufsfree()`, looked alive: `PRUNE` answered `0 STALE SESSION(S) RELEASED`, and the blocks of a file that had lost its last name stayed held until UFSD was restarted and the file system mounted again (ufsd#228; a 40 KB file held 10 blocks). | The session open records, besides the ASID, the ASCB, the job and step name of the job that runs in the initiator, and the JES job id. `PRUNE` releases a session whose address space is gone, whose ASID another address space has taken, or whose job or step no longer runs in the initiator. A job of the same name in the same initiator is told apart by its job id: the open of a session from the same address space under another job id releases the sessions of the job before it (`UFSD052I` for each). A session of a job that still runs is never released. A started task or TSO user is judged by its address space as before. |
| A session was found by its token alone: a request with the token of another address space's session was answered as if it came from the session's owner. | A session belongs to the address space that opened it (ufsd#309). The lookup that every request, `SESS_CLOSE` and `SETUSER` goes through compares the ASCB and the ASID of the request with those the open recorded, and a request from another address space is answered `UFSD_RC_BADSESS` (16) with trace entry `UFSD_T_BADSESS`, as for an unknown token. Nothing changes for a program that uses its own session, which is every program that goes through `libufs`. |
| A session was bound to the address space that opened it, which names the address space and not the job: an address space can run more than one job over its lifetime. | A session is bound to the job as well (ufsd#313). The SVC routine stamps the JES job id of the caller on every request, not only on `SESS_OPEN`, and the session lookup answers `UFSD_RC_BADSESS` (16) with trace entry `UFSD_T_BADSESS` when the id of the request and the id recorded at the open are both known and differ. When either is unknown, the address space alone decides, as before. Refused requests are counted per address space; the fifth, and each time the count has doubled, writes trace entry `UFSD_T_BADREPT` (`0x00F3`, token field = ASID, return code field = count). Nothing changes for a program that uses its own session. |
| When the data of a write was on the disk but the inode of the file, or the bitmaps and the superblock at the end of the request, could not be written, the write was answered as successful: `ufs_fwrite` counted every byte, although the file on the disk might not have them (ufsd#376). | The request ends with `UFSD_RC_IO` (52), counts no byte and leaves the file position where it was. `ufs_fwrite` returns a short count and `ufs_ferror` gives 52; bytes that earlier requests of the same call wrote stay counted. Data and blocks already written are not taken back. A write that stops because the data itself cannot be written, or because the disk is full, counts what it wrote, as before. |
| A directory that could not be read, because of an I/O error or for want of storage, counted as a directory without the name. `mkdir` or an open for writing of a name that was there created it a second time and could answer success; `symlink` and `rename` did the same with the new name (ufsd#393). | The request ends with `UFSD_RC_IO` (52) and creates no name; "not found" is answered only after the whole directory has been read. This holds for every request that takes a path, so one of them can now answer 52 where it answered "no such file". At a mount, a mount point that cannot be read is reported as `UFSD126W MOUNT POINT path CANNOT BE READ ON PARENT DISK`, and nothing is made below a directory that cannot be read (`UFSD122W`). At the start and at `F UFSD,REFRESH`, an `/etc/passwd` or `/etc/group` that cannot be looked up is reported as `UFSD177W /ETC/PASSWD CANNOT BE READ` (or `/ETC/GROUP`), not as `NOT FOUND`. A name that such an error has already added twice stays; `UFSFSCK` does not look for it. |
| On a damaged disk, `UFSFSCK` did not recognise every cylinder group header or superblock value that does not fit the geometry: it could report the disk as clean, abend, or, with `REPAIR`, report success and leave it damaged further (ufsd#503). | The group is reported as `TABLES OUTSIDE THE GROUP BLOCK` and `REPAIR` rebuilds it; a superblock with such a value is refused with `UFSFSC150E THE GEOMETRY OF THE FILE SYSTEM IS NOT ONE UFSFSCK READS`, and nothing is written. A disk without such damage gives the same report as before. |
| On a damaged disk whose superblock places the parts of a cylinder group so that they overlap, leave their group or lie beyond the end of the data set, or whose group block has tables that overlap, `UFSFSCK` with `REPAIR` could write to the wrong place, or report success and leave the disk damaged (ufsd#510). | Such a superblock is refused with `UFSFSC150E` and nothing is written; this includes a data set that ends before the file system does, which the job step now finds before its first write (`CANNOT READ RECORD n, THE LAST ONE OF THE FILE SYSTEM`). Overlapping tables are reported as `GROUP BLOCK TABLES OVERLAP` and `REPAIR` rebuilds the group. A disk with shifted cylinder groups is checked and not repaired (`UFSFSC151W`). A summary area that a file also claims is no longer written. A disk without such damage gives the same report as before. |
| On a damaged disk whose superblock values do not agree with each other (the fragments of a group with the cylinder values, the inodes of a group with its inode table), or whose size is not a whole number of blocks, `UFSFSCK` with `REPAIR` wrote to the disk although it could not tell where the groups lie: it could overwrite sound data and count findings as repaired (ufsd#527). | Such a disk is checked and not repaired (`UFSFSC151W`), and nothing is written. A file system of more than 16777216 blocks, more than a block number of the access method can name, is refused with `UFSFSC150E`. A disk without such damage gives the same report as before. |
| On a damaged disk whose superblock allows more than 60 bytes for a symbolic link kept in the inode, `UFSFSCK` took a longer link, which is kept in a block, for one kept in the inode: `CHECK` reported the block as wrong, and `REPAIR` marked it free and ended with return code 4, so that it could later be given to another file and the target of the link be lost (ufsd#541). | `UFSFSCK` uses no more than 60, as UFSD does: the block stays with the link. The value in the superblock is not changed. A disk without such damage gives the same report as before. |
| On a damaged disk whose superblock places the parts of a cylinder group out of order or outside their group, or the group summaries in the tables of a group, or whose group block has tables that overlap, UFSD mounted the disk and could write inodes, summaries or bitmaps to the wrong place (ufsd#524). | Such a superblock is not accepted: the mount fails with `UFSD124E` and nothing is written; a root disk of this kind stops the start. A disk whose superblock values do not agree with each other, or whose size is not a whole number of blocks, is mounted read only (`UFSD164I`). A group block with overlapping tables is not used; the request ends with `UFSD_RC_CORRUPT` (8), or 48 for a create. A disk without such damage behaves as before. |
| On a damaged disk whose superblock names a file system larger than its data set, UFSD mounted the disk read/write, although `UFSFSCK` refuses it; a request for a block behind the end of the data set ended with an I/O error (ufsd#553). | The mount reads the last block of the file system before anything may write, at the start and for `F UFSD,MOUNT`. When it cannot be read, a read/write disk is not mounted (`UFSD186E`) and is not mounted read only instead; after a `MOUNT` statement of the configuration member `UFSD123W` follows. A read-only mount is made with the warning `UFSD187W`, so that the files can still be copied off, and so is the root disk, without which the server does not start. When there is no storage for this read, the disk is not mounted (`UFSD188E`). A disk that is not mounted is left unchanged. A disk without such damage behaves as before. |
| A directory removed while a handle was open on it (`ufs_rmdir`, or `ufs_rename` onto an empty directory) left the handle usable. The inode is freed at once, and once it was used again, directory reads on the old handle were answered with the entries of the new directory, or with the content of the new file taken as entries (ufsd#397). `libufs` takes the whole listing in `ufs_diropen`, so a `libufs` program met this only while that call was running. | UFSD reads nothing for such a handle any more: a directory read reports the end of the directory, and a request for the rest of a long name ends with `UFSD_RC_NOFILE` (28). A listing that `ufs_diropen` already holds is not affected; one it is still taking when the directory goes ends there. Closing works as before. A read of bytes (`FREAD`) on any directory handle, which only a program that builds its own requests can send, now ends with `UFSD_RC_ISDIR` (40). |
| A session kept using its current directory after that directory had been removed (`ufs_rmdir`, or `ufs_rename` onto an empty directory), by itself or by another session. Once a new directory got the freed inode, relative paths of the session started there: names were read, created and removed in a directory it had never changed to (ufsd#399). | Once the current directory of a session is removed, every request of that session with a relative path ends with `UFSD_RC_NOFILE` (28) and changes nothing, also a path that starts with `..`. Absolute paths work, and after a `ufs_chgdir` to a directory that exists relative paths work again. A current directory that is renamed stays the current directory. |
| The same data set could be mounted a second time under another path, read/write too, because `MOUNT` compared only the path. Each mount keeps a superblock of its own in storage, so two mounts of which one writes could overwrite each other's data (ufsd#409). | A second mount of a data set is refused with `UFSD184E`, which names the data set and the path it is mounted at, when the mount that is there or the new one is read/write. This holds for `F UFSD,MOUNT` and for a `MOUNT` statement of the configuration member, after which `UFSD123W` follows and UFSD starts without that mount. The root data set counts as read/write. Two read-only mounts of one data set stay allowed. |
| `ufs_rmdir` of a path that ends in `.` (`.`, `/x/.`, `/x/./`) succeeded and damaged the file system: the directory was freed while its name stayed, so the next new directory or file could get the same inode, and the two names were then one object. If a file system that is mounted read/write was empty, its root directory could be freed the same way, by the path of its mount point with `/.` or `/..` at the end, such as `/tmp/.`. A path that ends in `..` otherwise ended with `UFSD_RC_NOTEMPTY` (60) (ufsd#402). | A path whose last component is `.` or `..` ends with `UFSD_RC_INVALID` (20), and nothing is changed. `ufs_rmdir` of the directory by its name, with or without a slash at the end, works as before. |
| UFSD 2.0.0-rc1, the release candidate, created the directory of a mount point without counting it in the link count of the parent directory. `UFSFSCK` with `CHECK` then reported `UFSFSC230W INODE n: LINK COUNT n SHOULD BE n` on a disk with nothing else wrong, and ended with return code 8 (ufsd#396). No release of the 1.5.x line is affected. | The directory is counted. A disk that already has the low count keeps it: run `UFSFSCK` with `REPAIR` on it once, with UFSD stopped. |
| When the server was cancelled or abended after it had answered a request and before it had posted the caller, the caller waited in the SVC routine for good: the job stayed active, with its data sets allocated, until an operator cancelled it, and the next start of UFSD did not free it (ufsd#420). | The recovery of the server posts such a caller, and so does the next start, or `UFSDCLNP`, when the recovery did not run. The call ends with `UFSD_RC_CORRUPT` (8), as every call does whose request the server was working on when it ended; the request may have been carried out. An answer of a server that stays up is not affected. |
| Every start of UFSD numbered its sessions in the same way, so after a restart a new session could get the token that a program still held from the server before. A program that kept running over the restart and then used or closed an old file handle acted on a file of the new session: data still buffered in the old handle was written into that file, and `ufsfree` of the old session ended the new one (ufsd#467). | The numbering starts at a value taken from the clock at each start, and a request with a session from before the restart is normally answered `UFSD_RC_BADSESS` (16). The number has 16 bits, so a repeat is unlikely, not impossible: close the old files and directories and call `ufsfree` before you call `ufsnew` again. The token, the request layout and `libufs` are unchanged. |
| When an existing file was opened for writing and a block could not be read or written, or storage ran short, in the middle of that request, the file on the disk could go on naming blocks that were already free. The next file written could get the same blocks, and the two then overwrote each other (ufsd#462). | The empty inode is on the disk before the first block is freed. After a failed open the file is either empty or as it was, and no other file can get a block it names. Blocks can stay allocated without belonging to a file; `UFSFSCK` with `REPAIR` gets them back. |
| A file or directory whose short last block had to move to other fragments to grow (an append, a write behind the end, `ufs_ftruncate` to a larger size, a new name in a directory) could keep naming the old fragments on the disk after they had been freed, when a read or write failed, storage ran short or the server ended in the middle. The next file written could get the same fragments, and the two then overwrote each other (ufsd#480). | The groups, the data at the new place and the inode are on the disk before the old fragments are freed, and a request that cannot write a cylinder group at its end writes no inode, directory or data block either. Such a growth writes two or three more blocks than before; an append that does not move writes as many as before. Blocks can stay allocated without belonging to a file; `UFSFSCK` with `REPAIR` gets them back. |
| A file or directory larger than 48 KB that grew by a block had the block on the disk in its index before the disk had it marked as used. When the server ended in the middle of the request, or a read or write failed in it, the file could go on naming a block that counted as free. The next file written could get the same block, and the two then overwrote each other; for a file larger than about 4 MB an index block could also be read before it had been written (ufsd#490). | The allocation is on the disk before the block is entered in the file, and a new index block is written before anything names it. A request that appends one such block writes as many blocks as before or fewer; one that appends two writes at most one more. Blocks can stay allocated without belonging to a file; `UFSFSCK` with `REPAIR` gets them back. |
| When a cylinder group could not be written, an inode that waited in the block buffer could still reach the disk: a later request needed its buffer, or an `UNMOUNT` or a stop wrote out what the buffers held. The file on the disk then named blocks that counted as free, the next file written could get them, and the two then overwrote each other. This happened with the default of 8 buffers as well as with `BLKBUF(1)` (ufsd#491). | A changed block of the buffer is written only after the cylinder groups of its disk. When they cannot be written it is held back, and an `UNMOUNT` or a stop drops it and says so (`UFSD163W`): what was not written is lost, and no file on the disk names a free block. While blocks are held back, reads go on; with `BLKBUF(1)` they are read past the buffer. A request that has to push a changed block out of the buffer before its end now writes the cylinder groups at that point, which can add a block write. |
| `F UFSD,UNMOUNT` of one file system also hit the clients of others. An open file or directory and the current directory of a session stayed tied to a place in the server's table of mounts, which the `UNMOUNT` closes up. A handle or a relative path on a file system mounted later then pointed to the next one, or to nothing: a write reported success and landed in another file system, a lock no longer kept others out. A `MOUNT` afterwards put a further file system in the free place (ufsd#400). | Handles, locks and current directories on the file systems that stay are not affected. On the unmounted file system, every access through an open handle (read, write, truncate, directory read, `FLOCK`) ends with `UFSD_RC_IO` (52), and so does a `FLOCK` that was waiting for a file of it; closing the handle works and frees it. A session whose current directory was on it gets `UFSD_RC_NOFILE` (28) for relative paths until a `ufs_chgdir`; absolute paths work. A later `MOUNT`, of the same data set too, does not revive an old handle. `UNMOUNT` still does not refuse a file system that is in use. |
| `ufs_fopen` in a write mode emptied an existing file, or created a new one, and then failed when the session already had 64 files open or all sessions together had 256 (`UFSD_RC_NOREQ`), or when the library got no storage for the handle (`UFSD_RC_IO`). The content of the file was lost (ufsd#509). | A failed open of this kind leaves the file as it was and creates none. UFSD looks for a free entry of the file table and a free descriptor before it changes anything on the disk, and `ufs_fopen` takes the storage for the handle before it sends the request. The second part is in `libufs`: a program has it once it is linked with the `libufs` of this release. |
| On a damaged disk, a cylinder group whose header does not fit the geometry was not refused in every case, and neither was growing a file or directory whose last block pointer leads behind the last cylinder group, or so far into a disk block that the data does not fit in it (ufsd#498). | Such a group is not used, and such a block pointer is refused. A request that cannot be carried out because of it ends with `UFSD_RC_CORRUPT` (8); creating a file, directory or symbolic link can end with 48 instead (ufsd#391). A disk without such damage behaves as before. |
| When the data of a write could not be written and the request had written no byte yet, the block it had added stayed in the file while the disk still counted it as free. When the server went on serving reads and then ended before another request had written, the next file written could get the same block, and the two then overwrote each other (ufsd#538). | The allocation is written to the disk before the failed request is answered. The request returns the same error as before. What the added block could still show is the matter of the next row (ufsd#539). |
| A request that added a block or fragments to a file or directory entered them in the file before their data was on the disk. When the data could not be written, or (for a file larger than 48 KB, or a short last block) the server ended in between, the file could show what the last owner of that space had left, also content of a removed file. This could happen with `ufs_fwrite`, with `ufs_ftruncate` to a larger size, with a new or growing directory and with a long symbolic link. For one of the first 12 blocks behind the end of a file, the next write then ended with `UFSD_RC_CORRUPT` (8) and the first open for writing with `UFSD_RC_INVALID` (20), and a remove left a file without a name (ufsd#539). | New blocks and fragments, with their data and zeros around it, are on the disk before the file names them. When they cannot be written, the request ends with `UFSD_RC_IO` (52) as before, the space is free again and the file does not show it; writing, opening for writing and removing the file work once the disk can be written again. A request that adds fragments can write one more block than before. A file in which 2.0.0-rc1 has already left such a block is not changed by this. |
| In 2.0.0-rc1, a file could end inside a block that had never been written, after `ufs_ftruncate` to a shorter size. A write into that block that stopped short of the end of the file took only the fragments the write needed, while the size of the file claimed more. The next files written got the others, and reading and writing the first file then went into them. No call reported an error (ufsd#605). | Such a block gets all the fragments up to the end of the file. No release of the 1.5.x line has this fault. A disk on which 2.0.0-rc1 has produced it is not changed: `UFSFSCK` reports `UFSFSC203W` while no other file has taken the fragments, and `REPAIR` sets this right. Once two files claim them it reports `UFSFSC220W`, names both inodes and does not repair it. |
| `ufs_ftruncate` to a shorter size freed fragments, blocks and index blocks before the file on the disk had stopped naming them. When a read or write failed, storage ran short or the server ended in the middle, the file could go on naming blocks that counted as free. The next file written could get the same blocks, and the two then overwrote each other (ufsd#479). A call that ran into an index block it could not read had already freed the blocks before it, and that range of the file then read as zeros (ufsd#329). | UFSD first reads every index block that names something which goes, then writes the new size and the index blocks that stay, and only then frees. A call that cannot read an index block leaves the file as it was. After a later failure the file has its old size or the new one; with the old size, what lay behind the new end may read as zeros. No other file can get a block that the file names. Blocks can stay allocated without belonging to a file; `UFSFSCK` with `REPAIR` gets them back. A call that succeeds writes no more blocks than before. |
| A call that UFSD received just as it was cancelled (`/C UFSD`) or abended could stay in the SVC routine until UFSD was started again: the job, or the server that issued the call, stood still for as long as UFSD was down (ufsd#492). | The routine looks a second time, after it has queued its request, whether UFSD is still there. If not, it takes the request back and the call returns `UFSD_RC_CORRUPT` (8), like any call that UFSD can no longer answer. |
| When the next start of UFSD, or `UFSDCLNP`, cleaned up after a server that had ended and woke a caller that was still waiting, it could free the SVC routine while that caller was still leaving it (ufsd#451). Read from the code; not observed. | It lets 0.2 s pass whenever somebody was in the routine, also when the woken callers are counted out already. |
| A call that was issued in the instant before `P UFSD`, the next start or `UFSDCLNP` gave the SVC number back could still be in the SVC routine when the routine was freed (ufsd#520). Read from the code; not observed. | After the number is given back, both let 0.2 s pass and look again before they free anything. If a call is still there, `P UFSD` keeps the common storage and says `UFSD098W`; the next start frees it. A start or `UFSDCLNP` that has no number to give back and found nobody in the routine waits for nothing, as before. The 0.2 s make the window small; they do not close it. |
| `S UFSD` or `S UFSDCLNP` entered while a `P UFSD` was still running (before `UFSD099I`) took the server for one that had ended: it freed the SVC routine, the pools and the anchor under the stop. The stop then freed them a second time, including what a new server had meanwhile allocated at the same addresses. Releases 1.5.x have the same check (ufsd#577). | While the server is stopping, the start and `UFSDCLNP` free nothing and say `UFSD189W RECLAIM: UFSD IS STOPPING -- WAIT FOR UFSD099I`; the start then ends with `UFSD002E UFSD NOT STARTING -- RECLAIM REFUSED`, `UFSDCLNP` with `UFSD157W` and return code 8. Enter the command again after `UFSD099I`. `UFSD002E` and `UFSD157W` have new texts. After an abend, a `CANCEL` or a stop that kept the common storage (`UFSD098W`, `UFSD170W`), the next start and `UFSDCLNP` reclaim it as before. A stop that is cancelled or abends gives the SVC number back, so that the next start and `UFSDCLNP` reclaim at once, also when another address space has taken the place of the server's in the meantime (ufsd#604). |
| On a damaged disk, a write into a block that a file or directory already had went wherever its block pointer led. It could overwrite the superblock, a group block, inodes or other data of that disk and report success. `ufs_ftruncate` to a shorter size did the same with the block it clears at the new end and the index blocks it writes (ufsd#555). | A block pointer is checked before anything is read or written through it on behalf of such a request. When it does not lie in the data area of a cylinder group, the request ends with `UFSD_RC_CORRUPT` (8), nothing is written to the place it names and no block is allocated for it; bytes written before that block stay counted. A directory with such a pointer takes no new name past it. `UFSFSCK` reports the pointer as `UFSFSC212W`. Reads, and disks without such damage, behave as before. A pointer that names the data of another file is not recognised. |
| On a damaged disk, a directory whose size is not a whole number of 512-byte chunks took a new name at that odd place when no chunk had room for it. Depending on the size this overwrote names that were there and reported success, or failed with `UFSD_RC_INVALID` (20). | Such a name is refused with `UFSD_RC_CORRUPT` (8). The directory is not written, and no inode or block stays taken. |
| On a damaged disk, releasing the blocks of a file or directory did not check where its block pointers lead. Opening the file for writing, truncating or removing it, `ufs_rmdir`, `ufs_rename` onto an existing name or the last close of a removed file could mark parts of the file system itself as free and report success, so that a later file could overwrite them (ufsd#575). | A block pointer is checked before the blocks it names are released and before an index block is read or written back. When it does not lie in the data area of a cylinder group, the request ends with `UFSD_RC_CORRUPT` (8) and releases no block. The same holds for a triple indirect pointer, which no file needs, and, for a request that releases a whole file, for a direct pointer behind the end of the file; such a request could release part of the file and end with 20. An open for writing has emptied the file by then; a removal or a rename is done, so the name and the file or directory are gone. Their blocks stay marked as used until `UFSFSCK` with `REPAIR` frees them. `ufs_ftruncate` to a shorter size leaves the file as it was, and `UFSFSCK` reports its pointer as `UFSFSC212W` and does not repair it. `ufs_rmdir` and a rename onto a directory also check the pointers they read to see that the directory is empty, and refuse with `UFSD_RC_NOTEMPTY` (60), changing nothing, when one is damaged. Disks without such damage behave as before. |
| When an index block of a file could not be read, a request that releases the whole file could still release part of it. The file kept naming those blocks, and a later file could get them too. | The request ends with `UFSD_RC_IO` (52) and releases no block. |
| While enough clients called UFSD without a pause, so that the request queue never ran empty, the server did not look at its console: `F UFSD,...` and `P UFSD` got no answer until the clients stopped (ufsd#489). | The server takes at most 32 requests from the queue and then reads its console, also while requests are left on the queue; those are served next, without a wait in between. |
| `ufs_remove`, `ufs_rmdir`, `ufs_rename` onto an existing name and the last close of a removed file (also the one `P UFSD` and `UNMOUNT` make) freed the blocks and the inode before the disk had stopped naming them. When a read or write failed or the server ended in the middle, a file on the disk could name free blocks, or a name could lead to a free inode. The next file written could get the same blocks, and the two then overwrote each other. The same could happen after a `ufs_mkdir` or `ufs_symlink` that had failed (ufsd#481). | The name goes to the disk first, with a link count of 0, then the cleared inode, and only then are the blocks and the inode freed. No file on the disk names a free block and no name leads to a free inode. Removing the last name of a file or directory writes up to two blocks more than before; closing a removed file writes as many as before. When a read or write fails or the server ends in between, blocks and inodes can stay taken without a name. `UFSFSCK` with `REPAIR` frees them, except a directory no name leads to and, on a disk without `/lost+found`, a file whose link count had not reached the disk; it reports these and ends with return code 8. On a disk that the fault has already damaged, run `UFSFSCK` with `REPAIR` with UFSD stopped. A name that leads to a free inode is reported with `UFSFSC232W` (by inode number) and stays: remove it with UFSD running, before anything else is written to that disk; the remove answers `UFSD_RC_CORRUPT` (8) and the name is gone. A file larger than about 4 MB that `REPAIR` brings back can read as zeros beyond that size. |

### Read this first

- **Compile every program that uses `libufs` again with the `libufs.h` of this
  release, link it with its `libufs.a`, and install `UFSD`, `UFSDSVC` and
  `UFSDCLNP` together.** Linking alone is not enough. `UFSDLIST` has another
  layout: `name` holds 256 bytes where it held 60, so the structure is 200 bytes
  larger and every field behind `name` has moved. In an object module compiled
  with the header of 1.x, `ufs_stat()` returns 0 and overwrites 200 bytes of the
  program's storage behind the structure. For this, the source of a program does
  not change. A project built with MBT runs `mbt deps --update`, `mbt clean` and
  `mbt build`; without `mbt clean`, `mbt build` can keep the old objects and the
  old load module. A program linked with
  an older `libufs` finds no subsystem `UFS1` and fails at its first call
  (`ufsnew()` returns `NULL`, nothing else happens); a new `libufs` finds no
  `UFS2` in front of an older `UFSD` and fails the same way. `UFSDSSIR` is no
  longer part of the product. SVC 238 must be free: UFSD refuses to start when
  the slot holds anything but the system's invalid-SVC entry (`UFSD168E`), and
  `SVC NUMBER(n)` picks another one.
- **Convert every disk of 1.5.x; UFSD 2.0.0 mounts format 2 only.** A disk that
  release 1.5.x wrote is format 1 and is refused with `UFSD041E`; if it is the
  root disk, UFSD does not start. With UFSD stopped, make a new data set for
  each disk, format it with the `UFSFMT` of this release (block size 4096), copy
  the old disk into it with `UFSMIGR` (see "Added" above and
  `docs/installation.md`, section 10) and name the new data set in the
  configuration member. `UFSMIGR` never writes the old disk. Keep it: it is the
  way back, because release 1.5.x does not mount a disk of format 2
  (`UFSD044E`). What is written to the new disk is not on the old one.
- **Releases 1.5.0 to 1.5.2 could give one block to two files, and the
  conversion does not repair that** (see sections 1.5.3 and 1.5.2 below).
  `UFSMIGR` does not look for such a block: each file gets its own copy of what
  the block holds now, so a file whose data was overwritten is still wrong on
  the new disk. Compare the files with a copy, or write them again.
  If the block was one that lists the blocks of a larger file (more than 64 KB
  on a disk with 4096-byte blocks), the copy can end with return code 12 and
  `UFSMIG111E`, which names the file, although `CHECK` ended with 0. Make a copy
  of the old data set first. Then delete that file with the release you come from
  and unmount the disk at once, without writing anything else to it: the delete
  can put blocks of other files on the free list, and the next write would
  overwrite them. Format the new disk again with `FORCE` and repeat the
  conversion. A run stops at the first such file.
- **A program that is not authorized and `SETUSER`.** A caller that used to say
  `ufs_setuser(ufs, "USER", NULL)` to take on a user gets `UFSD_RC_PERM` unless its job
  step is APF-authorized (or it runs in supervisor state or with a PSW key 0 to
  7); it is then the user of its own ACEE. FTPD, HTTPD, mvsMF and the other servers
  are authorized and see no difference except that they are `nobody` until
  they call `SETUSER`, as they all do. A site that wants users mapped to uids puts
  `/etc/passwd` and `/etc/group` where UFSD finds them: `UFSFMT` writes them on a new
  format 2 root, and a small file system mounted at `/etc` with `MODE(RW)` is how
  they are edited on a running server (`F UFSD,REFRESH` reads them again; a session
  that is open keeps the identity it was given).
- **Permissions are enforced; look at the owner and the mode of what your
  programs use.** Every program is now judged by the mode bits of the files, with
  its identity: a program that is not authorized by the user of its ACEE, an
  authorized one (FTPD, HTTPD, mvsMF, a Unix layer) by what it said in `SETUSER`,
  and `nobody` (uid 65534) until it did. A program that created or changed files
  where its user may not now gets `UFSD_RC_EACCES` or `UFSD_RC_PERM`. On a disk
  that `UFSFMT` formatted the root directory is `rwxr-xr-x` and belongs to the
  `UID` and `GID` given to it, so only that user (and uid 0) may create there; make
  the directories others write to `rwxrwxrwt` (`ufs_chmod`) or give them a group.
  Until `SETUSER`, an authorized caller is `nobody`: a server that
  forgot the call used to work and now reads what is world-readable and writes
  nothing. A path through a mount path needs search on the directories that lead
  to the mount point, as any other path does. Nothing changes on disk. A UFSD
  that is started without `/etc/passwd` makes every unauthorized caller `nobody`
  (`UFSD177W`).
- **Look for a data set that is mounted twice.** A second `MOUNT` of a data
  set is now refused with `UFSD184E` when one of the two mounts is read/write
  (ufsd#409). Remove the statement you do not need from the configuration
  member. The mount that is made first stays: `MOUNT` statements are taken by
  the number of levels in their paths, and in the order of the member where
  that is equal. The data set of the `ROOT` statement counts too: a `MOUNT`
  statement that names it again is refused, even with `MODE(RO)`.

## 1.5.4 (2026-12-26)

A release of fixes.

### Read this first

- **One install job takes a system on 1.5.0 to 1.5.3 to this release.** Stop
  UFSD, run the install job, start UFSD. This release has its own function id,
  `TUFS154`, and its `DELETE` names `TUFS153`, `TUFS152`, `TUFS151` and
  `TUFS150`, so no `UCLIN` is needed when a release was skipped. The `APPLY`
  ends with return code 04 (`HMA2461`), as on every upgrade; that is expected.
  A system on 1.4.0 or older still follows the guide's section 10.

### Fixed

- **Creating a file or a directory below a regular file is refused (#392).**
  `mkdir /dir/file/name` and opening `/dir/file/name` for writing were not
  rejected: the server wrote the new entry into `file` as if it were a
  directory, which changed the file without any message. A mistyped path or
  a client error was enough. Both now fail with "not a directory" (`libufs`
  code 36), and the file and the free block and inode counts stay as they
  were. A name below a regular file is not found. A mount point configured
  below a regular file is no longer created in that file; the start reports
  it with `UFSD122W ... (RC=36)`.

  The upgrade does not repair a file that an earlier release changed this
  way: write it again. Names that were created below it are no longer found.

- **A file that is removed while it is open stays until its last close
  (#398).** The file was released at once although handles on it stayed open,
  and its space could go to the next file or directory created. A write
  through an old handle then changed that new object. One session removing a
  file that another was still writing was enough. Now the name goes at once,
  as before, and the file is released when the last handle on it ends: with
  `fclose`, at the end of its session, with `MODIFY UFSD,SESSIONS PRUNE` for
  an address space that is gone, or at `P UFSD`. Until then its blocks and its
  inode are not free.

  If the server ends otherwise (abend, `FORCE`) while such a file is open,
  nothing is handed out twice, but the file's space stays in use.
  `MODIFY UFSD,REBUILD` releases it.

  The upgrade does not repair a file or directory that an earlier release
  changed this way: write it again.

- **A session from before a restart is no longer valid for a new one (#469).**
  Every start of UFSD numbered its sessions in the same way, so after a
  restart a new session could get the token that a program still held from
  the server before. A program that kept running over the restart and then
  closed an old file could write the buffered data of that file into another
  one, and `ufsfree` of its old session could end the new one, which may
  belong to another job. The numbering now starts at a value taken from the
  clock, and a request with an old session is refused as `UFSD_RC_BADSESS`.
  A token has 16 bits for this number, so a repeat is unlikely, not
  impossible: a program should still give up its handles and session when UFSD
  ends, and take a new one.

- **A data set can no longer be mounted twice when one of the mounts writes
  (#411).** Only the mount path was compared, so `MOUNT` could put a data set
  that was already mounted under a second path. Two read/write mounts keep two
  superblocks in storage and, from reading the code, can hand out the same free
  block or inode; that damage has not been reproduced. Such a mount is now
  refused with `UFSD184E MOUNT: dsn ALREADY MOUNTED ON path` if the existing or
  the new mount is read/write, for the operator command and for the `MOUNT`
  statements of the configuration member. A catalog alias of the data set
  counts as the data set. The root file system counts as read/write, although
  clients see it read-only. Two read-only mounts stay allowed, and the existing
  mount keeps working.

  Check the configuration member before the upgrade: if it names a data set
  twice and one of the two is `MODE(RW)`, or names the root data set again, the
  second mount is gone after the next start (`UFSD184E`, then `UFSD123W`).
  Mounts are made in the order of the depth of their paths, then in the order
  of the member; the one made first stays.

  The upgrade does not repair a file system that two mounts have already
  damaged.

- **`rmdir` of a path that ends in `.` or `..` is refused (#401).**
  `rmdir /dir/.` on an empty directory returned success: it freed the
  directory but kept the name `dir`, and the next new directory could get the
  same place on disk, so that two names showed one directory. If a file system
  that is mounted read/write was empty, `rmdir` of its mount point with `/.` or
  `/..` at the end, such as `rmdir /tmp/.`, freed its root directory.
  A path that ends in `.` or `..`, with or without a trailing slash, now fails
  with "invalid argument" (`libufs` code 20) and changes nothing. A path that
  does not exist is still not found.

  The upgrade does not repair a file system that an earlier release damaged
  this way.

- **A directory that cannot be read is no longer taken for one without the
  name (#416).** When a directory block could not be read because of an I/O
  error, or the server got no storage for its work buffer, a name that was
  there was answered as not found. `mkdir` and opening a file for writing could
  then create the name a second time and report success; other requests
  answered "no such file". A request whose path cannot be looked up now fails
  with "I/O error" (`libufs` code 52) and creates nothing. A name that is found
  in a block that can be read is used as before. The directories of the mount
  points follow the same rule: the start reports `UFSD122W ... (RC=52)`, and a
  mount whose mount point cannot be looked up reports `UFSD126W MOUNT POINT
  path CANNOT BE READ ON PARENT DISK`.

  The upgrade does not repair a directory that already holds a name twice.

- **`rmdir` no longer removes a directory that it cannot read (#432).** The
  check for an empty directory skipped a block that could not be read. If the
  other blocks showed no entry, the directory was removed, `rmdir` reported
  success, and what it contained could no longer be reached. Now `rmdir` fails
  with code 52 and changes nothing. A directory with an entry in front of the
  unreadable block is still "not empty" (code 60).

  The upgrade does not bring back entries that were lost this way.

- **A failed open for writing no longer leaves a file's blocks free for the
  next file (#461).** Opening an existing file for writing releases its old
  content. The blocks were released before the empty file was written to disk.
  If that write then failed, because of an I/O error or because the server got
  no storage, the open failed with code 52, but the blocks were free while the
  file still named them. The next files written got them and overwrote the old
  file. The same happened when the indirect block of a file of more than 16
  blocks could not be read. Now the empty file is written first and the blocks
  are released after that. If the write fails, nothing is released. If the
  release fails, the open fails with code 52, the file is empty, and the blocks
  that were not released stay unused until `MODIFY UFSD,REBUILD`. The count of
  free blocks that `MODIFY UFSD,STATS` shows stays lower by that number.

  The upgrade does not repair a file that was overwritten this way. It must be
  written again, but not by simply opening it for writing: it still names
  blocks that belong to other files, and the new text could overwrite them.
  Keep this order:

  1. Make sure that no program has the file open, not even for reading.
  2. Remove the file.
  3. Enter `MODIFY UFSD,REBUILD` and wait for `UFSD074I` for this file system.
     Let no program write to the file system between the removal and this
     message.
  4. Write the file again.

- **`MODIFY UFSD,REBUILD` no longer frees the blocks of files whose inode
  cannot be read (#453).** The scan for free blocks skipped an inode that it
  could not read, and `REBUILD` wrote the result to the disk: the blocks of
  that file counted as free, and a new file could overwrite them. The same
  scan runs when the list of free blocks is used up and at the first
  read/write mount of a disk whose list has no end mark. Now the scan stops
  and hands out no block. `REBUILD` reports `UFSD075E ... RC=52`, the mount
  `UFSD159W ... RC=52`, and neither writes the list of free blocks.

  As long as the block stays unreadable, the scan finds no free blocks on that
  disk. After a failed `REBUILD` or mount scan, and once the list of free blocks
  is used up, `mkdir` and writes that need a new block get "no space" (`libufs`
  code 44); only blocks that are freed afterwards can be used again. Reading
  still works.

  The upgrade does not repair files that already share a block. A list of free
  blocks that such a scan wrote stays on the disk, and 1.5.4 hands out its
  blocks without a new scan. They can include blocks of that file. If
  `UFSD063E` has named a disk, or if in doubt, enter `F UFSD,REBUILD` right
  after the upgrade, before programs write. If the inode still cannot be read,
  `REBUILD` fails and nothing is handed out from the old list. Such a
  `REBUILD` does not write the list of free blocks: the old list stays on the
  disk until UFSD writes the superblock again (for instance when a file is
  removed, at an unmount or at a stop). If the system goes down before that, the
  next start uses the old list again; enter `F UFSD,REBUILD` again after such a
  start.

- **A disk with a damaged inode count in its superblock is not mounted
  (#486).** The superblock names the number of inodes per block, which follows
  from the block size. A mount accepted any value but 0. Now any other value
  than the block size divided by 128 fails the mount with `UFSD062E` and
  `UFSD124E`. Disks formatted by UFSFMT or `ufsd-utils` have that value and
  mount as before.

- **A refused open for writing leaves the file as it was (#514).** Opening an
  existing file for writing emptied it, or created a new empty one, and then
  failed when the session already had 64 files open or all sessions together
  had 256 (`UFSD_RC_NOREQ`, 4), or when `libufs` got no storage for the file
  handle (`UFSD_RC_IO`, 52). The content of the file was lost. Now such an open
  changes nothing and creates no file: the server looks for a free entry of the
  file table and a free descriptor before it writes, and `ufs_fopen` takes the
  storage for the handle before it sends the request.

  The second part is in `libufs`: a program has it only after it is linked
  again with the `libufs` of this release.

  The upgrade does not bring back a file that was emptied this way.

- **A mount checks the block size and the size of the data set (#500).** A data
  set that is smaller than the file system it holds, or whose last block cannot
  be read, was mounted like any other. Now the mount reads the last block
  that the superblock names. If it cannot be read, a read/write mount fails with
  `UFSD186E`; the disk is not mounted read-only instead. A read-only mount is
  made with the warning `UFSD187W`, and so is the mount of the root file system:
  UFSD starts. The failed read itself is reported with `UFSD063E`. If there is no
  storage for the check, the mount fails with `UFSD188E`. A data set with a
  block size below 512 is refused with `UFSD062E` and `UFSD124E`, the root
  included.

  A scan for free inodes now ends at the first block of the inode list that it
  cannot read, and UFSD hands out only the free inodes in front of it. When
  they are used, no new file or directory can be created (`libufs` code 48).
  Reading still works.

  A read/write mount that worked before can fail after the upgrade. To read
  the files of such a disk, mount it with `MODE=RO`, then restore the data set
  from a copy.

- **An indirect block that cannot be read is no longer taken for the end of the
  file (#567).** A file of more than 16 blocks (64 KB at a block size of 4096)
  keeps the addresses of its further blocks in one extra block. When that block
  could not be read, because of an I/O error or because the server got no
  storage, a read ended after the first 16 blocks as at the end of the file,
  without an error. A write could report success although it had put an empty
  block in the place of one that held data. Now both fail with "I/O error"
  (`libufs` code 52, see `ufs_ferror`). `ufs_fread` asks the server in requests
  of up to 4096 bytes: a request that ends in front of the first byte behind the
  extra block is answered, and one that reaches it fails as a whole. A program
  that reads in pieces can therefore get a little less than the first 16 blocks.
  The write takes no new block and changes nothing from that point on; what it
  had already written up to there is counted.

  The upgrade does not repair a file that was changed this way, or a copy that
  was cut short: write it again.

- **A write reports an error when the inode or the superblock cannot be written
  (#569).** At the end of a write the server stores the new length and the new
  blocks of the file. When that failed, because of an I/O error or for want of
  storage, the write still reported success, and the file on disk could be
  shorter than what was written, or empty. Now the request (up to 4096 bytes of
  a `ufs_fwrite`) fails with code 52, none of its bytes is counted, and the
  file position stays where it was. If only the superblock failed, the file may
  already have its new length. Blocks that such a request had taken can stay
  unused until `MODIFY UFSD,REBUILD`.

## 1.5.3 (2026-12-23)

A release of fixes. The disk format, the `libufs` interface and the control
blocks in common storage do not change. Two console messages are new:
`UFSD158I` and `UFSD159W`.

### Read this first

- **Upgrade; do not run `F UFSD,REBUILD` on 1.5.0, 1.5.1 or 1.5.2.** After a
  `REBUILD`, or after a write that found the list of free blocks empty, those
  releases can give blocks to a second file that other files are using, and
  the next writes overwrite them (see the table below). Nothing is reported.
  Install this release first.
- **One install job takes a system on 1.5.0, 1.5.1 or 1.5.2 to this
  release.** Stop UFSD, run the install job, start UFSD. This release's
  `DELETE` names `TUFS152`, `TUFS151` and `TUFS150`, so no `UCLIN` is needed
  when a release was skipped. The `APPLY` ends with return code 04 (`HMA2461`),
  as on every upgrade; that is expected. A system on 1.4.0 or older
  still follows the guide's section 10.
- **The first read/write mount after the upgrade scans the file system; you do
  not run `F UFSD,REBUILD`.** The free list of this release ends with an end
  mark. A list without the mark is rebuilt, once, at the first read/write
  mount, by the same scan as `F UFSD,REBUILD`, and the disk carries the mark
  afterwards. Each such mount says `UFSD158I FREE BLOCK LIST OF DSN=dsn HAD NO
  END MARK, REBUILT (FREEBLK=n)`. If the scan fails, `UFSD159W` says so and the
  file system is mounted all the same (if the scan itself failed, nothing has
  been written, and the next request that needs a block scans again; if only the
  write of the superblock failed, the list in memory is complete but the disk
  may not carry the mark; run `F UFSD,REBUILD` once the cause is gone). A
  read-only mount
  never scans and never writes. The scan takes as long as a `REBUILD` of that
  file system, so the first start after the upgrade can take longer on a large
  disk. A disk that `UFSFMT` has formatted gets the scan at its first
  read/write mount too, because the utility does not write the mark.
- After a scan of this release the free list names only blocks that no file
  uses, and it stays that way while the list is used up. **Files that already
  share a block stay damaged** (see 1.5.2): UFSD cannot tell which files are
  affected. Compare the files with a copy, or write them again.
- **There is no safe way back from this release to 1.5.2 on a disk that this
  release has written.** The end mark of the free list is not part of what
  1.5.2 knows: 1.5.2 reads it as block 0. In a test, 1 of 40 new files came
  back truncated, and mvsMF still answered 204. Whoever must go back restores
  the file system from a backup.

### Fixed

| Before | Now |
|---|---|
| After the free list had been rebuilt by a scan (`F UFSD,REBUILD`, or a write that found the list empty), its last entry was the lowest free block of the disk. On a disk formatted by UFSFMT that block can be a chain block from format time, still intact because no file has written to it, and it names the free blocks that followed it at format time. When a write emptied the list, UFSD read that block as a chain and put the blocks it names back on the free list, although files had taken them since, some of them right after the scan. The next writes overwrote those files. A block freed into an empty list could do the same when its first words happened to look like a chain: a count of 1 to 51 followed by numbers below the size of the disk. In a test with 4096-byte blocks, a REBUILD on a freshly formatted disk followed by 200 files of 32 KB gave 2 blocks to two files each; a REBUILD after 20 files gave 9. | A list built by a scan, and a block freed into an empty list, end the way the original Unix free list does: with a 0 as the last entry. UFSD reads the 0 as "no chain block follows" and scans the inodes again instead of reading the block before it as a chain. Only a chain block written at format time is read as a chain. After a scan the list holds up to 50 blocks instead of 51. |
| A disk whose free list ended without that mark kept the flaw above until someone ran `F UFSD,REBUILD` again. | The first read/write mount rebuilds such a list once and writes the mark (`UFSD158I`). |
| `UFSFMT` accepted every `BLKSIZE` that is a multiple of 512 from 512 to 8192. A disk formatted with 1536, 2560, 3072, 3584, 4608, 5120, 5632, 6144, 6656, 7168 or 7680 could never be mounted: the superblock keeps only the base-2 logarithm of the block size, and UFSD refuses the mount with `UFSD062E` and `UFSD124E`. The format ended with return code 0 and no warning. | `UFSFMT` ends with `UFSFMT01E BLKSIZE n MUST BE A POWER OF TWO FROM 512 TO 8192` and return code 8 before it writes the disk. The valid sizes are 512, 1024, 2048, 4096 and 8192 and behave as before. A disk that was already formatted with another size is not changed: reformat it with one of the five sizes. |

The free list fix was tested with the test of 1.5.2 extended by a REBUILD on a
fresh disk, a free list that had run empty, a REBUILD after 20 files followed
by removals and 40 more files, and a full disk on which a removed file's first
block names the blocks of another file. Before the fix 2, 2, 9 and 5 blocks
were given out twice; after it none, and every block reads back as written.

## 1.5.2 (2026-10-27)

A release of one fix. Nothing is added to the interface.

### Read this first

- **This release stops the damage; it does not undo it.** Earlier releases
  could give one block of the disk to two files, or twice to the same file (see
  the table below). A file system that already has such a block still has it.
  When a file that owns a shared block is deleted, the block goes back to the
  free list although another file still uses it, and deleting the other file
  frees it a second time. The free list can then hold a block that is in use,
  or the same block twice, and a later write overwrites a live file.
- **`F UFSD,REBUILD` is not a repair.** It scans the inodes and builds the
  server's cache of free blocks, and of free inodes, again from the blocks that
  the files use. It does not repair files that were stored wrongly before, and
  this release does not promise that the free list is free of blocks in use
  afterwards. It scans every read/write file system and holds up all clients
  while it runs, so choose a quiet moment if you run it.
- **Files that already share a block stay damaged.** The second writer
  overwrote the block, so one of the two files holds the other one's data in
  that block (4096 bytes on a disk with 4096-byte blocks). UFSD cannot tell
  which files are affected: compare the files with a copy, or write them again
  after the upgrade.

### Fixed

| Before | Now |
|---|---|
| When the server wrote a file and its list of free blocks ran out, it rebuilt the list by scanning the inodes on the disk. The scan counted only the blocks that an inode on the disk points to. But a file being written keeps its new blocks in memory until the write call ends, and the block just taken is in no inode at all. The scan listed those blocks as free, and a block taken soon after was one of them: two files, or two blocks of one file, shared a block, and nothing reported an error. In a test with 4096-byte blocks, about one file in twenty of 32 KB came back with one wrong block. The scan runs when the list cannot be refilled from the chain of free blocks on the disk: when that chain is missing or broken, for instance after earlier releases ran on the disk, and after blocks have been freed. | The scan is told which blocks are taken but not yet in an inode on the disk: the block just taken, and the blocks that the write has assigned so far. This holds when the write starts with an empty list and for any number of blocks in one call. A new indirect block is written to the disk, zeroed, before the first block that it lists is taken, because the scan reads an indirect block from the disk. |
| A write that needed more blocks than were free could report success after writing over blocks that it had taken itself. | It stops with return code 44 (no space) after writing exactly the blocks that were free. |

The fix was tested by writing 200 files of 32 KB through `libufs` and reading
every block back, on disks with 4096-byte and with 512-byte blocks (a call of
4096 bytes then takes eight blocks), with calls that start in the middle of a
block, and with and without the chain of free blocks. Before the fix up to
2,108 of 12,800 blocks came back wrong and up to 32 blocks were used by two
inodes; with the fix none, and no block in the free cache was in use.

## 1.5.1 (2026-10-26)

A release of fixes. Nothing is added to the interface.

### Read this first

- **Upgrading from 1.5.0.** Stop UFSD, run the install job, start UFSD. The
  common-storage control block of the server (the anchor) has a new layout
  in this release, so the server `UFSD`, the router `UFSDSSIR` and the utility
  `UFSDCLNP` must all come from 1.5.1. The install job replaces all three; do
  not copy single modules between releases: router and server now share the
  request queue by a different rule, so a mixed pair would not agree on where
  the queue ends. If an earlier server ended abnormally and left its storage
  behind, the 1.5.1 start reclaims it; this
  was tried with the storage left by a cancelled 1.4.0 server, whose anchor
  has the layout of 1.5.0. Coming from 1.4.0 (or an earlier release), the SMP install
  does not replace the modules by itself; `docs/installation.md` says what to do.
  Details: `docs/installation.md`, section 10.
- **`libufs` refuses long paths.** `ufs_chgdir`, `ufs_mkdir`, `ufs_rmdir` and
  `ufs_remove` now return `UFSD_RC_INVALID` for a path of 256 characters or
  more and send nothing. Release 1.5.0 and earlier cut such a path to 255
  characters and sent it with its 256th character in place of the terminating
  null, so the server could act on a path other than the one you named.
  Programs get this change, and the read fix below, by being rebuilt with the
  1.5.1 `libufs`.
- **Disks that already lost inodes are not repaired.** See the first entry
  under "Fixed". Only a new format with `FORCE` gives such inodes back.

### Fixed

| Before | Now |
|---|---|
| Removing a file or directory freed its inode but left the old contents on the disk. Once more than 64 inodes had been freed since the start, the server dropped the others, and neither `F UFSD,REBUILD` nor the refill of the free inode cache found them again. A program that created and removed files in a loop used up the file system's inodes, and every later create failed with return code 48. | The inode is cleared on the disk before it is given back, so the refill and `F UFSD,REBUILD` find it. |
| `ufs_fread` could report end of file early, and the file position moved ahead of the data delivered, when the pool of 4K transfer buffers in common storage was empty. | The server reserves the buffer before it reads. When none is free it answers with at most 252 bytes and moves the position by exactly what the answer carries. |
| A read that failed, and every read at the end of a file with a buffer larger than 252 bytes, leaked up to 4 KB of the server's storage. | The buffer is released on every exit. |
| The pools of request blocks and 4K buffers in common storage were taken from with a compare-and-swap on the head of the free chain after reading the next block. If another processor took that block, took the next one and put the first back in between, the swap still succeeded and the same block had two owners. The case follows from reading the code. A stress run with two processors and two clients, taken before this fix and with the queue fix applied, returned foreign and corrupt data and 1,076 server errors; with this fix it returned none. The cause was not confirmed in a dump. | Both pools change their head only with a double-word compare-and-swap on the head and a counter, so a stale swap is refused. |
| With two processors and two clients running at the same time, a request could be lost in the queue between the router and the server, and its client then waited forever. The router linked a new request behind the last one in the queue while the server was taking that last one out; the new request ended up behind a block the server already had, and the server never saw it. This was observed: in a stress test with two processors and two clients, all four runs (5 and 30 minutes) stopped within a few minutes. | The queue no longer has a window in which an add and a take can disagree. Clients add a request with one compare-and-swap; the server takes the whole chain with one and serves it in the order the requests arrived. The same stress test then ran without a lost request and without an error: 30 minutes with 713,804 requests, and 5 minutes with 100,004 requests on the final build. More than two processors and runs longer than 30 minutes were not tried. |
| The server trusted the byte count of a write request and the end of a path string in a request. `libufs` never sends a request that violates either; another caller of the subsystem interface could. | A count larger than the request holds, and a path without a terminating null inside the request, are refused with `UFSD_RC_INVALID`. |

### Changed

- The console message `UFSD097E` reads `CANNOT ENTER SUPERVISOR STATE -- CSA
  RETAINED, RECLAIMED AT NEXT START`. It used to tell the operator to run
  `UFSDCLNP` before the next start. The next start reclaims the storage itself
  unless it answers with `UFSD155W` or `UFSD156W`; only after `UFSD156W` is
  `UFSDCLNP` needed.

### Added

- The `LICENSE` file (MIT License). The README linked to it before the file
  existed.
- The manuals _UFSD User's Guide_ (ML05-0001) and _UFSD Reference_ (ML05-0002)
  are brought up to this release: the upgrade from 1.5.0 and from 1.4.0, the
  removal, the start and recovery screens, the limits and the library
  chapters. They are still Draft editions. Their sources are in `docs/books`;
  the PDFs are attached to the release.
