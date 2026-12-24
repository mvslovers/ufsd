#import "../bookmaster/bookmaster.typ": *

= Running UFSD <ug-ops>

#idx("operation")
This chapter is for the operator. It shows how to start and stop UFSD, what
a healthy start and a normal stop look like on the console, and how to look
at a running server and change its mounts. The complete list of commands and
messages is in the _UFSD Reference_.

== Starting <ug-ops-start>

#idx("start")
Start UFSD with the console command #cmd("S"), as in @ug-install-start:

#screen(```
S UFSD
S UFSD,M=UFSDPRM1
S UFSD,D='SYS1.PARMLIB'
```)

At the start, UFSD checks and sets up its surroundings, and then it reads
the configuration. A good start looks like this on the console. The example
is a system with six file systems; the banner reads 2.0.0-DEV because the
screens of this section come from the build of the source tree that became
release 2.0.0:

#screen(raw(read("../ex/ug-ops/start.txt")))

The messages come in the order of the table. The ones in the table that do
not appear above appear only in some cases.

#tab(caption: [The messages of a start, in order])[
  #table(columns: (1.4in, 1fr),
    [Message], [What it tells],
    [#cmd("UFSD000I")], [The version and the commit of the build.],
    [#cmd("UFSD005I")], [The version of LIBC/370 that UFSD was linked with.],
    [#cmd("UFSD006W")], [Only in a build from a changed working tree.],
    [#cmd("UFSD007I")], [How UFSD got its authority: by library (key 0) or by
      SVC (key 8) (@ug-install-auth).],
    [#cmd("UFSD004I")], [Only after a failure: UFSD found the common storage of
      an earlier run and freed it (@ug-recover).],
    [#cmd("UFSD030I") to #cmd("UFSD033I")], [The common storage: the anchor, the
      request pool, the buffer pool and the trace table.],
    [#cmd("UFSD034I")], [The subsystem entry #cmd("UFS2") is registered.],
    [#cmd("UFSD035I")], [The SVC routine #cmd("UFSDSVC") is loaded into the
      common storage.],
    [#cmd("UFSD045I"), #cmd("UFSD047I")], [The session table and the table of
      open files.],
    [#cmd("UFSD060I")], [One line for each file system mounted.],
    [#cmd("UFSD040I")], [How many file systems are mounted.],
    [#cmd("UFSD167I")], [UFSD has taken the SVC (@ug-config-svc). The message
      says which number, what the slot held and where the routine is.],
    [#cmd("UFSD001I")], [UFSD is ready for clients.],
  )
]

UFSD takes the SVC last, when it has mounted the file systems. A client
cannot reach UFSD before that. If the slot is not free, the start ends with
#cmd("UFSD168E") (@ug-config-svc).

UFSD is ready only when #cmd("UFSD001I") has appeared. Whatever stops the
start before it ends the step with return code 8, after a message that says
what failed. @ug-config-failure and @ug-install-trouble list the common
ones.

If the earlier run did not end cleanly, the start frees what it left behind
before it goes on (@ug-recover-auto). If that earlier server still runs, the
new one refuses to start with #cmd("UFSD002E").

== Stopping <ug-ops-stop>

#idx("stop")
#screen(```
P UFSD
```)

#cmd("F UFSD,SHUTDOWN") does the same. UFSD stops accepting requests and
tells the clients that wait for an answer that UFSD is stopping. They leave
at once, and their call returns #cmd("UFSD_RC_CORRUPT") (the console says
#cmd("UFSD171I") when there were such clients). UFSD writes the superblock
of every file system back, except those that are mounted with
#cmd("MODE(RO)"). The root is written, too, although #cmd("MOUNT LIST") shows
it as #cmd("RO"). Then it waits up to about 10 seconds for the clients that are
still inside its SVC routine, and gives the SVC back, which it says with
#cmd("UFSD169I"). On the console this shows as:

#screen(raw(read("../ex/ug-ops/stop.txt")))

The line #cmd("UFSD131I") appears once for each file system that is written back.
For a file system of format 2 the stop also writes what the buffers hold, and the
superblock says that the disk is clean (@ug-disks-f2-clean). A stop is therefore
a proper end for a disk of format 2, with or without an unmount before it. If a
superblock cannot be written, there is #cmd("UFSD130W SUPERBLOCK WRITEBACK FAILED FOR DSN=...") in its place. Treat that as a damaged file system and
check it before the next start. From release 2.0.0, a failure to write what the
block buffers still hold gives #cmd("UFSD163W BLOCK BUFFER WRITEBACK FAILED FOR DSN=...")
after that line, with the same advice. In the same way, a failure to write what
the group buffers still hold gives #cmd("UFSD165W GROUP CACHE WRITEBACK FAILED FOR DSN=...").

A clean stop frees all common storage. If clients were still at work when the
time of about 10 seconds ran out, UFSD says #cmd("UFSD098W n CLIENT(S) STILL IN FLIGHT -- CSA RETAINED, RECLAIMED AT NEXT START"), keeps the storage, and ends with
#cmd("UFSD099I"). The next start frees it.

Stop the programs that use UFSD, such as HTTPD or FTPD, before you stop
UFSD. A request that UFSD has not answered when it stops is not completed.

== The Operator Commands <ug-ops-commands>

#idx("MODIFY")
All commands go through the MODIFY command, #cmd("F UFSD,command"). UFSD
reads at most 63 characters of the command, folds them to upper case and
ignores trailing blanks. The answers are console messages.

#tab(caption: [The operator commands])[
  #table(columns: (3in, 1fr),
    [Command], [What it does],
    [#cmd("STATS")], [Counters, free pools, the mounted file systems.],
    [#cmd("SESSIONS")], [The active client sessions.],
    [#cmd("SESSIONS PRUNE")], [Releases the sessions whose address space no
      longer exists or whose job or step no longer runs in it.],
    [#cmd("MOUNT LIST")], [The mounted file systems.],
    [#cmd("MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]")], [Mounts a data set.],
    [#cmd("UNMOUNT PATH=/path")], [Unmounts the file system at that path.],
    [#cmd("TRACE ON"), #cmd("TRACE OFF"), #cmd("TRACE DUMP")], [Switches
      the request trace and prints the trace table.],
    [#cmd("REBUILD")], [Rebuilds the free-block and free-inode caches of the
      read/write file systems.],
    [#cmd("HELP")], [Lists the commands.],
    [#cmd("SHUTDOWN")], [Stops UFSD, like #cmd("P UFSD").],
  )
]

A command that UFSD does not know, or a bare #cmd("MOUNT"), #cmd("UNMOUNT") or
#cmd("TRACE") without its operand, gets #cmd("UFSD021E UNKNOWN COMMAND: ...")
followed by the list of commands (#cmd("UFSD020I")).

=== Looking at the Server <ug-ops-stats>

#idx("STATS")
#cmd("F UFSD,STATS") shows the state of the server:

#screen(raw(read("../ex/ug-ops/stats.txt")))

Note that #cmd("UFSD017I") comes before #cmd("UFSD016I"). The line
#cmd("UFSD018I") appears once for each file system. After #cmd("RW") comes the
owner of the mount, if there is one, in parentheses.

Each of #cmd("FREEBLK") and #cmd("FREEINODE") has two numbers. The first is the
number of entries in the cache that UFSD keeps in the superblock (at most 51
for blocks and 64 for inodes), and the second is the total number of free blocks or
inodes of the file system. Read the free space from the second number. In the
example the file system on #cmd("/tmp") has 1275 free blocks, of which 51 are in
the cache. The first number goes up and down as UFSD uses and refills the
cache, and it is no reason for concern.

For a file system of format 2 (@ug-disks-f2) the first number is always 0:
UFSD keeps no cache for it. The second numbers are the free blocks and the free
inodes that the superblock of the disk counts. Free fragments, the parts of a
block, are not counted. They do not change while the disk is mounted read only.
The disk of @ug-disks-f2-mount, which is mounted read only, shows this:

#screen(raw(read("../ex/ug-ops/stats-f2.txt")))

On a disk that is mounted read/write they follow every write. The disk of
@ug-libufs-f2-write after the run of its program, with 951 blocks and 2040
inodes free, shows it:

#screen(raw(read("../ex/ug-ops/stats-f2-rw.txt")))

The numbers to watch are the free requests and buffers (they should return
to their maximum when no client is active), #cmd("IN FLIGHT") (the requests
being served at this moment), and the free blocks and inodes of each file
system. When the free blocks or the free inodes run out, clients get write
errors, and the only cure is a larger disk (@ug-disks). The counter
#cmd("ERRORS") counts hard errors only: input/output errors, no space, no
free inodes, a damaged request, an unknown function and an invalid session or
argument. A file that does not exist, a name that exists already and a
refused write on a read only or foreign file system are normal answers
and are not counted.

#cmd("F UFSD,SESSIONS") shows who is connected:

#screen(raw(read("../ex/ug-ops/sessions.txt")))

A session belongs to one client program. #cmd("FDS") is the number of open
files and the most it may have. The user ID in #cmd("OWNER") is the one that
the write check of a mount compares (@ug-config-access). If a client ended
without closing its session, the session stays in the list.

A batch job runs in the address space of an initiator, and the initiator
keeps that address space when the job ends. Releases before 2.0.0 judged a
session by its address space alone, and did not release the session of a batch
job. From release 2.0.0, #cmd("SESSIONS PRUNE") releases a session when

- the address space of the client no longer exists, or another address space
  has taken its number,
- the job that opened the session no longer runs in the initiator, because it
  has ended or was cancelled, or
- the step that opened the session is over and another step of the job, or
  another job, runs in the initiator now.

It answers #cmd("UFSD052I") for each session it releases and #cmd("UFSD053I") for
the total. A session of a step that still runs is not released. A
started task or a TSO user is judged by its address space only.

The open files of a released session are closed. The blocks of a file that was
removed while it was open come free then (@ug-libufs-open). UFSD does not
release a session at the moment the job ends: it looks when the operator enters
#cmd("SESSIONS PRUNE"), and when a client opens a session from the same address
space under another job. That open releases the sessions that the earlier job of
that address space left, and answers with #cmd("UFSD052I") for each, without any
#cmd("SESSIONS PRUNE") and without #cmd("UFSD053I"). A session that a job left
behind therefore stays in #cmd("SESSIONS") until one of the two happens.

#note[UFSD tells two steps of a job apart by the step name. Two steps without
a name look like one step to it. When the first leaves a session and the second
opens none, the session stays until the job has ended. Then the next
#cmd("SESSIONS PRUNE"), or the next session open from that initiator, releases it.]

=== Mounting and Unmounting <ug-ops-mount>

#idx("mount", "dynamic")
#idx("MOUNT LIST")
#cmd("MOUNT LIST") shows the table of the mounted file systems, with the mode
and the owner. Use it to check what UFSD understood of the configuration:

#screen(raw(read("../ex/ug-ops/mount-list.txt")))

Release 2.0.0 and later: a file system of format 2 has #cmd("FORMAT=2") at the
end of its line (@ug-disks-f2-mount has a list). A line of format 1 is as it
was.

To mount a file system while UFSD runs, give the data set and the path:

#screen(```
F UFSD,MOUNT DSN=PROJECT.DATA,PATH=/proj,MODE=RW
F UFSD,MOUNT DSN=HERC01.UFSHOME,PATH=/u/herc01,MODE=RW,OWNER=HERC01
```)

The answer is #cmd("UFSD060I MOUNTED ... ON ... (RW)"). The console folds the
commands to upper case before UFSD reads them, so the answers name the paths
as #cmd("/PROJ") and #cmd("/U/HERC01"), not as typed. Neither directory is on
the root disk of the system of the example, so each mount gives the warning
#cmd("UFSD126W") first (the fourth rule below). Both disks were formatted by
#cmd("UFSFMT") just before, so the scan of the free list that
#cmd("UFSD158I") reports (see below) came first, too. Its lines are left out of
the example:

#screen(raw(read("../ex/ug-ops/mount-case.txt")))

#cmd("MOUNT LIST") shows the two mounts with the upper case paths, next to the
mounts of the configuration member, which keep their case:

#screen(raw(read("../ex/ug-ops/mount-list-case.txt")))

Four rules apply:

- The path must be absolute (#cmd("UFSD065E")), and nothing may be mounted
  on it already (#cmd("UFSD067E")).
- The path is folded to upper case, because the console does that to the
  whole command. A mount point such as #cmd("/u/herc01") made from the
  console is therefore #cmd("/U/HERC01"). Use the configuration member for
  paths with lower case letters. An #cmd("UNMOUNT") folds its path in the
  same way (see the end of this section).
- The mode is read/write only if the value begins with #cmd("RW"). Anything
  else is read only. A file system of format 2 is mounted read/write when it
  can be written, and read only, with #cmd("UFSD164I"), when it cannot
  (release 2.0.0 and later, see below).
- The console command does not create the directory of the mount point. If
  the directory is not there, the mount is made all the same, with the warning
  #cmd("UFSD126W MOUNT POINT path NOT FOUND ON PARENT DISK"). A mount made from
  the member creates the directory (@ug-config-points).

A file system of format 2 (@ug-disks-f2) that is asked for read/write is
mounted read/write and answered like any other, with the mode #cmd("RW") in
#cmd("UFSD060I") (@ug-disks-f2-mount has the example). If the disk cannot be
written, for instance because its groups have cluster maps, UFSD mounts it read
only and says so first with #cmd("UFSD164I"). The example is the command
#cmd("F UFSD,MOUNT DSN=IBMUSER.UFS1.IMAGE,PATH=/F2A,MODE=RW") on a disk of
format 2 that #cmd("makefs") wrote:

#screen(raw(read("../ex/ug-ops/mount-f2.txt")))

The directory #cmd("/F2A") was there, so there is no #cmd("UFSD126W").

A mount made this way is not saved. It is gone when UFSD stops. To keep it,
add it to the member.

#idx("end mark")
#idx("UFSD158I")
*The mount checks the free list.* When UFSD mounts a file system read/write, it looks at the list
of free blocks in the superblock. A list that has entries and does not end with the end
mark (@ug-ops-rebuild) is rebuilt once, by the same scan as #cmd("REBUILD"), and the list
is written back with the mark. This is the case for a file system on which an
earlier release scanned for free blocks, and for a disk of format 1 that #cmd("UFSFMT") has formatted,
because the utility does not write the mark on format 1. The mount says so with the messages of the scan
and then #cmd("UFSD158I FREE BLOCK LIST OF DSN=dsn HAD NO END MARK, REBUILT (FREEBLK=n)"),
before #cmd("UFSD060I"). The next mount finds the mark and says nothing. A file system of
format 2 has no free list, so the mount does not look at one. A read-only mount never
scans and never writes, so a file system that you mount with #cmd("MODE=RO") keeps its
list until it is mounted read/write. The root is mounted read/write at the start, so it is
checked like the others. An empty list is left alone: the first write that needs a block
scans anyway.

The example is the first start with the scan (release 1.5.3 and later) on three file systems whose lists an
earlier release had built. The server was a build of the source tree that was 1.6.0-dev then. The root is scanned, too, although #cmd("MOUNT LIST") shows
it as #cmd("RO") afterwards:

#screen(raw(read("../ex/ug-ops/mount-scan.txt")))

The next start shows only the #cmd("UFSD060I") and #cmd("UFSD040I") lines. A
#cmd("MOUNT") from the console does the same for the data set it mounts. This is a new
disk of format 1 from #cmd("UFSFMT"), which had been mounted read only before without a scan:

#screen(raw(read("../ex/ug-ops/mount-scan-rw.txt")))

While the scan runs, UFSD handles no other request, so the first read/write mount of a file system
takes as long as a #cmd("REBUILD") of it (@ug-ops-rebuild) and is the longer the larger the file system is.
If the scan fails, the message is #cmd("UFSD159W") and the file system is mounted all the
same. If the scan itself fails, the list stays empty and nothing is written. If only the
write of the superblock fails, the list in memory is complete, but the disk may not carry the
mark. In both cases the next mount scans again. Remove the cause and enter
#cmd("F UFSD,REBUILD"). The Reference lists both messages.

#idx("UFSD160I")
#idx("UFSD161W")
#idx("reclaim", "unlinked inodes")
*The mount frees files that lost their name.* From release 2.0.0, a client can
remove the last name of a file that it has open, and the file stays until the
last close (@ug-libufs-open). If UFSD stops in the meantime, the inode stays on
the disk with no name and no link, and nobody has it open at the next start. The
mount of a read/write file system looks for such inodes in one pass over its
inode list, and frees each one with its blocks. It says so with
#cmd("UFSD160I n UNLINKED INODE(S) OF DSN=dsn RECLAIMED (b BLOCKS FREED)"),
before #cmd("UFSD060I"). When there is nothing to free, the mount says nothing.
The check runs at every read/write mount: the root, the mounts of the member and
#cmd("MOUNT") from the console. A read-only mount never scans and never writes.
A file system of format 2 is not scanned: an inode of it that lost its last name
while a client had the file open, when the server stopped before the close,
stays in use until the disk is repaired with #cmd("UFSFSCK")
(@ug-recover-f2-unlinked).
It cannot take a file that has a name: UFSD, UFSFMT and ufsd-utils all write a
link count of 1 or more for every file and directory they make.

The example is a client that opened a file of 8 blocks in #cmd("/tmp"), removed
its name, and went on holding the file while UFSD was stopped with #cmd("P UFSD")
and started again. #cmd("STATS") showed 1269 free blocks of #cmd("UFSD.SCRATCH")
while the client held the file, and 1277 after the start:

#screen(raw(read("../ex/ug-ops/reclaim.txt")))

If the pass cannot finish, the message is
#cmd("UFSD161W RECLAIM OF UNLINKED INODES OF DSN=dsn STOPPED RC=n"). The file
system is mounted all the same, the inodes that were not freed stay as they were,
and the next mount tries again. The Reference lists both messages. A release
before 2.0.0 does not look for these inodes: it counts such an inode as in use
in its scans of free blocks and leaves it alone, so a disk that UFSD 2.0.0 has
written mounts there without harm.

#note[UFSD does not check whether the data set is mounted already. It compares
only the path, and #cmd("/tmp") and #cmd("/TMP") are two paths. The example
mounts a data set a second time on the upper case form of its path:]

#screen(raw(read("../ex/ug-ops/mount-dup.txt")))

The data set is now open twice for writing, with two copies of its superblock
in storage, and each copy is written back. Run #cmd("MOUNT LIST") before you
mount, and never mount a read/write data set twice.

#cmd("UNMOUNT PATH=/path") (or just #cmd("UNMOUNT /path")) writes the
superblock back, closes the data set and frees it. The answer is
#cmd("UFSD064I UNMOUNTING dsn FROM path"), and for a read/write file system
#cmd("UFSD131I"):

#screen(raw(read("../ex/ug-ops/unmount.txt")))

For a file system of format 2 the same two messages come. Before the
#cmd("UFSD131I") UFSD has written what the buffers hold, and the superblock
that it writes says that the disk is clean (@ug-disks-f2-clean):

#screen(raw(read("../ex/ug-ops/unmount-f2.txt")))

The console folds the path of #cmd("UNMOUNT") to upper case, as it does for
#cmd("MOUNT"). The command #cmd("F UFSD,UNMOUNT PATH=/proj") finds the mount
that the example above made on #cmd("/PROJ"), and the answer names the path
in upper case:

#screen(raw(read("../ex/ug-ops/unmount-case.txt")))

*A mount made from the member with a lower case path cannot be unmounted from
the console.* The member of the example holds
#cmd("MOUNT DSN(PROJECT.DATA) PATH(/proj) MODE(RW)"). #cmd("MOUNT LIST") shows
#cmd("/proj"), and the command #cmd("F UFSD,UNMOUNT PATH=/proj") is folded to
#cmd("/PROJ"), which is another path:

#screen(raw(read("../ex/ug-ops/unmount-lower.txt")))

Stop UFSD to release such a mount, or give the mount point of the member in
upper case.

The root
cannot be unmounted (#cmd("UFSD132E")), and a path with nothing mounted on it
gets #cmd("UFSD133E"). Unmount a file system only when no client has a file
open on it.

=== The Trace <ug-ops-trace>

#idx("TRACE")
UFSD can keep a trace of its requests in a table of 256 entries in the common
storage. #cmd("TRACE ON") switches it on and
#cmd("TRACE OFF") switches it off, each answered by #cmd("UFSD083I TRACE ENABLED")
or #cmd("UFSD083I TRACE DISABLED"). The recording is on from the start of UFSD.
#cmd("TRACE DUMP") prints the table, oldest first, as
#cmd("UFSD080I TRACE DUMP: n ENTRies") and a #cmd("UFSD081I") line for each entry:
a number, the time stamp (#cmd("T")), the kind of event (#cmd("F")), a code (#cmd("RC")) and the session
(#cmd("SESS")), all in hexadecimal. The Reference lists the events.

#screen(raw(read("../ex/ug-ops/trace-dump.txt")))

From release 2.0.0, UFSD answers a request only for the job that opened the
session: a request that names the session of another address space or of another
job gets the return code BADSESS, as for a token that UFSD does not know. When one
address space is refused again and again, at the fifth refusal and each time the
number has doubled, the trace gets an entry with #cmd("F=00F3"). #cmd("SESS")
holds the ASID of that address space, and #cmd("RC") the number of refusals so
far (see TRACE in the Reference). A program that uses its own session is not
refused.

The table is for the
support of the product. When you report a problem, say that you have it.

=== Rebuilding the Free Lists <ug-ops-rebuild>

#idx("REBUILD")
UFSD keeps a cache of free blocks and free inodes for each file system and
refills it by a scan when it runs empty (#cmd("UFSD070I") and #cmd("UFSD076I")
during a write). #cmd("REBUILD") scans every read/write file system of format 1
at once and fills the caches. It skips the file systems that are mounted with
#cmd("MODE(RO)") and, in release 2.0.0 and later, those of format 2
(#cmd("UFSD072I")). The root is scanned although
#cmd("MOUNT LIST") shows it as #cmd("RO"). Each
file system gets #cmd("UFSD073I REBUILD: SCANNING ...") and then
#cmd("UFSD074I REBUILD: ... DONE, FREEBLK=n FREEINODE=n") or
#cmd("UFSD075E ... FAILED"). Because UFSD does one thing at a time, clients wait
until the scan is over. On a large disk that can take some time, so choose a
quiet moment.

A file system of format 2 has no cache of free blocks and no free list, and
#cmd("REBUILD") does not scan it. If it is mounted read/write, #cmd("REBUILD")
says #cmd("UFSD072I REBUILD: SKIPPING ddname (FORMAT 2)") and goes on with the
next file system (release 2.0.0 and later). Nothing on the disk is changed. It
is no fault. A disk of format 2 is checked with #cmd("UFSFSCK")
(@ug-recover-f2). In the example the first disk is a disk of format 2 that is
mounted read/write, and the second one a disk of format 2 that is mounted read
only:

#screen(raw(read("../ex/ug-ops/rebuild-f2.txt")))

#cmd("REBUILD") does not repair files that were stored wrongly before: files
that already share a block (releases before 1.5.2 could cause that) stay
damaged. What it does guarantee, since release
1.5.3, is the free list. After a scan the list of free blocks of a file system
names only blocks that no file uses. It ends with an entry 0, the end mark: UFSD
reads a 0 as "no chain block follows", never reads the block before it as a chain
block, and scans the inodes again when the list is used up down to the mark.
The list therefore keeps naming only free blocks while it is used up. A list
that a scan of an earlier release built has no end mark. UFSD rebuilds it at
the next read/write mount (@ug-ops-mount), so you do not need to run
#cmd("REBUILD") for that.

In the example, a further file system was mounted with #cmd("MODE=RO"). The
names #cmd("UFD00001") and so on are the DD names that UFSD gave the data sets
when it allocated them. The number counts up with each mount, also after an
unmount, so it does not tell the place of the file system in the table.

#screen(raw(read("../ex/ug-ops/rebuild.txt")))

A line such as #cmd("FOUND 126 INODES (CACHE REFILLED TO 64)") shows the total
number found and the size of the cache after the refill. The cache holds at
most 51 entries for blocks and 64 for inodes. After a scan of the blocks, the
first entry is the end mark, so the cache holds at most 50 blocks:
#cmd("FOUND 50 BLOCKS (CACHE REFILLED TO 51)"). The mark counts as an entry,
so #cmd("FREEBLK=51") in #cmd("UFSD074I") stands for 50 blocks and the mark. On a file system with fewer free
blocks the scan finds that number, and the cache holds one more entry than
blocks.

== Things to Know <ug-ops-know>

- UFSD handles one request at a time. A slow disk delays all clients.
- UFSD writes the superblock of a read/write file system back at the stop
  and at an unmount. Use #cmd("P UFSD") to stop it, and cancel it only when
  it does not react (@ug-recover).
- The console messages are plain WTO messages with no routing code of their
  own, and the text of one is at most about 124 characters.
