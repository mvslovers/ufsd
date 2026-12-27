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
is a system with six file systems. Its banner reads 2.0.0-RC1, because the
screen comes from a build of the source tree before release 2.0.0:

#screen(raw(read("../ex/ug-ops/start.txt")))

The messages come in the order of the table. The ones in the table that do
not appear above appear only in some cases.

The root of the example was formatted with #cmd("OWNER") and #cmd("GROUP") (@ug-config-idsetup),
so it holds #cmd("/etc/passwd") and #cmd("/etc/group"), and #cmd("UFSD176I") says what UFSD
read from them.

The three home disks of the example were formatted without a #cmd("UID"), so
the owner of their root directory is the number 0, and their mounts name a
user ID in #cmd("OWNER()"). UFSD does not compare a number with a name, so
there is no #cmd("UFSD125W") for them. The message is for the case of two names
or two numbers that differ (@ug-config-access).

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
    [#cmd("UFSD125W")], [Only for a mount with #cmd("OWNER()"): the owner of the
      root directory of the disk and the one that the statement names are both
      numbers or both names, and they differ.],
    [#cmd("UFSD040I")], [How many file systems are mounted.],
    [#cmd("UFSD177W"), #cmd("UFSD178W")], [Only when something is wrong with
      #cmd("/etc/passwd") or #cmd("/etc/group"): a file that is not there, a
      line that UFSD skipped (@ug-config-idfiles).],
    [#cmd("UFSD176I")], [What UFSD read from the two files.],
    [#cmd("UFSD179E")], [Only after a failure: no storage for the table of the
      files. The start ends.],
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
before it goes on (@ug-recover-auto). If that earlier server still runs, or is
still stopping, the new one refuses to start with #cmd("UFSD002E")
(@ug-recover-guard).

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
#cmd("UFSD169I"). A program could still enter the routine until that moment.
So, when the clients have left in time, UFSD lets 0.2 seconds pass and looks
once more. On the console a stop shows as:

#screen(raw(read("../ex/ug-ops/stop.txt")))

When nothing failed, the line #cmd("UFSD131I") appears once for each file system
that is written back.
The stop also writes what the buffers hold, and only then marks the disk clean,
if it was clean at the mount and nothing failed since then
(@ug-disks-f2-clean). A stop is therefore a proper end for a disk, with or
without an unmount before it.

#idx("UFSD182W")
From release 2.0.0, a disk can get #cmd("UFSD182W") in the place of
#cmd("UFSD131I"):

#block(inset: (left: 1em))[#cmd("UFSD182W dsn: NOT MARKED CLEAN AFTER AN I/O OR STORAGE ERROR, RUN UFSFSCK")]

That is a disk on which a read or a write failed, or on which a request got no
storage for a work buffer, at any time since the mount, or a disk with a removed
file that was still open and that the stop could not free. UFSD has written what
it held, but the disk stays not clean. Check it
with #cmd("UFSFSCK") before the next start (@ug-recover-f2-io).

If one of these writes fails, there is
#cmd("UFSD130W SUPERBLOCK WRITEBACK FAILED FOR DSN=...") in the place of
#cmd("UFSD131I"). The text names the superblock, but the failed write can also
be that of a group block, of the group summaries or of a block that the block
buffer held. From release 2.0.0, UFSD does not mark such a disk clean. Treat it
as a damaged file system, and check it with #cmd("UFSFSCK") before the next
start (@ug-recover-f2).

After #cmd("UFSD130W"), UFSD tries once more to write what the buffers still
hold, the group blocks first. When a block of the block buffers cannot be
written, or the block buffers are not written because the group blocks cannot
be, this follows:

#block(inset: (left: 1em))[#cmd("UFSD163W BLOCK BUFFER WRITEBACK FAILED FOR DSN=...")]

When it fails for the group buffers, or a group block was dropped unwritten
earlier, this follows:

#block(inset: (left: 1em))[#cmd("UFSD165W GROUP CACHE WRITEBACK FAILED FOR DSN=...")]

A clean stop frees all common storage. It cannot do so if clients were still
at work when the time of about 10 seconds ran out, or if a client is still in
the SVC routine at the look after #cmd("UFSD169I"). UFSD then says
#cmd("UFSD098W"):

#block(inset: (left: 1em))[#cmd("UFSD098W n CLIENT(S) STILL IN FLIGHT -- CSA RETAINED, RECLAIMED AT NEXT START")]

It then keeps the storage and ends with #cmd("UFSD099I"). The next start frees
the storage. The stop also waits for an answer
that is still on its way to a client that has been cancelled, detached or
abended meanwhile, and ends the same way if it does not arrive in that time.

Stop the programs that use UFSD, such as HTTPD or FTPD, before you stop
UFSD. A request that UFSD has not answered when it stops is not completed.

#idx("stop", "start during a stop")
Wait for #cmd("UFSD099I") before you start UFSD or #cmd("UFSDCLNP") again. A
start that is entered while the stop is running, before #cmd("UFSD095I"), is
refused with #cmd("UFSD189W") (@ug-recover-guard).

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
    [#cmd("REBUILD")], [Skips every file system and says so. It changes nothing
      (@ug-ops-rebuild).],
    [#cmd("REFRESH")], [Reads #cmd("/etc/passwd") and #cmd("/etc/group") again
      (@ug-ops-refresh).],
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

Each of #cmd("FREEBLK") and #cmd("FREEINODE") has two numbers. The first is
always 0: UFSD keeps no cache of free blocks or free inodes. The second is the
number of free blocks, or of free inodes, that the superblock of the file
system counts (@ug-disks-f2). Read the free space from the second number. In
the example the file system on #cmd("/tmp") has 1208 free blocks and 2045 free
inodes. Free fragments, the parts of a block, are not counted. The numbers do
not change while the disk is mounted read only. The disk of
@ug-disks-f2-mount, which is mounted read only, shows this:

#screen(raw(read("../ex/ug-ops/stats-f2.txt")))

On a disk that is mounted read/write they follow every write. The disk of
@ug-libufs-f2-write after the run of its program, with 951 blocks and 2037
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

Every line ends with #cmd("FORMAT=2"): UFSD mounts file systems of format 2
only (@ug-disks-f2-mount has a list).

To mount a file system while UFSD runs, give the data set and the path:

#screen(```
F UFSD,MOUNT DSN=PROJECT.DATA,PATH=/proj,MODE=RW
F UFSD,MOUNT DSN=HERC01.UFSHOME,PATH=/u/herc01,MODE=RW,OWNER=HERC01
```)

The answer is #cmd("UFSD060I MOUNTED ... ON ... (RW)"). The console folds the
commands to upper case before UFSD reads them, so the answers name the paths
as #cmd("/PROJ") and #cmd("/U/HERC01"), not as typed. Neither directory is on
the root disk of the system of the example, so each mount gives the warning
#cmd("UFSD126W") first (the fourth rule below). The disk of the second mount
has a root directory that belongs to the number 0, and the mount names
#cmd("HERC01"). A number is not compared with a name, so the mount gets no
#cmd("UFSD125W") (@ug-config-access):

#screen(raw(read("../ex/ug-ops/mount-case.txt")))

#cmd("MOUNT LIST") shows the two mounts with the upper case paths, next to the
mounts of the configuration member, which keep their case:

#screen(raw(read("../ex/ug-ops/mount-list-case.txt")))

Five rules apply:

- The path must be absolute (#cmd("UFSD065E")), and nothing may be mounted
  on it already (#cmd("UFSD067E")).
- The path is folded to upper case, because the console does that to the
  whole command. A mount point such as #cmd("/u/herc01") made from the
  console is therefore #cmd("/U/HERC01"). Use the configuration member for
  paths with lower case letters. An #cmd("UNMOUNT") folds its path in the
  same way (see the end of this section).
- The mode is read/write only if the value begins with #cmd("RW"). Anything
  else is read only. A file system is mounted read/write when it can be
  written, and read only, with #cmd("UFSD164I"), when it cannot (see below).
- The console command does not create the directory of the mount point. If
  the directory is not there, the mount is made all the same, with the warning
  #cmd("UFSD126W MOUNT POINT path NOT FOUND ON PARENT DISK"). A mount made from
  the member creates the directory (@ug-config-points). If UFSD cannot read a
  directory on the way, the warning ends with #cmd("CANNOT BE READ ON PARENT DISK").
- A data set that is written is mounted once. If it is mounted already, and
  that mount or the new one is read/write, the command ends with
  #cmd("UFSD184E") (see below).

A file system that is asked for read/write is mounted read/write and
answered with the mode #cmd("RW") in #cmd("UFSD060I") (@ug-disks-f2-mount has
the example). If the disk cannot be written, for instance because its groups have cluster maps, UFSD mounts it read
only and says so first with #cmd("UFSD164I"). A damaged superblock can be the
reason too (@ug-disks-f2-mount has them all). The example is the command
#cmd("F UFSD,MOUNT DSN=IBMUSER.UFS1.IMAGE,PATH=/F2A,MODE=RW") on a disk of
format 2 that #cmd("makefs") wrote:

#screen(raw(read("../ex/ug-ops/mount-f2.txt")))

The directory #cmd("/F2A") was not on the root disk, so #cmd("UFSD126W")
comes after #cmd("UFSD164I").

A mount made this way is not saved. It is gone when UFSD stops. To keep it,
add it to the member.

#idx("data set", "shorter than the file system")
#idx("damaged disk", "data set too short")
#idx("UFSD186E")
#idx("UFSD187W")
#idx("UFSD188E")
*A data set that is too short.* The mount reads the last
block of the file system before it writes anything. The read fails when the data
set is shorter than the file system, for example after a copy into a data set that
is too small. A mount with #cmd("MODE=RW") then ends with these two messages,
and nothing is mounted:

#screen(```
UFSD063E I/O ERROR ON DSN=dsn BLOCK=n (READ)
UFSD186E MOUNT: dsn NOT MOUNTED, LAST BLOCK n CANNOT BE READ
```)

To save what is on such a disk:

+ Mount it read only: give the command again with #cmd("MODE=RO"). UFSD mounts
  the disk and warns with #cmd("UFSD187W MOUNT: dsn LAST BLOCK n CANNOT BE READ").
+ Copy the files that you need off the disk. A copy that needs a block behind
  the end of the data set ends with an error. A listing can show a file with the
  size 0 when its inode lies behind the end.
+ Unmount the disk. Restore the data set from a copy. When the data set was made
  too small, allocate one that holds the whole file system and
  copy or load the disk again.

A #cmd("MOUNT") statement of the member gets the same messages. After
#cmd("UFSD186E") comes #cmd("UFSD123W"), and UFSD starts without that file
system. The root is mounted with #cmd("UFSD187W") so that UFSD can start. UFSD
writes to the root at the start as always, so restore it soon. With
#cmd("UFSD188E") UFSD had no storage to read the block, and the disk is not
mounted: give the step of UFSD a larger #cmd("REGION") (@ug-config-proc).

A data set that holds a file system of format 1 is refused (@ug-ops-f1).

#idx("UFSD184E")
#idx("data set", "mounted twice")
#idx("catalog alias")
A second mount of a data set under another path is refused when one of the
two mounts is read/write. In the example the data set of #cmd("/tmp") is asked
for again, on the upper case form of its path:

#screen(```
F UFSD,MOUNT DSN=UFSD.SCRATCH,PATH=/tmp,MODE=RW
```)

#screen(raw(read("../ex/ug-ops/mount-dup.txt")))

The message names the data set and the path on which it is mounted. That mount
goes on. A #cmd("MOUNT") statement of the member is refused in the same way:
#cmd("UFSD123W") follows the #cmd("UFSD184E"), and UFSD starts without that
mount.

To have the data set at another path or with another mode, unmount it first.
The console cannot unmount every mount. The root cannot be unmounted
(#cmd("UFSD132E")). Nor can the console unmount a mount that the member made
with lower case letters in its path, such as #cmd("/tmp") here
(#cmd("UFSD133E"), see the end of this section). In these two cases change the
member and start UFSD again.

Two read-only mounts of one data set are allowed. The root counts as
read/write, although #cmd("MOUNT LIST") shows it as #cmd("RO"), unless UFSD said
#cmd("UFSD164I") for it. A catalog alias counts as the same data set. An alias
that asks for read/write on a data set that is mounted read only leaves the
data set allocated with #cmd("DISP=OLD") after the refusal. Other jobs then
wait for it until the read-only mount is unmounted or UFSD stops.

#cmd("UNMOUNT PATH=/path") (or just #cmd("UNMOUNT /path")) writes the
superblock back, closes the data set and frees it. The answer is
#cmd("UFSD064I UNMOUNTING dsn FROM path"), and for a read/write file system
#cmd("UFSD131I"):

#screen(raw(read("../ex/ug-ops/unmount.txt")))

Before the #cmd("UFSD131I") UFSD has written what the buffers hold, and last
the mark that says the disk is clean, if the disk was clean at the mount
(@ug-disks-f2-clean). When one of these writes fails, there is
#cmd("UFSD130W") in the place of #cmd("UFSD131I") (@ug-ops-stop). The data set
is closed and freed all the same, but the disk is not marked clean: check it
with #cmd("UFSFSCK") before you mount it again (@ug-recover-f2).
From release 2.0.0 there is #cmd("UFSD182W") in the place of #cmd("UFSD131I")
when a read or a write of the disk had failed, or a request had got no storage
for a work buffer, since the mount, or when a removed file that was still open
could not be freed. A removed file that is open on the unmounted file system is
freed by the unmount. Check a disk with #cmd("UFSD182W") in the same way
(@ug-recover-f2-io).
The example is the disk of @ug-disks-report:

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
gets #cmd("UFSD133E").

#idx("UNMOUNT", "file system in use")
Unmount a file system only when no client uses it: UFSD does not check, and does
not refuse the command. #cmd("F UFSD,SESSIONS") (@ug-ops-stats) shows how many
files each client has open, but not on which file system. From release 2.0.0 a
client that was still using the file system sees this:

- A read or a write on a file that it holds open there fails with 52
  (#cmd("UFSD_RC_IO")). A #cmd("ufs_flock") that waits for such a file returns
  52 as well. Closing the file works.
- If its current directory was there, a relative path fails with 28
  (#cmd("UFSD_RC_NOFILE")) until it changes to another directory with an
  absolute path.
- A new #cmd("MOUNT"), also of the same data set, does not bring the open file
  back. The client has to open it again.
- Clients of the other file systems notice nothing.

#note[In releases before 2.0.0, the release candidate 2.0.0-rc1 included, an
open file or a current directory can point to another file system after an
#cmd("UNMOUNT"). This happens to those on the removed file system itself and to
those on file systems that were mounted after it. A write can land in the other
file system and report success. In these releases, unmount only when no client
uses UFSD.]

=== A Disk of Format 1 Is Refused <ug-ops-f1>

#idx("format 1", "refused")
#idx("UFSD041E")
UFSD 2.0.0 mounts file systems of format 2 only. A data set that holds a file
system of format 1 is refused, whatever mode the command asks for. The example
gives the console commands for such a data set, once read only and once
read/write:

#screen(```
F UFSD,MOUNT DSN=IBMUSER.DOC.F1,PATH=/F1,MODE=RO
F UFSD,MOUNT DSN=IBMUSER.DOC.F1,PATH=/F1,MODE=RW
```)

The answer to each is #cmd("UFSD041E"). It names the DD name that UFSD gave
the data set, not the data set:

#screen(raw(read("../ex/ug-ops/mount-f1.txt")))

Nothing is mounted, and #cmd("MOUNT LIST") is as it was. UFSD looked at the boot
block and at one word of the data set to find out what it is, and wrote
nothing to it. The message names UFSMIGR, the program that converts a disk of
format 1 to format 2 (@ug-disks-migr). A #cmd("MOUNT")
statement of the member that names such a data set gets the same message and
then #cmd("UFSD123W"), and the start goes on without it. A #cmd("ROOT") that
is of format 1 ends the start (@ug-config-f1).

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

=== The REBUILD Command <ug-ops-rebuild>

#idx("REBUILD")
#cmd("F UFSD,REBUILD") scans nothing and changes nothing on a disk. UFSD keeps
no list of free blocks and no cache of free blocks or inodes for a file system
of format 2, so there is nothing to rebuild. The command stays for the operator
who knows it. For each file system it answers #cmd("UFSD072I") and goes on with
the next one:

- #cmd("UFSD072I REBUILD: SKIPPING ddname (READ-ONLY)") for a file system
  that is mounted read only, and
- #cmd("UFSD072I REBUILD: SKIPPING ddname (FORMAT 2)") for the others.

With no file system mounted the answer is
#cmd("UFSD071W REBUILD: NO DISKS MOUNTED"). The names #cmd("UFD00001") and so on
are the DD names that UFSD gave the data sets when it allocated them. The
number counts up with each mount, also after an unmount, so it does not tell the
place of the file system in the table. In the example the first disk is the
root, the second one is #cmd("/www") that is mounted with #cmd("MODE(RO)"), and
the others are mounted read/write. #cmd("MOUNT LIST") shows the root as #cmd("RO"),
but UFSD does not count it as read only, so the root gets
#cmd("(FORMAT 2)") (a root that got #cmd("UFSD164I") is read only and gets
#cmd("(READ-ONLY)")):

#screen(raw(read("../ex/ug-ops/rebuild.txt")))

A disk is checked, and repaired, with #cmd("UFSFSCK") (@ug-recover-f2).

=== Reading the Identity Files Again <ug-ops-refresh>

#idx("REFRESH")
UFSD reads #cmd("/etc/passwd") and #cmd("/etc/group") when it starts. After somebody has
changed them (@ug-config-idedit), tell it with #cmd("F UFSD,REFRESH"):

#screen(raw(read("../ex/ug-config/id-refresh.txt")))

The first line says what UFSD found in the files, the second one that the new table
is in use. A file that is missing or a line that UFSD skips gets
#cmd("UFSD177W") and #cmd("UFSD178W") before the first line
(@ug-config-idfiles). UFSD builds the new table beside the old one and replaces
the old one when the new one is complete. If it has no storage for it, it says
#cmd("UFSD179E"), and the old table stays in use, and there is no
#cmd("IDENTITY REFRESHED").

A session that is open keeps the identity it has. The next session that is
opened gets the new one, so a program has to end, and start again, to see a
change of its user. If both files are gone, the table is empty, and every program
that is not authorized is #cmd("nobody").

If UFSD cannot read one of the two files, the table in use stays. There is
#cmd("UFSD177W") with #cmd("CANNOT BE READ"), then
#cmd("UFSD185W IDENTITY NOT REFRESHED, THE TABLE IN USE IS KEPT"), and no
#cmd("IDENTITY REFRESHED"). A right that you took away in the files stays in
force until a #cmd("REFRESH") succeeds. Remove the cause and give the command
again.

== Things to Know <ug-ops-know>

- UFSD handles one request at a time. A slow disk delays all clients.
- A client that ends while its call waits for UFSD's answer leaves nothing
  behind: a cancelled batch job or TSO command, a task that is detached, or a
  program that abends there. The request block, the transfer buffer and the
  count of requests in flight come back, so #cmd("STATS") shows the same free
  request blocks and buffers as before (@ug-ops-stats). What belongs to a
  request that UFSD is still working on comes back when UFSD has finished it. A
  request that UFSD has not
  started is not carried out, and a lock the client waited for is not given to
  it. A request that UFSD was already carrying out is completed, although nobody
  receives the answer.
- UFSD writes the superblock of a read/write file system back at the stop
  and at an unmount. Use #cmd("P UFSD") to stop it, and cancel it only when
  it does not react (@ug-recover).
- The console messages are plain WTO messages with no routing code of their
  own, and the text of one is at most about 124 characters.
