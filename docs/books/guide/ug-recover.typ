#import "../bookmaster/bookmaster.typ": *

= Recovery After a Failure <ug-recover>

#idx("recovery")
This chapter is for the day UFSD ends in a way it did not plan: it abends, the
operator cancels it, it hangs, or the system is left with the common storage
of a server that is gone. In nearly all of these cases the cure is to start
UFSD again. The chapter explains why, what the exceptions are, and what to do
when the start refuses.

== How UFSD Ends <ug-recover-ends>

#idx("shutdown", "abnormal")
UFSD owns things that do not belong to its address space: the anchor, the
pools and the SVC routine are in the common storage (CSA), the subsystem entry
#cmd("UFS2") is registered, and UFSD holds an SVC slot of the system
(@ug-config-svc). If they stay behind, clients that call the routine find it
gone or half gone, and nobody else can use the SVC number. There are three
ways to the end:

#tab(caption: [How UFSD ends and what is left behind])[
  #table(columns: (1.6in, 1.4in, 1fr),
    [End], [Common storage], [What to do],
    [#cmd("P UFSD") or #cmd("F UFSD,SHUTDOWN")], [Freed], [Nothing. This is the normal stop (@ug-ops-stop).],
    [A clean stop that found clients still at work, or an answer still under way], [Kept], [Start UFSD. The start frees it. The console shows
      #cmd("UFSD098W").],
    [An abend, or #cmd("C UFSD")], [Kept], [Start UFSD. The start frees it. The console shows
      #cmd("UFSD098E") and, last, #cmd("UFSD097W").],
  )
]

After an abend or a cancel, UFSD does three things before the dump is taken, in
this order. It clears the flag that says the server is active, so that the SVC
routine turns away every new caller. It gives the SVC slot back to the system.
And it tells the clients that already wait for an answer that UFSD is gone, so
that they leave at once and their call returns #cmd("UFSD_RC_CORRUPT"). It
frees nothing else. The reason is that another address space may still be
running inside the SVC routine or touching the pools, and freeing them at that
moment would abend that address space. The storage is therefore freed later,
when no one can be using it. This is by design and not a defect.

#idx("shutdown", "cancelled stop")
A cancel or an abend that comes while a stop is still running is shorter. UFSD
gives the SVC slot back, if the stop had not done so yet, keeps the common
storage that the stop had not yet freed, and writes no message of its own:
there is no #cmd("UFSD098E"), #cmd("UFSD097W") or #cmd("UFSD099I"). What the
stop had not done, for example closing a disk, stays undone. The next start
frees the storage, as after any abend. Only a cancel that comes after
#cmd("UFSD095I") leaves what was not freed yet in the common storage until the
next IPL\; the next start is not hindered by it.

A client whose answer UFSD had ready, but had not yet posted, is told in the
same way, so its job does not stay waiting. A request that UFSD was working on,
or had answered, may have been carried out, although the call returns
#cmd("UFSD_RC_CORRUPT"). Look at the file or directory before you repeat such a
request. If UFSD ended without its recovery, or the recovery stopped with
#cmd("UFSD096E") or #cmd("UFSD097E"), the clients wait until the next start of
UFSD or #cmd("UFSDCLNP") tells them.

A client that has looked at the anchor and is just about to issue the SVC when
UFSD gives the slot back reaches an SVC that is no longer defined. MVS ends the
task of that client with an abend of its own, and UFSD is not affected. Every SVC
that is given back while the system runs has this window, and it is a few
instructions wide. UFSD clears the active flag first, so that a client that
looks at the anchor afterwards does not issue the SVC.

On the console, an operator #cmd("C UFSD") shows the abend path like this. The
system completion code of the cancel is S222:

#screen(raw(read("../ex/ug-recover/abend.txt")))

The last message of the abend path says what state the storage and the SVC are
in. The message of the screen above says that the SVC was given back. If the
abend came before UFSD took the SVC, the number is not in the message. If the
entry no longer names the routine of UFSD, UFSD leaves it alone, and the message
says #cmd("NOT GIVEN BACK"). The three forms of the message are:

#screen(```
UFSD097W ABEND SHUTDOWN -- SVC 238 GIVEN BACK, CSA RETAINED, RECLAIMED AT NEXT START
UFSD097W ABEND SHUTDOWN -- SVC 238 NOT GIVEN BACK, CSA RETAINED, RECLAIMED AT NEXT START
UFSD097W ABEND SHUTDOWN -- CSA RETAINED, RECLAIMED AT NEXT START
```)

Superblocks: the abend path tries to write the superblock of every
file system back, except those mounted with #cmd("MODE(RO)") (#cmd("UFSD131I") for each, or
#cmd("UFSD130W") when one fails). Treat a #cmd("UFSD130W") as a damaged file
system and check it with #cmd("UFSFSCK") before you use it again
(@ug-recover-f2).

A file system of format 2 is not marked clean on this path (release 2.0.0 and
later). The superblock keeps the mark that the mount wrote, *not clean*
(@ug-disks-f2-clean), so the disk is not clean after an abend or a cancel, and
the #cmd("UFSD131I") of that disk does not say that it is. UFSD also knows
whether a request of a client or an operator command was in progress when the
task abended. If one was, the group cache and the block buffer of the disk are
dropped without a write, because they can hold a change that the request had not
finished, such as a block taken in the bitmap whose directory entry is not
written yet. What the request had already written to the disk stays. If none
was in progress, everything finished is on the disk already, and UFSD writes
what is still in storage. In both cases the disk is not clean. Check it with
#cmd("UFSFSCK") (@ug-recover-f2). A stop, #cmd("P UFSD") or
#cmd("F UFSD,SHUTDOWN"), and #cmd("UNMOUNT") mark the disk clean when every
write of the close goes through and nothing failed since the mount
(@ug-disks-f2-clean).

The example is a cancel while a disk of format 2 is mounted read/write. The
messages are those of any abend. The superblock of that disk, downloaded after
the cancel, has the mark #cmd("fs_clean") 0. After a #cmd("P UFSD") it has 1.

#screen(raw(read("../ex/ug-recover/abend-f2.txt")))

== Starting Again <ug-recover-auto>

#idx("reclaim")
#idx("orphan")
Start UFSD as usual:

#screen(```
S UFSD
```)

The start looks for the anchor of an earlier run before it registers
anything. If it finds one that no longer has a running server, it frees it
first. This is called a _reclaim_. On the console the reclaim shows as these
messages, between the start banner and the allocation of the new storage:

#screen(raw(read("../ex/ug-recover/reclaim.txt")))

The screen is the start of a build of release 2.0.0 after a cancel. The reclaim
finds the old storage by the name of the subsystem entry, #cmd("UFS2"). The
server of a release before 2.0.0 registered the name #cmd("UFS1"). Neither the start nor #cmd("UFSDCLNP")
of release 2.0.0 sees such a leftover, so free it with the #cmd("UFSDCLNP") of
the old release before you install 2.0.0 (@ug-install-upgrade).

If clients were still inside the SVC routine when the server died, the reclaim
tells the ones that wait for an answer that UFSD is gone (#cmd("UFSD171I")),
also those whose answer was ready but never posted. Their call returns
#cmd("UFSD_RC_CORRUPT"). Before it frees the
routine, the reclaim gives the clients that were inside it a short time to
leave, those that it has just told included. It waits about 12 seconds at
most. If a count of clients still stands after that, the reclaim assumes that
they will never leave (an address space that was cancelled while it was
waiting cannot count itself out), prints #cmd("UFSD152W") and frees the
storage anyway. The alternative would be to
leave the storage where it is, and only an IPL could remove it then.

If the dead server still holds the SVC slot, the reclaim gives it back and says
#cmd("UFSD144I RECLAIM: SVC n GIVEN BACK"). A program could enter the routine
until that moment, so the reclaim lets 0.2 seconds pass before it frees
anything, and looks at the count of clients again. If one is there now, it
waits for it in the same way as before, and #cmd("UFSD152W") can then follow
#cmd("UFSD144I"). A count that the reclaim has already given up on is not
waited for a second time. The stop lets the same 0.2 seconds pass
(@ug-ops-stop). They make it unlikely that the routine is freed while a client
is still in it, but they are no proof: a client that is in the routine and not
in the count for longer than that is not seen. After an abend or a cancel the slot is
normally back already, as the screen shows, so there is no #cmd("UFSD144I") in
it. An end that does not run the recovery of UFSD leaves the slot taken. If the
entry no longer names the routine of that server, the reclaim leaves it alone and
says #cmd("UFSD175W"). That also happens after an abend or a cancel that found
the entry changed: the #cmd("UFSD097W") of that end says
#cmd("NOT GIVEN BACK").

This covers every abnormal end of the server that MVS lets happen, including
#cmd("FORCE"). You do not need to run anything else before the start.

A file that a client had open when UFSD abended or was cancelled, and whose
last name had been removed (@ug-libufs-open), is not in the common storage but
on its disk: the inode stays with no link. The start does not free it: the
inode and its blocks stay in use until #cmd("UFSFSCK") frees them
(@ug-recover-f2-unlinked).

== When the Start Refuses <ug-recover-guard>

#idx("liveness check")
#idx("UFSD189W")
#idx("stop", "start during a stop")
A reclaim must never free the storage that a server is still using, whether the
server is running or stopping. The anchor has two flags for this. _Active_ is
set while the server serves requests. _Stopping_ is set from the moment a stop
begins until the stop has finished with the common storage. When one of the two
is set, the reclaim takes the address of the server's address space control
block (ASCB) from the anchor and looks for it among the address spaces that
exist. The result decides:

#tab(caption: [What the start and UFSDCLNP do with the anchor they find])[
  #table(columns: (2.2in, 1.4in, 1fr),
    [The anchor], [#cmd("S UFSD")], [#cmd("S UFSDCLNP")],
    [Neither flag is set: the server has finished with the storage, or its
      recovery has run], [Reclaims], [Reclaims],
    [_Active_ is set, and the ASCB is a live address space: the server is
      running], [Refuses, with #cmd("UFSD155W") and
      #cmd("UFSD002E")], [Refuses, with #cmd("UFSD155W") and #cmd("UFSD157W"),
      return code 8],
    [_Stopping_ is set, and the ASCB is a live address space: the server is
      stopping], [Refuses, with #cmd("UFSD189W") and
      #cmd("UFSD002E")], [Refuses, with #cmd("UFSD189W") and #cmd("UFSD157W"),
      return code 8],
    [A flag is set, and the ASCB belongs to no address space], [Reclaims], [Reclaims],
    [A flag is set, and the ASCB is the caller's own], [Reclaims], [Reclaims],
    [A flag is set, and there is no ASCB to look at (#cmd("UFSD156W"))], [Refuses,
      with #cmd("UFSD002E")], [Reclaims],
  )
]

Some of these rows need a word.

- *Live server.* This is the case where UFSD is running and someone
  starts a second one, or runs the cleanup program. Nothing is freed. Stop
  the running server first, and do not try to get around the check: two
  servers cannot own one subsystem.
- *Stopping server.* #cmd("S UFSD") or #cmd("S UFSDCLNP") was entered while
  the server was stopping, before #cmd("UFSD095I"). Nothing is freed. Wait for
  #cmd("UFSD099I"), then enter the command again. A start during a stop says:

  #screen(raw(read("../ex/ug-recover/stopping.txt")))

  #cmd("S UFSDCLNP") during the same stop says:

  #screen(raw(read("../ex/ug-recover/stopping-clnp.txt")))
- *The caller's own ASCB.* When an address space ends, its ASCB goes back to
  the system, and the next address space created, usually the restart itself,
  can get the same block. Without this row, a restart would find its
  predecessor's address, believe it belongs to a live server and refuse. Two
  address spaces that exist at the same time never share an ASCB, so the row
  cannot hide a live server.
- *No ASCB to look at.* The anchor does not name an address space, or the
  system tables that list the address spaces cannot be read. A start
  refuses because it cannot be sure. #cmd("UFSDCLNP") reclaims, because this
  is the case it exists for.

The check compares only the address of the ASCB. It reads nothing from the
block, because the storage of an ended address space may be reused. That
leaves one error, and it is the harmless one: if the address has been handed
to a third address space, a server that is really dead looks alive, and the
start refuses. This takes an end that left a flag set, for example one without
the recovery of UFSD. Check with #cmd("D A,L"). If no UFSD is listed, the
subsystem entry is an orphan that the check cannot recognise. The refusal lasts
as long as that other address space exists\; an IPL ends it in any case.

== The Cleanup Program UFSDCLNP <ug-recover-clnp>

#idx("UFSDCLNP")
#cmd("UFSDCLNP") is a batch program that does the same reclaim as the start
and nothing else. Use it when you want to free the storage without starting a
new server, or when the start refuses with #cmd("UFSD156W") and you know that
no server runs. It is the load module #cmd("UFSDCLNP") of #cmd("UFSD.LINKLIB")
and it needs the same authority as UFSD (@ug-install-auth). The sample
library has a procedure for it, #cmd("UFSD.SAMPLIB(UFSDCLNP)"). Copy it to
the procedure library of the system like the procedure #cmd("UFSD")
(@ug-install-proc) and start it:

#screen(```
S UFSDCLNP
```)

After a cancel it frees what the server left behind:

#screen(raw(read("../ex/ug-recover/clnp.txt")))

The plus sign in front of #cmd("UFSD140I") is not part of the message. When
nothing is registered, the program says so and ends:

#screen(raw(read("../ex/ug-recover/clnp-none.txt")))

Its messages, in the order they come:

#tab(caption: [The messages of UFSDCLNP])[
  #table(columns: (1.4in, 1fr),
    [Message], [What it tells],
    [#cmd("UFSD140I")], [UFSDCLNP starts.],
    [#cmd("UFSD141E")], [UFSDCLNP could not get its authority (the
      message gives the return code of the setup). The usual cause is a
      #cmd("STEPLIB") that is not APF-authorised. Return code 8.],
    [#cmd("UFSD142I UFSDCLNP: SUBSYSTEM UFS2 NOT REGISTERED")], [There is nothing to
      free. Return code 0.],
    [#cmd("UFSD155W"), #cmd("UFSD157W")], [The server is running. Nothing was
      freed. Return code 8.],
    [#cmd("UFSD189W"), #cmd("UFSD157W")], [The server is stopping. Nothing was
      freed. Return code 8. Run the program again after #cmd("UFSD099I"), if
      there is still something to free.],
    [#cmd("UFSD171I"), #cmd("UFSD152W")], [#cmd("UFSD171I"): clients that waited
      for an answer are told that UFSD is gone. #cmd("UFSD152W"): a client count
      did not reach zero, and the storage is freed all the same.
      #cmd("UFSD152W") can also come after #cmd("UFSD144I").],
    [#cmd("UFSD144I"), #cmd("UFSD175W"), #cmd("UFSD145I") to #cmd("UFSD148I")], [The steps of the
      reclaim, as above. #cmd("UFSD144I") and #cmd("UFSD175W") come only if the
      dead server still held the SVC slot.],
    [#cmd("UFSD153W"), #cmd("UFSD154I")], [An anchor whose eye catcher is wrong,
      which is not freed (the subsystem entry is removed); no anchor to free.],
    [#cmd("UFSD149I")], [The cleanup is complete. Return code 0.],
  )
]

It is safe to run when UFSD is not registered. It reports that there is
nothing to do and ends with return code 0.

A reclaim that fails for another reason, for example because the program
could not enter supervisor state (#cmd("UFSD143E")), ends with return code 8
and frees nothing more. Run the program again; if it fails again, an IPL is
the only way left.

== A Server That Does Not React <ug-recover-hung>

#idx("hung server")
A server that is alive but does not answer is not a case for #cmd("UFSDCLNP").
The check sees a live address space and refuses, whether or not the server
still works. Take the address space down first, one step at a time, and look
at the console after each step:

+ #cmd("P UFSD") asks for a normal stop. Wait about 10 seconds for the
  drain, and a little longer if clients are slow to leave.
+ #cmd("C UFSD") cancels it. The storage is kept. If the cancel comes while a
  stop is running, UFSD writes no message of its own (@ug-recover-ends).
+ #cmd("FORCE UFSD") only if the cancel did not end it. MVS refuses a
  #cmd("FORCE") for an address space that can still be cancelled
  (#cmd("IEE838I ... CANCELABLE - ISSUE CANCEL BEFORE FORCE")), so issue
  the cancel first.

After the address space is gone, #cmd("S UFSD") reclaims what is left. Do not
start the cleanup program in between.

If you lose the address space but the start refuses all the same, check
with #cmd("D A,L") (see above). A server that cannot even enter supervisor
state at the stop gives #cmd("UFSD097E"): the storage is retained, and the
active flag stays set. The address space ends after the message, so the
next start finds a flagged anchor whose ASCB belongs to no address space, and
reclaims it like the leftovers of an abend (the table above). It refuses only
when the ASCB cannot be checked (#cmd("UFSD156W")) or has been handed to
another address space (#cmd("UFSD155W")). After #cmd("UFSD156W"),
#cmd("UFSDCLNP") reclaims. After #cmd("UFSD155W") it refuses as well (see the
table above). This path was read from the source and has not been run.

After a restart that followed an abend, #cmd("F UFSD,REBUILD") repairs
nothing: it answers #cmd("UFSD072I") for every file system and changes no disk
(@ug-ops-rebuild). Check a disk that was mounted read/write at the abend as the
next section says.

== Checking a Disk of Format 2 <ug-recover-f2>

#idx("UFSFSCK")
#idx("format 2", "checking")
This section is for release 2.0.0 and later. A disk of format 2 is checked, and
repaired, by the batch program #cmd("UFSFSCK"). It is the load module
#cmd("UFSFSCK") of #cmd("UFSD.LINKLIB"), and the member
#cmd("UFSD.SAMPLIB(UFSFSCK)") is a job for it. The program is a job step of its
own, not a command of the server: it reads the whole disk and needs the disk to
itself. It is not authorised, so the library need not be in the APF list.

#cmd("UFSFSCK") is the check of a disk. The operator command #cmd("F UFSD,REBUILD")
checks nothing (@ug-ops-rebuild). #cmd("UFSFSCK") reads the directories, the
inodes and the block maps, and compares them with the maps and the counts that
the disk keeps. What the
inodes decide, it sets right. What they do not decide, it reports and leaves. A
data set of format 1 is not its business: it ends with #cmd("UFSFSC150E")
(@ug-recover-f2-fatal).

=== What It Checks <ug-recover-f2-passes>

#idx("UFSFSCK", "passes")
The program makes four passes over the disk, in this order. The order keeps a
repair of one pass from contradicting a later one.

#tab(caption: [The passes of UFSFSCK])[
  #table(columns: (0.9in, 1fr, 1fr),
    [Pass], [It finds], [It repairs],
    [links], [A wrong link count. A file or directory that no directory names. An
      entry that names a free inode.], [The link count. A lost file goes to
      #cmd("/lost+found"), and an unlinked inode or one without data is freed
      (@ug-recover-f2-lf).],
    [inodes], [A file type that does not exist. An inode that is not in use but
      not empty. Block pointers outside the disk. A block count and a size that
      do not fit the blocks. The inode map and the counts of directories and free
      inodes of each group.], [The block count, the inode map and the counts. An
      inode that is not in use but not empty is cleared.],
    [blocks], [A fragment that two files claim. A fragment in use that is marked
      free, and one that is free and marked in use. The counts of free blocks,
      fragments and runs of each group.], [The fragment map and the counts, from
      the inodes.],
    [summary], [The summary of each group and the totals of the superblock.],
      [Both. The mark of the superblock is set to clean only when nothing is
      left.],
  )
]

=== When to Run It <ug-recover-f2-when>

Run it on a disk

- after an end of the server that was not a stop, while the disk was mounted
  read/write: an abend, a cancel, or a failure of the system (the mark of the
  disk says not clean, @ug-disks-f2-clean),
- after #cmd("UFSD130W"), #cmd("UFSD163W") or #cmd("UFSD165W") for the disk,
  which say that something that UFSD held was not written,
- after #cmd("UFSD182W") or #cmd("UFSD181W") for the disk
  (@ug-recover-f2-io),
- after a call on the disk got the return code 8 (CORRUPT) while UFSD went on
  running (@ug-libufs-damaged), also when the disk says clean,
- after an I/O error on the data set of the disk, also when the disk says clean
  (a disk that is mounted read only keeps the mark that it had),
- after an open for writing, the growth of a file or a directory, or a
  #cmd("ufs_ftruncate") to a shorter size failed because a block could not be
  read or written or storage ran short, when the space is wanted back
  (@ug-recover-f2-unused),
- when a file was open while its last name was removed and the server abended
  or was cancelled before the close. UFSD does not free such an inode at the
  next mount, so it stays in use until #cmd("UFSFSCK") repairs the disk
  (@ug-recover-f2-unlinked), and
- after a removal, a rename onto an existing name, or a #cmd("ufs_mkdir") or
  #cmd("ufs_symlink") that failed because a block could not be read or written,
  or that the end of the server interrupted, when the space is wanted back
  (@ug-recover-f2-unused).

=== After a Failed Read or Write <ug-recover-f2-io>

#idx("UFSD182W")
#idx("UFSD181W")
#idx("I/O error")
#idx("work buffer")
From release 2.0.0, UFSD does not mark a disk clean when something went wrong
while it was mounted read/write: a read or a write of its data set failed, or a
request got no storage for a work buffer. The program that made the request
usually gets an error, but not always, so a run without an error does not say
that nothing failed. UFSD goes on. The unmount or the stop says in the place of
#cmd("UFSD131I"):

#screen(```
UFSD182W dsn: NOT MARKED CLEAN AFTER AN I/O OR STORAGE ERROR, RUN UFSFSCK
```)

The disk is closed and freed all the same. UFSD does not refuse a disk that is
not clean, so check it before it is mounted again:

+ Find the cause. After a failed read or write, the console has
  #cmd("UFSD063E"), which names the data set and the block. UFSD gives it only
  for the first error of a mounted disk, so it can be much older than
  #cmd("UFSD182W"). The disks share the block buffers, so a request can also
  fail because a block of another disk cannot be written. Both disks are then
  not marked clean, and #cmd("UFSD063E") names only the other one. After a
  shortage of storage, the console has
  #cmd("Out of memory, bytes needed=n") and a traceback, which the C library
  writes. They name no disk. There is a third cause, which the text of
  #cmd("UFSD182W") does not name: at this stop or unmount, UFSD could not free
  a removed file that was still open, for example because one of its block
  pointers is damaged (@ug-libufs-damaged). Then neither message has to be
  there.
+ Remove the cause. For an I/O error, check the data set and its volume. For
  storage, give the step a larger #cmd("REGION") (@ug-config-proc), or write
  smaller numbers for #cmd("BLKBUF") and #cmd("CGBUF") (@ug-config-blkbuf).
  All three are read at the start, so after a change of one of them a new mount
  is not enough: stop UFSD in the next step and start it again in the last one.
+ Free the disk, if it is still mounted: unmount it, or stop UFSD. The root
  cannot be unmounted, so for the root stop UFSD.
+ Run #cmd("UFSFSCK") with #cmd("CHECK"), then with #cmd("REPAIR")
  (@ug-recover-f2-check, @ug-recover-f2-repair).
+ Mount the disk again, or start UFSD (@ug-recover-f2-mount).

#note[*A defect* (ufsd\#403): #cmd("UFSFSCK") reports such a disk with
#cmd("UFSFSC101I"), whose text says that the disk was not unmounted, although
it was.]

The same can happen at the mount. When UFSD cannot write the mark *not clean*
into the superblock, it mounts the disk read only, so that nothing changes on a
disk that would still say clean:

#screen(```
UFSD181W dsn: CANNOT REMOVE THE CLEAN MARK, WRITE ERROR
UFSD164I dsn: FORMAT 2 DISK MOUNTED READ-ONLY
```)

The disk needs no new format. Find and remove the cause as above, free the disk,
run #cmd("UFSFSCK") and mount it again.

#note[*A defect* (ufsd\#391): #cmd("UFSD181W") says #cmd("WRITE ERROR") also
when the mark could not be written because a block could not be read.
#cmd("UFSD063E") before it says #cmd("READ") or #cmd("WRITE").]

=== Blocks That No File Uses <ug-recover-f2-unused>

#idx("unused blocks")
#idx("open for writing", "failed")
#idx("file size", "growth failed")
#idx("file size", "shortening failed")
#idx("ufs_ftruncate", "failed")
Blocks can stay allocated that belong to no file. This can happen when a read or
a write fails, storage runs short, or the server ends in the middle of one of
these operations:

- *An open for writing of an existing file.* It empties the file: UFSD first
  writes the empty inode and then frees the old blocks. The file is left empty or
  as it was.
- *The growth of a file or a directory:* an append, a write behind the end,
  #cmd("ufs_ftruncate") to a longer size, or a new name in a directory. The
  short last block may have to move to other fragments. UFSD then writes the
  content and the inode for the new place to the disk before it frees the old
  fragments. What the request was to add can be missing, in whole or in part.
- *#cmd("ufs_ftruncate") to a shorter size.* UFSD writes the indirect blocks
  that stay and the new size to the disk before it gives the old blocks back.
  The file has its old size or the new one. With the old size, what lay behind
  the new end can read as zeros.

Removing something can leave the same, and also inodes without a name:

#idx("ufs_remove", "interrupted")
#idx("ufs_rmdir", "interrupted")
#idx("ufs_rename", "interrupted")
- *A removal,* that is #cmd("ufs_remove"), #cmd("ufs_rmdir"), a
  #cmd("ufs_rename") onto an existing name, or the last close of a removed
  file, also the one that a stop or an unmount makes. UFSD writes to the disk
  first that the name is gone and the link count is 0, then the cleared inode,
  and only then frees the blocks and the inode. A step that fails leaves taken
  what is not freed yet.
- *A #cmd("ufs_mkdir") or #cmd("ufs_symlink") that failed.* UFSD takes back
  what it had made in the same order.

No file can get a block that another file still names, and no name leads to a
free inode.

Releases 1.5.3 and earlier, and the release candidate 2.0.0-rc1, could leave a
file that was opened for writing naming blocks that were already free. The
release candidate could do the same with a file or a directory that had grown,
and with a file that #cmd("ufs_ftruncate") had made shorter.

The space that stays taken is lost until the disk is repaired:

+ Unmount the disk, or stop UFSD (@ug-ops-stop). The root cannot be unmounted,
  so for the root disk UFSD has to be stopped. After a failed read or write, or
  a shortage of storage, remove the cause first, and expect #cmd("UFSD182W") at
  the unmount or the stop (@ug-recover-f2-io).
+ Run #cmd("UFSFSCK") with #cmd("CHECK"). Blocks that no file uses show as
  #cmd("UFSFSC204W"), free fragments that are marked in use, and an inode
  without a name as #cmd("UFSFSC231W"). Lines for maps and counts that do not
  match can follow (@ug-recover-f2-check).
+ Run it with #cmd("REPAIR"). It frees the inodes without a name and sets the
  fragment map from the inodes, which frees the blocks
  (@ug-recover-f2-repair). A file with data whose link count had not yet
  reached the disk is not freed: it gets a name in #cmd("/lost+found")
  (@ug-recover-f2-lf), so a file that was being removed can show up there.
+ Mount the disk again, or start UFSD (@ug-recover-f2-mount).

#cmd("REPAIR") does not free everything. A directory that no directory names
stays, and so does, on a disk without #cmd("/lost+found"), a file with data
whose link count had not reached the disk. The run then ends with return code 8
(@ug-recover-f2-left).

#cmd("F UFSD,REBUILD") does not free them: it does not scan a disk of format 2
(@ug-ops-rebuild).

=== Disks of the Release Candidate 2.0.0-rc1 <ug-recover-f2-rc1>

#idx("2.0.0-rc1", "disks it wrote")
#idx("old content", "written by 2.0.0-rc1")
#idx("UFSFSC232W")
The release candidate 2.0.0-rc1 could leave damage on a disk that release 2.0.0
does not make and does not repair by itself:

- *Old content.* After a write that failed, or a server that ended while a file
  grew, a file can hold a block with what was stored there before, which can be
  data of a removed file of another user. #cmd("UFSFSCK") does not see old
  content. Write such a file again from its source.

  After a failed write, such a block can also lie past the end of the file,
  among the first 12 blocks. #cmd("UFSFSCK") then reports
  #cmd("UFSFSC214W") with a #cmd("NUMBER") below 12, and from release 2.0.0
  these calls return 8 (CORRUPT):
  - a write that reaches the block\;
  - an open for writing. It leaves the file empty all the same. Open it a
    second time, and write it\;
  - the removal of the last name. The name is gone.

  Neither the open nor the removal frees a block of the file. After you have
  written the files again, stop UFSD and run #cmd("UFSFSCK") with
  #cmd("REPAIR") to get the blocks back.
- *Shared fragments.* When #cmd("ufs_ftruncate") to a shorter size had left a
  file ending inside a block that was never written, a short write into that
  block could leave the file naming fragments that are free. #cmd("UFSFSCK") reports #cmd("UFSFSC203W") while no
  other file has taken them, and #cmd("REPAIR") sets this right. Once two files
  claim them it reports #cmd("UFSFSC220W"), names both inodes and does not
  repair it (@ug-recover-f2-left).
- *An interrupted removal,* or a failed #cmd("ufs_mkdir") or
  #cmd("ufs_symlink"). A file can name blocks that are free, or a name can lead
  to a free inode. Stop UFSD and run #cmd("UFSFSCK") with
  #cmd("REPAIR") before anything else is written to the disk. A file that
  #cmd("REPAIR") brings back and that is larger than about 4 MB (at the block
  size 4096) can read as zeros beyond that size.
- *A name of a free inode.* #cmd("REPAIR") leaves it, with
  #cmd("UFSFSC232W INODE n IS FREE AND n ENTRY(IES) NAME IT"). Start UFSD and
  remove the name before anything else is written to the disk, with
  #cmd("ufs_remove") or the delete of a client, also when it was the name of a
  directory. The removal returns 8 (CORRUPT), and the name is gone. Then run #cmd("UFSFSCK") again.

=== Before You Run It <ug-recover-f2-before>

#idx("UFSFSCK", "DISP=OLD")
Three things come first.

+ *Free the data set.* The job allocates it with #cmd("DISP=OLD"), and UFSD holds
  a data set that it has mounted. A job that asks for it waits. The console
  shows #cmd("IEF099I") for the job, and the job runs when the disk is
  unmounted. The example is a job that was submitted while the disk was mounted,
  and the unmount (@ug-ops-mount) that released it:

  #screen(raw(read("../ex/ug-recover/fsck-wait.txt")))

  Unmount the disk, or stop UFSD (@ug-ops-stop). A check of a disk that is
  being written would report what has not been written yet, and a repair would
  write over it. The program does not look at the disposition: #cmd("DISP=OLD")
  is what keeps UFSD and every other job away from the disk.
+ *Make sure the disk has a /lost+found.* A file that no directory names can be
  put back only into this directory. A disk that UFSFMT formats has none
  (@ug-recover-f2-lf).
+ *Copy the data set* when its content matters. A repair writes to the disk and
  has no undo. #cmd("CHECK") writes nothing, so it can be run at any time.

=== Checking <ug-recover-f2-check>

#idx("UFSFSCK", "CHECK")
The member #cmd("UFSD.SAMPLIB(UFSFSCK)") is a job with two steps. The first
checks, the second repairs and is a comment until you take the comment marks
away. Change the data set name of #cmd("DISKFILE"). The check step is:

#screen(```
//CHECK    EXEC PGM=UFSFSCK
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=IBMUSER.DOC.HOME
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   CHECK
/*
```)

#cmd("CHECK") is the default, so a #cmd("SYSIN") that is empty or #cmd("DUMMY")
checks too. The report goes to #cmd("SYSPRINT"), and errors also to
#cmd("SYSTERM"). The statements #cmd("DDNAME"), #cmd("QUIET"), #cmd("VERBOSE") and
#cmd("HELP") are in the _UFSD Reference_, chapter "The UFSFSCK Utility".

The disk of the example is the disk of 4 MB of @ug-disks-report. UFSD mounted
it read/write, the program of @ug-libufs-f2-write wrote to it, and the operator
cancelled UFSD with #cmd("C UFSD"), the abend of @ug-recover-ends. The check of
that disk:

#screen(raw(read("../ex/ug-recover/fsck-abend-check.txt")))

The lines say, in order:

#tab(caption: [The lines of a check])[
  #table(columns: (1.4in, 1fr),
    [Message], [What it says],
    [#cmd("UFSFSC010I")], [The banner, with the release.],
    [#cmd("UFSFSC100I")], [What is checked: #cmd("CHECK") or #cmd("REPAIR"), the
      format, the number of cylinder groups and of inodes, the block and the
      fragment size, and the mark of the superblock. This disk has one group and
      its mark says not clean.],
    [#cmd("UFSFSC101I")], [The mark is not clean, and #cmd("CHECK") leaves it.
      The text names the usual cause, that the disk was not unmounted.],
    [#cmd("UFSFSC190I")], [The total. Findings found, repaired and left, and how
      many passes the program made over the directories and over the blocks
      (@ug-recover-f2-large).],
    [#cmd("UFSFSC090I")], [The records read and written (a record is one block of
      the disk), and the storage the program took.],
  )
]

There is no line between #cmd("UFSFSC101I") and #cmd("UFSFSC190I") because there
is no finding: the disk is consistent. The return code is 0, although the mark
says not clean. A finding has a line of its own, and the return code is then 8
(@ug-recover-f2-rc).

=== Repairing <ug-recover-f2-repair>

#idx("UFSFSCK", "REPAIR")
Change the statement to #cmd("REPAIR") and run the job again. For the disk of the
example nothing is wrong, and the repair sets the mark:

#screen(raw(read("../ex/ug-recover/fsck-abend-repair.txt")))

#cmd("UFSFSC102I") says the program marked the superblock clean, and
#cmd("UFSFSC090I") says it wrote one record, the superblock. The return code is
0, as no finding was made. The mark is set only when nothing is left. A repair
that leaves a finding marks the disk not clean, whatever it was before
(@ug-recover-f2-left).

The next examples use a copy of that disk on which three things were changed on
a host, to make the report show findings: the link count of one file was set to
2, the entry that names a second file in its directory was cleared (the file
stayed), and the bit in the fragment map that says a fragment of a file is in use
was set to free. The copy was loaded into a data set of its own
(@ug-disks-f2-load), with the mark set to not clean. The check:

#screen(raw(read("../ex/ug-recover/fsck-damaged-check.txt")))

A finding is a line #cmd("UFSFSCnnnW"), the text, and a verdict at the end.
#cmd("NOT REPAIRED (CHECK)") says that a #cmd("CHECK") run changes nothing. The
three lines are, in the order of the passes (@ug-recover-f2-passes):

- #cmd("UFSFSC230W"): the link count of inode 5 is 2, and the directories name
  it once.
- #cmd("UFSFSC231W"): inode 8 is a file of 5 bytes (the mode is in octal,
  #cmd("100644") is a plain file with #cmd("rw-r--r--")) that no directory names.
  A repair would put it into #cmd("/lost+found") (@ug-recover-f2-lf).
- #cmd("UFSFSC203W"): in group 0, one fragment that a file uses is marked free in
  the map of the group. This is the dangerous kind: UFSD could hand the fragment
  to a second file.

The return code of the step is 8, and the job ends with 8. The repair, with the
same data set:

#screen(raw(read("../ex/ug-recover/fsck-damaged-repair.txt")))

Every verdict is now #cmd("REPAIRED"), and the return code is 4: everything
found was repaired, and the program marked the disk clean. A check after the
repair finds nothing:

#screen(raw(read("../ex/ug-recover/fsck-damaged-again.txt")))

The repaired disk is an ordinary disk. UFSD mounted it read/write (the console
showed #cmd("UFSD060I MOUNTED IBMUSER.DOC.DAMAGED ON /F2R (RW)")), and the file
that had no name was in #cmd("/lost+found") (@ug-recover-f2-lf).

=== An Inode Without a Name <ug-recover-f2-unlinked>

#idx("UFSFSCK", "unlinked inode")
A file that was open when its last name was removed, and that the server still
held when it abended or was cancelled, is an inode with link count 0 and no
name. A removal that was interrupted can leave the same
(@ug-recover-f2-unused). UFSD does not free such an inode at the next mount.
#cmd("UFSFSCK") frees it. The example is the same copy of the disk, with the name of one file
removed and its link count set to 0, which is what such a file looks like. The
check finds one thing:

#screen(raw(read("../ex/ug-recover/fsck-unlinked-check.txt")))

The repair finds more:

#screen(raw(read("../ex/ug-recover/fsck-unlinked-repair.txt")))

#cmd("CHECK") reports the inode, and #cmd("REPAIR") reports what follows from
freeing it: the inode map and the counts of the group, the fragment of the file,
the summary of the group and the totals of the superblock no longer match. They
are findings of the same run, and the program repairs them at once. The number
of findings of a repair can therefore be higher than that of the check before.

=== Lost Files and /lost+found <ug-recover-f2-lf>

#idx("lost+found")
#idx("UFSFSCK", "lost files")
A _lost file_ is an inode in use that no directory names. #cmd("UFSFSCK") treats
it in one of three ways:

- A directory: the program reports it and leaves it. It does not reconnect a
  directory (@ug-recover-f2-left).
- A file with link count 0 or without data: the program frees the inode
  (#cmd("INODE FREED"), see above).
- Any other file: the program gives it a name in the directory
  #cmd("lost+found") of the root, the name #cmd("#") and the number of the inode,
  and sets its link count to 1. Owner, mode and data are as they were. Rename it
  with a client.

The program looks for the name #cmd("lost+found"), in lower case, in the root
directory of the disk. The entry must be a directory with a link count above 0.
It never makes the directory and never makes it larger: the new name goes into
an empty entry or into the room behind an entry of the blocks that the directory
has. A directory that #cmd("mkdir") makes has one chunk of 512 bytes, which
holds about thirty names of lost files. If there is no directory, or no room, the
file stays lost, the finding is #cmd("NOT REPAIRED"), the return code is 8 and
the disk stays not clean. A disk that #cmd("UFSFMT") formats has no
#cmd("/lost+found"), so make one before the disk is needed.

The example is a copy of a disk that had none, with one file made lost. The
check says #cmd("NO /lost+found"). The repair finds that there is none:

#screen(raw(read("../ex/ug-recover/fsck-nolf-repair.txt")))

Make the directory with a program of the library (@ug-libufs), on the disk
mounted read/write. A client of another kind works as well, if it can make a
directory in the root. The program is:

#code(read("../ex/ug-recover/ufsmklf.c"), numbers: true)

Build and run it as @ug-libufs-build and @ug-libufs-run say, and change
#cmd("MOUNT_DIR") to the mount point of the disk. For the example the disk was
mounted by #cmd("F UFSD,MOUNT DSN=IBMUSER.DOC.NOLF2,PATH=/F2W,MODE=RW"). The
program prints:

#screen(raw(read("../ex/ug-recover/fsck-mklf-run.txt")))

Unmount the disk and run the repair again:

#screen(raw(read("../ex/ug-recover/fsck-nolf-fixed.txt")))

The mark of the disk was not clean before the mount, and it stays so until the
repair, because a disk that was not clean at the mount stays not clean
(@ug-disks-f2-clean). The directory of the repaired disk, mounted on #cmd("/F2R"),
is listed by a program with the loop of @ug-libufs-f2-write:

#code(read("../ex/ug-recover/ufsls.c"), numbers: true)

#screen(raw(read("../ex/ug-recover/fsck-lostfound-ls.txt")))

The file of 5 bytes is the lost file of inode 8.

When the directory is full, #cmd("UFSFSCK") says #cmd("/lost+found HAS NO ROOM")
for the files that do not fit. Remove the names that you do not need from
#cmd("/lost+found"), which gives their room back (_UFSD Reference_, "What UFSD
Writes to a Disk of Format 2"), and run the repair again.

=== What UFSFSCK Leaves <ug-recover-f2-left>

#idx("UFSFSCK", "not repaired")
Some things are not arithmetic on the inodes but decisions about data. The
program reports them with #cmd("NOT REPAIRED"), keeps what it cannot judge, and
ends with return code 8:

- a fragment that two files claim (#cmd("UFSFSC220W"));
- a block pointer that points outside the data area of the disk
  (#cmd("UFSFSC212W")), and a file type that does not exist
  (#cmd("UFSFSC210W"));
- a directory entry that names a free inode or an inode that is not on the disk
  (#cmd("UFSFSC232W")), and a directory chunk that cannot be read
  (#cmd("UFSFSC233W"));
- a directory that no directory names (#cmd("UFSFSC231W"));
- a size that ends before the last block of the file (#cmd("UFSFSC214W")) and a
  directory size that is not a multiple of 512 (#cmd("UFSFSC215W"));
- a wrong block count of an inode that also has a pointer outside the disk
  (#cmd("UFSFSC213W"));
- a wrong summary of a group, when a file claims a part of the summary area of
  the disk (#cmd("UFSFSC240W"), with #cmd("UFSFSC220W")).

The program frees no block of an inode that it cannot follow. While a finding of
#cmd("UFSFSC210W") or #cmd("UFSFSC212W") stands, the fragments that are free but
marked in use stay so (#cmd("KEPT: A POINTER CANNOT BE FOLLOWED")). A repair
that leaves a finding marks the disk not clean.

#idx("UFSFSC214W")
#idx("UFSFSCK", "after UFSD ended while a file grew")
One #cmd("UFSFSC214W") is harmless. When UFSD ends by an abend, a cancel or a
failure of the system while a file grows, the new block can be part of the file
on the disk before the new size is. This happens only past the first 12 blocks of
a file, so the message shows a #cmd("NUMBER") of 12 or more. The block belongs to
the file and is marked as used, and the file has the size it had before the write
that did not finish.

#cmd("REPAIR") repairs what comes with it, such as the block count
(#cmd("UFSFSC213W")) and the summaries, and leaves this finding. The run ends
with return code 8, and so do later runs while the file stays as it is. The disk
stays marked not clean, and UFSD still mounts it (@ug-recover-f2-mount). Read the
other lines of each report all the same: a new finding ends with the same return
code.

This holds for this course of events only. With another cause, #cmd("UFSFSC214W")
can mean that the size is damaged and that the file holds data that the size does
not reach. A #cmd("NUMBER") below 12 on a disk that 2.0.0-rc1 wrote is described
in @ug-recover-f2-rc1.

To get rid of the harmless finding, repair a copy of the disk with
#cmd("fsck_ffs -y") on a host (@ug-recover-f2-host). #cmd("fsck_ffs") reports
#cmd("PARTIALLY TRUNCATED INODE"), gives the block past the size back and keeps
the size. When the size is the damaged part, this gives away data: use this way
only when UFSD ended as described here, and keep an unchanged copy of the
downloaded disk.

#idx("superblock", "values that do not agree")
A disk with cluster maps, with shifted cylinder groups, with other rotational
tables than UFSD writes, or with superblock values that do not agree with each
other is checked and not repaired (#cmd("UFSFSC151W")). The run is then a
#cmd("CHECK") and writes nothing, so the mark stays as it was. On a disk that
UFSFMT wrote, #cmd("UFSFSC151W") means that the superblock is damaged: restore
the data set from a copy. The findings of such a run can come from the wrong
value alone, and a run without findings ends with return code 0.

#note[*A defect* (ufsd\#540): when certain other values of the superblock are
slightly wrong, #cmd("REPAIR") writes to the disk although the value stays wrong,
and can end with return code 4 (_UFSD Reference_, "The UFSFSCK Utility"). Keep a copy of a
data set whose superblock may be damaged before you run #cmd("REPAIR") on it.]

The example is the copy of the disk on which the first block pointer of one
file was set to the block of another, so that two files own one fragment.
The check names both inodes with #cmd("UFSFSC221I"):

#screen(raw(read("../ex/ug-recover/fsck-dup-check.txt")))

The repair sets right what follows from it and leaves the duplicate:

#screen(raw(read("../ex/ug-recover/fsck-dup-repair.txt")))

The fragment that the second file owned before (289) belongs to no file now, and
the repair marks it free, so that the next write can use it. The report names
inodes, not paths, and the program cannot say which of the two files holds the
data that belongs to the shared fragment. Restore the data set from a copy, or
copy off the files you need and format the disk again.

=== Large Disks and the Work Area <ug-recover-f2-large>

#idx("UFSFSCK", "WORK")
#idx("work area")
The program does not keep a map of the disk. What has to be known about the
whole disk, it holds a window at a time: the references of a window of inodes, or
the fragment map of a window of cylinder groups. This is the work area. A disk
that is larger than the window is read in more passes. A larger work area means
fewer passes and the same findings. The storage the program asks for is seven
blocks, the work area and 16 bytes for each cylinder group, once, at the start:
45,080 bytes for the disk of 4 MB above (blocks of 4096, one group, the work area
of 16 KB), which #cmd("UFSFSC090I") shows.

The work area is 16 KB. The statement #cmd("WORK n") gives it in kilobytes, from 4
to 1024. It must hold the fragment map of one cylinder group, a bit for each
fragment, or the program ends with #cmd("UFSFSC150E"). The example is a disk of 65 MB (5 groups, 10240 inodes), empty,
checked with #cmd("WORK 4") and #cmd("VERBOSE"). #cmd("VERBOSE") adds a line for
each pass:

#screen(raw(read("../ex/ug-recover/fsck-verbose.txt")))

The directories were read in 6 passes and the blocks in 3. With the default area
of 16 KB the same disk takes 2 passes over the directories and 1 over the blocks,
and 1616 records. A work area of 1024 KB takes one pass of each, and the job
needs a region for it:

#screen(raw(read("../ex/ug-recover/fsck-work1024.txt")))

The job of this example has #cmd("REGION=4096K"). With the default region of the
test system the same statement ended with #cmd("UFSFSC150E NO STORAGE FOR 1077256 BYTES"). A work area is taken from the region of the step, so ask for a larger
region when you ask for a larger area. The statement accepts the numbers 4 to
1024: #cmd("WORK 1") to #cmd("WORK 3") end with #cmd("UFSFSC024E") and return
code 12.

=== Return Codes <ug-recover-f2-rc>

#tab(caption: [The return codes of UFSFSCK])[
  #table(columns: (0.6in, 1fr),
    [Code], [Meaning],
    [0], [Nothing was found. The disk is consistent. Superblock values that do
      not agree are no finding: a #cmd("REPAIR") names them with
      #cmd("UFSFSC151W") (@ug-recover-f2-left). The mark may have been set.],
    [4], [Something was found, and all of it was repaired, and the disk is marked
      clean.],
    [8], [Something is left: a #cmd("CHECK") that found something, or a repair
      that could not do all.],
    [12], [The disk was not checked: a statement error, a data set that is not a
      disk of format 2 or that the program cannot read as one, a block that cannot
      be read, or too little storage. Read #cmd("SYSTERM").],
  )
]

#cmd("HELP") prints the help text and ends with return code 4.

=== When the Job Ends with Return Code 12 <ug-recover-f2-fatal>

#idx("UFSFSC150E")
The cause is in the first message on #cmd("SYSTERM"). The common ones are a
statement the program does not know (#cmd("UFSFSC011E"), #cmd("UFSFSC015E")), a
data set that is not a disk of format 2 (the example is a disk of format 1,
#cmd("UFSFSC150E")), and a block size of the data set that is neither 4096 nor
8192 (#cmd("UFSFSC020E")). The _UFSD Reference_ lists every message with its
cause.

#idx("damaged disk", "UFSFSCK")
Three messages say that the program will not touch the disk. It has written
nothing:

- #cmd("UFSFSC150E THE GEOMETRY OF THE FILE SYSTEM IS NOT ONE UFSFSCK READS"):
  the superblock describes a layout that the program does not read, for example
  parts of a cylinder group that overlap. #cmd("REPAIR") cannot put this right.
  Restore the data set from a copy.
- #cmd("UFSFSC150E THE FILE SYSTEM HAS n RECORDS, MORE THAN 16777216 CANNOT BE ADDRESSED"):
  the superblock says that the file system has more blocks than BDAM can
  address. When the data set is not that large, the superblock is damaged.
  Restore the data set from a copy.
- #cmd("UFSFSC150E CANNOT READ RECORD n, THE LAST ONE OF THE FILE SYSTEM"): the
  data set ends before the file system does, or its last record cannot be read.
  For an image that was loaded into a data set that is too small, allocate a
  larger one and load the image again (@ug-disks-f2-load). Otherwise check the
  data set and its volume, or restore it from a copy. The server refuses to
  mount such a disk read/write (#cmd("UFSD186E"), @ug-ops-mount).

=== Mounting the Disk Again <ug-recover-f2-mount>

After a repair that ended with 0 or 4 the disk is marked clean and is mounted
as any other (@ug-ops-mount): with #cmd("F UFSD,MOUNT"), or by the configuration
member at the next start. UFSD also mounts a disk that is marked not clean
(@ug-disks-f2-clean), so a disk that UFSFSCK left with return code 8 can be
mounted. Whether you want to is for you to decide: the two files of a duplicate
fragment share it until you resolve it.

== Checking a Disk on a Host with fsck_ffs <ug-recover-f2-host>

#idx("fsck_ffs")
A disk of format 2 can also be checked on a host, with #cmd("fsck_ffs") of
NetBSD, on a copy of the data set. #cmd("UFSFSCK") does not need a copy or a host,
so use it first. The host route is for a disk that you have downloaded anyway.
Check a disk with it in the same cases as in @ug-recover-f2-when.

The check has five steps.

+ *Free the data set.* UFSD holds a data set that is mounted read/write with
  #cmd("DISP=OLD"), and a download of it fails (the answer of mvsMF is
  #cmd("Cannot open dataset")). Unmount the disk (@ug-ops-mount) or stop UFSD
  (@ug-ops-stop).
+ *Download the data set* without any conversion of its bytes, the way
  @ug-disks-f2-load loads one:

  #screen(raw(read("../ex/ug-recover/f2-download.txt")))
+ *Look at the first run.* Names on a disk that UFSD or #cmd("ufsd-utils") wrote
  are EBCDIC, and
  #cmd("fsck_ffs") looks for the ASCII bytes of #cmd(".") and #cmd("..") at the
  start of every directory. Without a change it reports both entries as missing
  in every directory. The example uses #cmd("-n"), which answers every question with no and
  changes nothing, and #cmd("-f"), which checks a disk even if it says that it is
  clean (the output is cut):

  #screen(raw(read("../ex/ug-recover/f2-dots.txt")))
+ *Turn the dots into ASCII,* on the copy. UFSD 2.0.0 has no tool for it. The
  script #cmd("test/host/data/ebcdicdots.py") of the source tree of UFSD, which
  the tests of UFSD use, does it with the option #cmd("--ascii"). It is not part
  of the release, and it follows the directories of up to 12 blocks and one
  single indirect block. The other names stay as they are, as #cmd("fsck_ffs")
  does not look at them. Then run #cmd("fsck_ffs"). Without #cmd("-f") it does
  not check a disk that says clean, and it checks one that says not clean:

  #screen(raw(read("../ex/ug-recover/f2-fsck.txt")))
+ *Repair on the copy, if it reports errors.* Run #cmd("fsck_ffs -y") on the
  copy. The example is a disk that said not clean and had nothing else wrong:

  #screen(raw(read("../ex/ug-recover/f2-fsck-y.txt")))

  Turn the dots back into EBCDIC (#cmd("ebcdicdots.py") without the option), load
  the copy into the data set as in @ug-disks-f2-load, and mount it. A copy with
  ASCII dots is not found by UFSD. A disk that was repaired this way was mounted
  read/write and listed with the program of @ug-libufs-f2-write.

If #cmd("fsck_ffs") changes the disk, only the copy is changed: the data set on
MVS is as it was until you load the copy back.

== Messages of an Abnormal End <ug-recover-msg>

#tab(caption: [The messages that tell you the storage was kept])[
  #table(columns: (1.2in, 1fr),
    [Message], [Meaning],
    [#cmd("UFSD097W")], [The abend path is over. The storage is kept and the
      next start frees it. This is the last message of an abend. It says whether
      the SVC was given back.],
    [#cmd("UFSD170W")], [A clean stop could not give the SVC slot back (no key 0
      for the step, or the entry does not read as it was found, which includes
      an entry that somebody else has changed). The storage is kept, and the next
      start reclaims it.],
    [#cmd("UFSD097E")], [Supervisor state could not be entered at the end. The
      storage is kept and the active flag stays set. The next start reclaims
      it when the server's address space is gone. If it refuses with
      #cmd("UFSD156W"), run #cmd("UFSDCLNP").],
    [#cmd("UFSD098W")], [Clients were still at work when the stop ran out of
      time, or the answer to a client that had been cancelled, detached or
      abended had still not arrived, or a client was still in the SVC routine
      0.2 seconds after the stop had given the SVC back. The storage is kept;
      the next start frees it.],
    [#cmd("UFSD096E")], [The recovery after an abend did not find the control
      block of the server. Nothing was quiesced and the storage is kept. The
      next start frees it.],
    [#cmd("UFSD002E")], [A start was refused because a server is running or
      stopping, or because the anchor cannot be checked. The message before it
      says which.],
    [#cmd("UFSD189W")], [A start or #cmd("UFSDCLNP") found a server that is
      still stopping and freed nothing.],
    [#cmd("UFSD003E")], [A start could not free the storage of an earlier run,
      because it could not enter supervisor state (#cmd("UFSD143E") before it).
      The step ends with return code 8.],
  )
]

The complete list, with the exact text, is in the appendix of the
_UFSD Reference_.

== Changing the Subsystem Name <ug-recover-ssname>

The name of the subsystem entry has changed twice. Early versions of UFSD used
the name #cmd("UFSD"). The name was changed to #cmd("UFS1") in 1.1.0, and to
#cmd("UFS2") in 2.0.0, when the SVC took the place of the subsystem interface.
The name is compiled into every client. A client built for an old name does not
find the new server, and a new server does not see an old subsystem. A client
of a release before 2.0.0 asks for #cmd("UFS1"), finds nothing and gets NULL
from #cmd("ufsnew"). It does not abend, and UFSD is not affected.

On a system that has run an older UFSD, stop the server with #cmd("P UFSD"),
run #cmd("UFSDCLNP") with the old load modules still in place if an orphan is
left, then install the new modules and every rebuilt client together
(@ug-install-upgrade). Delete a companion procedure #cmd("UFSD") in
#cmd("SYS1.PROCLIB") if there is one, because it hides the procedure in the
other library.
