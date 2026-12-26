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
is a system with three file systems. The hash in #cmd("UFSD000I") is the commit
of the build the screen was taken from\; your console shows the commit of your
build:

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
    [#cmd("UFSD034I")], [The subsystem #cmd("UFS1") is registered.],
    [#cmd("UFSD035I")], [The SSI router is loaded into the common storage.],
    [#cmd("UFSD045I"), #cmd("UFSD047I")], [The session table and the table of
      open files.],
    [#cmd("UFSD070I"), #cmd("UFSD076I"), #cmd("UFSD158I") or #cmd("UFSD159W")],
      [Only before the #cmd("UFSD060I") of a read/write file system whose list of
      free blocks has no end mark: the scan and its result (@ug-ops-mount).],
    [#cmd("UFSD060I")], [One line for each file system mounted.],
    [#cmd("UFSD040I")], [How many file systems are mounted.],
    [#cmd("UFSD001I")], [UFSD is ready for clients.],
  )
]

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

#cmd("F UFSD,SHUTDOWN") does the same. UFSD stops accepting requests, waits
up to about 10 seconds for the requests in progress, and writes the
superblock of every file system back, except those that are mounted with
#cmd("MODE(RO)"). The root is written, too, although #cmd("MOUNT LIST") shows
it as #cmd("RO"). On the console this shows as:

#screen(raw(read("../ex/ug-ops/stop.txt")))

The line #cmd("UFSD131I") appears once for each file system that is written back. If a
superblock cannot be written, there is #cmd("UFSD130W SUPERBLOCK WRITEBACK FAILED FOR DSN=...") in its place. Treat that as a damaged file system and
check it before the next start.

A clean stop frees all common storage. If clients were still at work when the
time of about 10 seconds ran out, UFSD says #cmd("UFSD098W n CLIENT(S) STILL IN FLIGHT -- CSA RETAINED, RECLAIMED AT NEXT START"), keeps the storage, and ends with
#cmd("UFSD099I"). The next start frees it.

Stop the programs that use UFSD, such as HTTPD or FTPD, before you stop
UFSD. A request that is still in progress when the time runs out is not
completed. A program that keeps running over a stop and a start has to open a
new session (@ug-libufs-restart).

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
    [#cmd("SESSIONS PRUNE")], [Releases the sessions of address spaces that no
      longer exist.],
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

From release 1.5.4, the second number of #cmd("FREEBLK") can be lower than the
number of blocks that are free. This happens after an open for writing that
could not release all old blocks of a file (@ug-ops-rebuild).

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
without closing its session, the session stays in the list. #cmd("SESSIONS PRUNE")
looks for the address spaces that no longer exist and releases their
sessions, with #cmd("UFSD052I") for each and #cmd("UFSD053I") for the total.

=== Mounting and Unmounting <ug-ops-mount>

#idx("mount", "dynamic")
#idx("MOUNT LIST")
#cmd("MOUNT LIST") shows the table of the mounted file systems, with the mode
and the owner. Use it to check what UFSD understood of the configuration:

#screen(raw(read("../ex/ug-ops/mount-list.txt")))

To mount a file system while UFSD runs, give the data set and the path:

#screen(```
F UFSD,MOUNT DSN=PROJECT.DATA,PATH=/proj,MODE=RW
F UFSD,MOUNT DSN=IBMUSER.UFSHOME,PATH=/u/ibmuser,MODE=RW,OWNER=IBMUSER
```)

The answer is #cmd("UFSD060I MOUNTED ... ON ... (RW)"). Four rules apply:

- The path must be absolute (#cmd("UFSD065E")), and nothing may be mounted
  on it already (#cmd("UFSD067E")).
- The path is folded to upper case, because the console does that to the
  whole command. A mount point such as #cmd("/u/ibmuser") made from the
  console is therefore #cmd("/U/IBMUSER"). Use the configuration member for
  paths with lower case letters.
- The mode is read/write only if the value begins with #cmd("RW"). Anything
  else is read only.
- The console command does not create the directory of the mount point. If
  the directory is not there, the mount is made all the same, with the warning
  #cmd("UFSD126W MOUNT POINT path NOT FOUND ON PARENT DISK"). A mount made from
  the member creates the directory (@ug-config-points). From release 1.5.4, the
  warning ends in #cmd("CANNOT BE READ ON PARENT DISK") instead if a directory
  on the way to the mount point cannot be read.

A mount made this way is not saved. It is gone when UFSD stops. To keep it,
add it to the member.

#idx("data set too small")
#idx("last block")
#idx("UFSD186E")
#idx("UFSD187W")
#idx("UFSD188E")
*The mount checks the size of the data set.* From release 1.5.4, a mount reads
the last block of the file system, as the superblock names it. The read fails if
the data set is smaller than the file system, or if that block is damaged.
#cmd("UFSD063E") then names the block, and the result depends on the mount:

- A read/write mount, by #cmd("MOUNT") or by a #cmd("MOUNT") statement, is
  refused with #cmd("UFSD186E")\; for a statement, #cmd("UFSD123W") follows.
  UFSD does not mount the data set read only instead.
- A read-only mount is made, with the warning #cmd("UFSD187W").
- The root is mounted, with #cmd("UFSD187W"), and UFSD starts.

To get at the files of a refused data set, mount it read only, for example:

#screen(```
F UFSD,MOUNT DSN=PROJECT.DATA,PATH=/proj,MODE=RO
```)

Copy what you need to another file system. A read of a block that cannot be
read usually ends with the return code 52. One case gives no error: a listing
leaves out the entries of a directory block that cannot be read.

A file whose indirect block cannot be read keeps only its first 16 blocks
readable (64 KB at a block size of 4096), and a read beyond them ends with 52
(@ug-libufs-trouble). A program that does not call #cmd("ufs_ferror") takes
this for the end of the file. So before you restore or format the data set,
compare the size of each copy with the size in the listing. This does not find
a file that the listing leaves out. A #cmd("UFSD063E") after #cmd("UFSD187W")
says that a block could not be read, even if no copy reported an error. UFSD
gives it only once for each mounted file system.

Then restore the data set from a copy, into a data
set that holds the whole file system, or format it again with #cmd("FORCE"),
which destroys its files (@ug-disks). Do the same for a root that was mounted
with #cmd("UFSD187W"), and do it soon: UFSD mounts the root read/write.

The check reads one block only. A mount without these messages does not prove
that every block can be read. A data set whose block size is below 512 is not
mounted in any mode (#cmd("UFSD062E"), #cmd("UFSD124E")). If UFSD gets no
storage for the check, it does not mount the data set either
(#cmd("UFSD188E")).

#idx("end mark")
#idx("UFSD158I")
*The mount checks the free list.* When UFSD mounts a file system read/write, it looks at the list
of free blocks in the superblock. A list that has entries and does not end with the end
mark (@ug-ops-rebuild) is rebuilt once, by the same scan as #cmd("REBUILD"), and the list
is written back with the mark. This is the case for a file system on which an
earlier release scanned for free blocks, and for a disk that #cmd("UFSFMT") has formatted,
because the utility does not write the mark. The mount says so with the messages of the scan
and then #cmd("UFSD158I FREE BLOCK LIST OF DSN=dsn HAD NO END MARK, REBUILT (FREEBLK=n)"),
before #cmd("UFSD060I"). The next mount finds the mark and says nothing. A read-only mount never
scans and never writes, so a file system that you mount with #cmd("MODE=RO") keeps its
list until it is mounted read/write. The root is mounted read/write at the start, so it is
checked like the others. An empty list is left alone: the first write that needs a block
scans anyway.

The example is the first start of release 1.5.3 on three file systems whose lists a
#cmd("REBUILD") of release 1.5.2 had built. The root is scanned, too, although #cmd("MOUNT LIST") shows
it as #cmd("RO") afterwards:

#screen(raw(read("../ex/ug-ops/mount-scan.txt")))

The next start shows only the #cmd("UFSD060I") and #cmd("UFSD040I") lines. A
#cmd("MOUNT") from the console does the same for the data set it mounts. This is a new
disk from #cmd("UFSFMT"), which had been mounted read only before without a scan:

#screen(raw(read("../ex/ug-ops/mount-scan-rw.txt")))

While the scan runs, UFSD handles no other request, so the first read/write mount of a file system
takes as long as a #cmd("REBUILD") of it (@ug-ops-rebuild) and is the longer the larger the file system is.
If the scan fails, the message is #cmd("UFSD159W") and the file system is mounted all the
same. If the scan itself fails, the list stays empty and nothing is written\; the next request
that needs a block scans again. If only the write of the superblock fails, the list in memory
is complete, but the disk may not carry the mark. Remove the cause and enter
#cmd("F UFSD,REBUILD"). An inode that cannot be read has a consequence for new files and
writes (@ug-ops-rebuild), where a screen shows #cmd("UFSD159W"). The Reference lists
both messages.

#idx("UFSD184E")
#cmd("UFSD184E MOUNT: dsn ALREADY MOUNTED ON path") refuses a data set that is
mounted already, unless both mounts are read-only. The message names
the existing mount, which keeps working. To mount the data set on another path,
unmount the existing one first. #cmd("F UFSD,UNMOUNT") does this only for a path
in upper case. For the #cmd("/tmp") of the example, #cmd("F UFSD,UNMOUNT PATH=/tmp")
is answered with #cmd("UFSD133E UNMOUNT: NO FILESYSTEM MOUNTED ON /TMP"). A mount
with lower case letters in its path comes from the configuration member: change it
there and restart UFSD.

#cmd("/tmp") and
#cmd("/TMP") are two paths, so #cmd("UFSD184E") also catches the upper case form of a path
that the console has made. The example tries to mount a data set a second time
on that form, with #cmd("PATH=/TMP"):

#screen(raw(read("../ex/ug-ops/mount-dup.txt")))

#cmd("UNMOUNT PATH=/path") (or just #cmd("UNMOUNT /path")) writes the
superblock back, closes the data set and frees it. The path is folded to upper
case like the rest of the command, so the command cannot unmount a file system
whose path has lower case letters. The answer is
#cmd("UFSD064I UNMOUNTING dsn FROM path"), and for a read/write file system
#cmd("UFSD131I"). The screen shows a case of its own, in which the member does
not mount #cmd("UFSD.SCRATCH") and the console has mounted it on #cmd("/TMP"):

#screen(raw(read("../ex/ug-ops/unmount.txt")))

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

The table is for the
support of the product. When you report a problem, say that you have it.

=== Rebuilding the Free Lists <ug-ops-rebuild>

#idx("REBUILD")
UFSD keeps a cache of free blocks and free inodes for each file system and
refills it by a scan when it runs empty (#cmd("UFSD070I") and #cmd("UFSD076I")
during a write). #cmd("REBUILD") scans every read/write file system at once and
fills the caches. It skips the file systems that are mounted with
#cmd("MODE(RO)") (#cmd("UFSD072I")). The root is scanned although
#cmd("MOUNT LIST") shows it as #cmd("RO"). Each
file system gets #cmd("UFSD073I REBUILD: SCANNING ...") and then
#cmd("UFSD074I REBUILD: ... DONE, FREEBLK=n FREEINODE=n") or
#cmd("UFSD075E ... FAILED"). Because UFSD does one thing at a time, clients wait
until the scan is over. On a large disk that can take some time, so choose a
quiet moment.

#cmd("REBUILD") also releases files that were removed while a program had
them open, when UFSD ended before they were closed: by an abend,
#cmd("C UFSD") or #cmd("FORCE"). Until then their blocks and inodes count as
used (@ug-recover-auto).

#idx("failed open for writing")
An open for writing of an existing file releases the old blocks of the file. If
UFSD cannot release all of them, the open fails with 52 (IO), the file is empty,
and the remaining blocks stay unused. #cmd("REBUILD") makes them available
again. The scan that UFSD starts by itself when the list of free blocks is used
up finds them, too. The second number of #cmd("FREEBLK=") in #cmd("UFSD018I")
does not count these blocks. It stays lower by their number, also after
#cmd("REBUILD"). This is so from release 1.5.4.

#cmd("REBUILD") does not repair files that were stored wrongly before: files
that already share a block stay damaged (releases before 1.5.2 could cause
that, and releases before 1.5.4 after a failed open for writing or after a
scan over an inode that could not be read\; see @ug-install-from15). What it does guarantee, since release
1.5.3, is the free list. After a scan the list of free blocks of a file system
names only blocks that no file uses. It ends with an entry 0, the end mark: UFSD
reads a 0 as "no chain block follows", never reads the block before it as a chain
block, and scans the inodes again when the list is used up down to the mark.
The list therefore keeps naming only free blocks while it is used up. A list
that a scan of an earlier release built has no end mark. UFSD rebuilds it at
the next read/write mount (@ug-ops-mount), so you do not need to run
#cmd("REBUILD") for that.

#idx("inode that cannot be read")
#idx("no space")
*An inode that cannot be read.* From release 1.5.4, a scan that cannot read an
inode cannot tell which blocks are in use, and it finds no free block on that
file system. #cmd("REBUILD") answers #cmd("UFSD075E ... FAILED RC=52"), and the
scan at a mount #cmd("UFSD159W ... RC=52"). Neither writes the list of free
blocks. The scan that UFSD starts when the list is used up has no message of its
own. #cmd("UFSD063E") names a block that cannot be read, but UFSD gives it only
once for each mounted file system.

As long as the block stays unreadable, no scan of this file system finds a free
block. After a failed #cmd("REBUILD") or a failed scan at the mount, and
otherwise once the list is used up, #cmd("mkdir") and a write that needs a new
block end with 44 (no space). Only blocks that are freed afterwards can be used
again. The disk need not be full: the second number of #cmd("FREEBLK=") in
#cmd("UFSD018I") can still show free blocks. Files whose inodes can be read can
still be read. Remove the cause and enter
#cmd("F UFSD,REBUILD"). To restore a damaged data set from a copy, stop UFSD,
which holds the data set, restore it, start UFSD again and enter
#cmd("F UFSD,REBUILD").

Free inodes are affected, too. From release 1.5.4, a scan for free inodes ends
at the first block of the inode list that it cannot read, and UFSD takes only
the free inodes in front of it. When these are used, no new file or directory
can be created: #cmd("ufs_mkdir") and the creation of a file end with 48 (no free
inode), even if #cmd("FREEINODE=") still shows free ones.

The example is a test disk on which one block of the inode list cannot be read.
#cmd("REBUILD") fails for this file system, and the line of #cmd("STATS") that
follows shows no free block in the cache, although the second number counts 14:

#screen(raw(read("../ex/ug-ops/rebuild-unreadable.txt")))

This is the mount of a second disk with the same damage, on a list without the
end mark. #cmd("UFSD126W") has nothing to do with it: the mount point of the
example does not exist.

#screen(raw(read("../ex/ug-ops/mount-unreadable.txt")))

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
