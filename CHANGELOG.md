# Changelog

UFSD is a virtual file system server for MVS 3.8j: a started task that owns
the disks of a Unix-like file system and serves it to programs in other
address spaces through the `libufs` client library.

Earlier releases are described on their GitHub release pages.

## 1.5.4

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
