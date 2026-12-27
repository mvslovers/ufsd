#import "../bookmaster/bookmaster.typ": *

= Operator Commands <ref-cmd>

#idx("commands", "operator")
#idx("MODIFY")
This chapter describes every command that UFSD (ufsd) accepts while it runs.
The commands are given with the MODIFY console command, #cmd("F UFSD,command"),
and UFSD answers with console messages. The stop command #cmd("P UFSD") is also
treated as a command (@ref-cmd-shutdown). How to use the commands is the
subject of the _UFSD User's Guide_.

== How a Command Is Read <ref-cmd-read>

UFSD takes the text after the comma of the MODIFY command, cuts it at 63
characters, folds it to upper case and removes trailing blanks. The command is
then compared with the list below. The comparison is exact: #cmd("STATS"),
#cmd("SESSIONS"), #cmd("HELP"), #cmd("SHUTDOWN"), #cmd("REBUILD") and #cmd("REFRESH") must be
the whole text; #cmd("SESSIONS "), #cmd("MOUNT "), #cmd("UNMOUNT ") and
#cmd("TRACE ") must be followed by an operand. Anything else gets
#cmd("UFSD021E UNKNOWN COMMAND: text") followed by the list of commands
(#cmd("UFSD020I COMMANDS: ...")). That includes a #cmd("MOUNT"), #cmd("UNMOUNT")
or #cmd("TRACE") without an operand: the blank that the command word needs is
removed with the trailing blanks, so UFSD does not recognise it, and the text
after #cmd("UNKNOWN COMMAND:") is that bare word.

Because of the folding, the operands are upper case. A path that you give in
a mount command is upper case too (@ref-cmd-mount): #cmd("PATH=/u/herc01") makes
the mount point #cmd("/U/HERC01"). The paths of the configuration member keep
their case. A file system with a lower case mount point in the member cannot
be unmounted by a command (@ref-cmd-umount).

All answers are console messages of the kind #cmd("UFSDnnnx"), listed in
@apx-messages. They are plain WTO messages without a routing code of their own.

#tab(caption: [The commands of UFSD])[
  #table(columns: (3.3in, 1fr),
    [Command], [Purpose],
    [#cmd("STATS")], [Counters, pools, mounted file systems (@ref-cmd-stats).],
    [#cmd("SESSIONS")], [The active sessions (@ref-cmd-sessions).],
    [#cmd("SESSIONS PRUNE")], [Releases sessions whose address space or job has ended (@ref-cmd-sessions).],
    [#cmd("MOUNT LIST")], [The mounted file systems (@ref-cmd-mount).],
    [#cmd("MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]")], [Mounts a file system.],
    [#cmd("UNMOUNT PATH=/path")], [Unmounts a file system (@ref-cmd-umount).],
    [#cmd("TRACE ON"), #cmd("TRACE OFF"), #cmd("TRACE DUMP")], [The request trace (@ref-cmd-trace).],
    [#cmd("REBUILD")], [Skips every file system and says so. It rebuilds nothing (@ref-cmd-rebuild).],
    [#cmd("REFRESH")], [Reads #cmd("/etc/passwd") and #cmd("/etc/group") again (@ref-cmd-refresh).],
    [#cmd("HELP")], [Lists the commands (@ref-cmd-help).],
    [#cmd("SHUTDOWN")], [Stops UFSD (@ref-cmd-shutdown).],
  )
]

== STATS <ref-cmd-stats>

#idx("STATS")
*Syntax:* #cmd("F UFSD,STATS")

The answer is nine or more lines, in this order:

#screen(```
UFSD010I STATUS: status
UFSD011I CSA FREE REQS:  free/total
UFSD012I CSA FREE BUFS:  free/total
UFSD013I TRACE ENTRIES:  n
UFSD014I REQUESTS SERVED: n
UFSD015I ERRORS:          n
UFSD017I POSTS SAVED:     n
UFSD016I IN FLIGHT:       n
UFSD018I MOUNT path DSN=dsn mode FREEBLK=a/b FREEINODE=a/b
```)

Mind the order: #cmd("UFSD017I") comes before #cmd("UFSD016I"). The lines
#cmd("UFSD011I") to #cmd("UFSD016I") are not printed if UFSD has no anchor
(this does not happen in a running server). There is one #cmd("UFSD018I") line
for each mounted file system.

#tab(caption: [The lines of STATS])[
  #table(columns: (1.2in, 1fr),
    [Line], [Value],
    [#cmd("UFSD010I")], [#cmd("ACTIVE") while UFSD accepts requests, #cmd("INACTIVE") after a stop was asked for.],
    [#cmd("UFSD011I")], [Free request blocks and all request blocks (32 in release 2.0.0). Equal when no request is under way.],
    [#cmd("UFSD012I")], [Free 4096-byte data buffers and all of them (16).],
    [#cmd("UFSD013I")], [The number of entries of the trace table (256).],
    [#cmd("UFSD014I")], [Requests handled since the start, not counting those that ended in a hard error; #cmd("UFSD015I") counts these.],
    [#cmd("UFSD015I")], [Requests that ended in a hard error: input/output error, no space, no inodes, a damaged request block, an unknown function code, an invalid session or argument. A missing file, an existing name and a refused write are normal answers and are not counted.],
    [#cmd("UFSD017I")], [Requests that were put on a queue that was not empty, so that the server did not have to be posted. A measure of how busy the server is.],
    [#cmd("UFSD016I")], [Requests inside the SVC routine at this moment.],
    [#cmd("UFSD018I")], [One file system. The path is padded to 12 characters and the data set name to 20; a longer name is not cut, so the columns after it move. The mode is #cmd("RO"), #cmd("RW"), or #cmd("RW(owner)") when the mount has an owner.
      #cmd("a") is always #cmd("0") (see below), and #cmd("b") is the free blocks and the free inodes of the superblock.],
  )
]

*FREEBLK and FREEINODE.* Each shows two numbers, #cmd("a/b"). The first,
#cmd("a"), is always 0: UFSD keeps no list of free blocks or inodes in memory.
The second, #cmd("b"), is what the superblock of the disk counts: the free
whole blocks (free fragments are not counted) and the free inodes of the whole
file system. UFSD changes them with every write to a disk that is mounted
read/write, and they stay as the disk had them on a disk that is mounted read
only.

== SESSIONS <ref-cmd-sessions>

#idx("SESSIONS")
*Syntax:* #cmd("F UFSD,SESSIONS") or #cmd("F UFSD,SESSIONS PRUNE")

#cmd("SESSIONS") lists the sessions that are open:

#screen(```
UFSD050I ACTIVE SESSIONS: n
UFSD051I   #n TOKEN=hhhhhhhh ASID=hhhh OWNER=owner    GROUP=group    FDS=n/64
```)

There is one #cmd("UFSD051I") line for each session. #cmd("#n") is the
number of the slot (counting from 1), the token identifies the session, and
#cmd("ASID") is the address space of the client, in hexadecimal. Owner and
group are the names that the client gave when it opened the session, padded
or cut to 8 characters, or #cmd("(none)"). #cmd("FDS") is the number of open
files and the most a session may have. Without a session table, the answer is
#cmd("UFSD050I ACTIVE SESSIONS: 0").

#idx("session", "token")
#idx("token")
The token has eight hexadecimal digits. The first four are the number of the
slot. The last four are a serial that goes up by one with every session that
UFSD opens, and goes on with 0000 after FFFF. At every start, UFSD takes the
first value of the serial from the clock. A token from before the start is
therefore unlikely to come again, though it is not impossible. Release 1.5.3
handed out the same tokens in the same order after every start.

#cmd("SESSIONS PRUNE") releases every session whose address space no longer
exists, or, from release 2.0.0, whose job or step no longer runs in it. It answers with a
#cmd("UFSD052I") line for each session it releases, and then with
#cmd("UFSD053I SESSIONS PRUNE: n STALE SESSION(S) RELEASED"). Any other operand
gets #cmd("UFSD021E SESSIONS: SYNTAX: ...").

UFSD judges the owner of a session by what it read when the session was
opened, and reads again at each #cmd("SESSIONS PRUNE"):

#tab(caption: [When a session is released])[
  #table(columns: (2.2in, 1fr),
    [The client], [Released when],
    [A job in an initiator], [The address space is gone, another address space
      has its ASID, no job runs in the initiator, another job runs in it, or
      another step runs in it (the step name differs).],
    [A started task, a TSO user], [The address space is gone, or another
      address space has its ASID.],
  )
]

A session of a job that still runs in its step is not released. A batch job
runs in the address space of its initiator, and the initiator keeps that
address space when the job ends, so the address space alone cannot show the end
of the job. A job of the same name that is submitted again into the same
initiator has the same job name and step name as the job before it. #cmd("SESSIONS PRUNE") cannot tell the two
apart. The open of a session can: it reads the JES job id of the client, and
an address space runs one job at a time. When a session is opened from an
address space, UFSD releases the sessions that were opened from that address
space under another job id. It answers with #cmd("UFSD052I") for each, and not
with #cmd("UFSD053I"). So the sessions of a job that ended come free at the
next #cmd("SESSIONS PRUNE") or at the next session open from that initiator,
not at the moment the job ends.

From release 2.0.0 UFSD also looks at the owners of the sessions when a lock of
#cmd("ufs_flock") conflicts, and every 5 seconds while a call waits for a lock
(@ref-lib-flock). It releases the session of a job that has ended as
#cmd("SESSIONS PRUNE") does, with #cmd("UFSD052I"), so that a lock that the job held
does not keep another job waiting.

The files that a released session had open are closed, and their locks end. The last
close of a file without a name frees its blocks (@ref-lib-remove).

== MOUNT and MOUNT LIST <ref-cmd-mount>

#idx("MOUNT")
*Syntax:*

#screen(```
F UFSD,MOUNT LIST
F UFSD,MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]
```)

#cmd("MOUNT LIST") answers with one header and one line for each file system:

#screen(```
UFSD068I n FILESYSTEM(S) MOUNTED:
UFSD069I   path          DSN=dsn                                           RW OWNER=owner FORMAT=2
```)

The path is padded to 12 characters (it reads #cmd("(none)") if empty) and the
data set name to 44. The mode is #cmd("RW") or #cmd("RO"), and #cmd("OWNER=")
appears only if the mount has an owner. Release 2.0.0 and later: #cmd("FORMAT=2")
ends every line, because every file system that UFSD mounts is of format 2 (the section "Disks of Format 2" of the _UFSD User's Guide_).

#cmd("MOUNT DSN=...") mounts a data set while UFSD runs. When
the data set does not hold the whole file system, a mount with
#cmd("MODE=RW") is refused with #cmd("UFSD186E"), and a read only mount is made
with the warning #cmd("UFSD187W") (@ref-cfg-mount-size).

#tab(caption: [The operands of MOUNT])[
  #table(columns: (1in, 1fr),
    [Operand], [Meaning],
    [#cmd("DSN=dsn")], [Required. The data set name, up to 44 characters. It ends at the next comma.],
    [#cmd("PATH=/path")], [Required. The mount point, up to 127 characters. It ends at the next comma. It must begin with a slash.],
    [#cmd("MODE=RW")], [Optional. The mount is read/write only if the value begins with #cmd("RW"). Any other value, and no #cmd("MODE=") at all, mounts it read only. A file system is mounted read/write if UFSD can write it, and read only, with #cmd("UFSD164I"), if it cannot (release 2.0.0 and later, @ref-cfg-mount-start).],
    [#cmd("OWNER=user")], [Optional. The user ID that may write, up to 8 characters.],
  )
]

The operands are found by their names anywhere in the text, and each ends
at a comma. Write the command without blanks around the commas. The path is
upper case (@ref-cmd-read). UFSD does not create the directory of the mount
point in this command; the mount point of a configuration member is created
at the start, if it is missing (@ref-cfg-mount). The mount is not saved:
it is gone when UFSD stops.

#idx("data set", "mounted twice")
#idx("catalog alias")
*A data set that is written is mounted once.* The command is refused with
#cmd("UFSD184E MOUNT: dsn ALREADY MOUNTED ON path") when the data set is
mounted already and that mount is read/write, or the new one is asked for with
#cmd("MODE=RW"). The mount that is there goes on. Two read-only mounts of one
data set are allowed. The root counts as read/write, although #cmd("MOUNT LIST") shows it as #cmd("RO"),
unless UFSD said #cmd("UFSD164I") for it. A catalog alias counts as the same
data set as the one it stands for. An alias that asks for read/write on a data
set that is mounted read only is refused only after UFSD has allocated the data
set with #cmd("DISP=OLD"). Other jobs then wait for it until the read-only
mount is unmounted or UFSD stops.

*Answers.* On success, #cmd("UFSD060I MOUNTED dsn ON path (mode)"), with
#cmd(", OWNER=owner") if an owner was given. Release 2.0.0 and later: for a file
system asked for with #cmd("MODE=RW") that UFSD cannot write,
#cmd("UFSD164I dsn: FORMAT 2 DISK MOUNTED READ-ONLY") comes first, and the mode
in #cmd("UFSD060I") is #cmd("RO"). When there is no storage for the disk
buffers, #cmd("UFSD183W") comes before #cmd("UFSD164I"). If the mount point
does not exist
in the file system above it, #cmd("UFSD126W MOUNT POINT path NOT FOUND ON PARENT DISK") comes first, and the mount is made all the same. If a directory on the way cannot be read, the text is #cmd("UFSD126W MOUNT POINT path CANNOT BE READ ON PARENT DISK"). The causes of failure are the
messages #cmd("UFSD021E") (the syntax, #cmd("PATH= NOT FOUND"),
#cmd("DSN= NOT FOUND")), #cmd("UFSD065E"), #cmd("UFSD067E"),
#cmd("UFSD061E MOUNT: DISK TABLE FULL"), #cmd("UFSD120E"), #cmd("UFSD042E"),
#cmd("UFSD041E"), #cmd("UFSD043E"), #cmd("UFSD044E"), #cmd("UFSD049E"),
#cmd("UFSD124E") and #cmd("UFSD184E"). UFSD recognises #cmd("MOUNT LIST") only with exactly one
blank between the words; with two blanks the text is read as a mount and ends
in #cmd("UFSD021E MOUNT: DSN= NOT FOUND"). A mount whose #cmd("OWNER()") and whose owner stored in the
root directory of the disk are both names or both numbers, and differ, is mounted with the warning
#cmd("UFSD125W").
@apx-messages explains each of them.

*A disk of format 1 is not mounted.* Release 2.0.0 and later mounts disks of
format 2 only. A data set whose block 0 is the boot block of format 1 is
refused with #cmd("UFSD041E ddname: FORMAT 1 DISK, CONVERT IT WITH UFSMIGR").
Nothing else is issued, nothing is mounted, #cmd("MOUNT LIST") does not show the
disk, and the data set is not written. The same message comes for a
#cmd("MOUNT") statement of the member (followed by #cmd("UFSD123W")) and for
the #cmd("ROOT") (followed by #cmd("UFSD061E"), @ref-stc-start). The row of
#cmd("UFSD041E") in @apx-messages-init has the rest.

== UNMOUNT <ref-cmd-umount>

#idx("UNMOUNT")
*Syntax:* #cmd("F UFSD,UNMOUNT PATH=/path") or #cmd("F UFSD,UNMOUNT /path")

UFSD reads everything after the command word as the path, to a length of 127
characters. It looks for #cmd("PATH=") in the text; if it is there, the path
begins after it. Otherwise the whole text is the path. The path is upper case
(@ref-cmd-read). It is compared with the mount point of each file system
character for character, so #cmd("F UFSD,UNMOUNT PATH=/proj") is the path
#cmd("/PROJ"), and it does not find a file system that the configuration member
mounted on #cmd("/proj"). The answer for such a path is
#cmd("UFSD133E UNMOUNT: NO FILESYSTEM MOUNTED ON /PROJ"). The section "Mounting
and Unmounting" of the _UFSD User's Guide_ has the example.

The file system is unmounted in these steps: #cmd("UFSD064I UNMOUNTING dsn FROM path"), a file system that is not read only is closed (#cmd("UFSD131I")\;
#cmd("UFSD182W") when something failed since the mount; or #cmd("UFSD130W")
when a write of the close failed), in release 2.0.0 and later
what the group buffers and the block buffers still hold for the file system is
written, the group blocks first (#cmd("UFSD163W") or #cmd("UFSD165W") if that
fails\; when the group blocks cannot be written, the block buffers are not
written either, and #cmd("UFSD163W") says so), and the data set
is freed. The close of a file system of format 2 writes what UFSD still holds
of the groups, the summaries, the superblock and the block buffers. Only when
every one of these writes went through does UFSD write the mark that says the
disk is clean, with a write of its own, and only for a disk that was clean at
the mount and had no failed read or write, and no request without storage for a
work buffer, since then. Before the close, a removed file that is still open is
freed\; if that fails, the disk is not marked clean either. After #cmd("UFSD130W") or #cmd("UFSD182W") the disk is
not marked clean, and the data set is freed all the same. Check it with #cmd("UFSFSCK") (@ref-fsck) before you
mount it again. The root
cannot be unmounted (#cmd("UFSD132E")); a path with nothing mounted on it gets
#cmd("UFSD133E"), and #cmd("PATH=") with nothing after it gets
#cmd("UFSD021E UNMOUNT: PATH IS EMPTY").

#idx("UNMOUNT", "file system in use")
UFSD does not check whether a client uses the file system, and does not refuse
the command. Unmount only when no client uses it. When a client does, release
2.0.0 and later behave as follows:

- Clients of the file systems that stay mounted are not affected.
- On the unmounted file system, a read, a write, a truncation, a directory read
  and a #cmd("FLOCK") on an open handle end with #cmd("UFSD_RC_IO") (52), and so
  does a #cmd("FLOCK") that was waiting. Closing the handle works.
- A session whose current directory was on it gets #cmd("UFSD_RC_NOFILE") (28)
  for relative paths until a #cmd("ufs_chgdir") with an absolute path. Absolute
  paths work.
- A later #cmd("MOUNT"), also of the same data set, does not bring an old handle
  back.

What this means for each #cmd("libufs") function is in @ref-lib-unmount. In
releases before 2.0.0, the release candidate 2.0.0-rc1 included, an open handle
or a current directory could point to another file system afterwards. This
applied to those on the removed file system itself and to those on file systems
that were mounted after it: a read returned data of the other file system, and a
write could land in it and report success.

== TRACE <ref-cmd-trace>

#idx("TRACE")
*Syntax:* #cmd("F UFSD,TRACE ON"), #cmd("F UFSD,TRACE OFF"), #cmd("F UFSD,TRACE DUMP")

#cmd("TRACE ON") and #cmd("TRACE OFF") switch the recording of requests and
answer #cmd("UFSD083I TRACE ENABLED") or #cmd("UFSD083I TRACE DISABLED"). The
table keeps 256 entries; a full table is overwritten from the oldest entry.
The recording is on from the start of UFSD.
Any other operand gets #cmd("UFSD021E TRACE: SYNTAX: ...").

#cmd("TRACE DUMP") prints the table:

#screen(```
UFSD080I TRACE DUMP: n ENTRies
UFSD081I   nnn: T=hhhhhhhh F=hhhh RC=hhhh SESS=hhhhhhhh
```)

There is one #cmd("UFSD081I") line for each entry that holds data, oldest first.
#cmd("T") is the low word of the time-of-day clock, #cmd("F") the kind of
event, #cmd("RC") a code that depends on the event, and #cmd("SESS") the token
of the session. All four are in hexadecimal.

#tab(caption: [The events of the trace])[
  #table(columns: (0.7in, 1.6in, 1fr),
    [F], [Event], [What RC holds],
    [0001], [A request arrived.], [The function code of the request
      (@ref-lib-codes).],
    [0002], [The request is complete.], [The return code of the request
      (@ref-lim-rc).],
    [0010], [A session was opened.], [0.],
    [0011], [A session was closed.], [0.],
    [0012], [A session was released because its owner is gone.], [0.],
    [00F0], [A damaged request block.], [The return code CORRUPT.],
    [00F1], [An invalid function code.], [The return code BADFUNC.],
    [00F2], [An invalid session token, or the token of a session that another
      address space or another job opened.], [The return code BADSESS.],
    [00F3], [Release 2.0.0 and later. One address space was refused
      again and again, with the return code BADSESS. #cmd("SESS") holds its
      ASID, not a token.], [The number of refusals of that address space so far,
      at most FFFF in hexadecimal.],
  )
]
 The ending of the header is lower
case: #cmd("ENTRy") for one entry, #cmd("ENTRies") for any other number. Without a
table, the answer is #cmd("UFSD080W TRACE DUMP: TRACE BUFFER NOT AVAILABLE").

#idx("trace", "repeated refusals")
UFSD counts the requests that it answers with the return code BADSESS for each
address space, the ASID that the SVC routine stamps on the request. It does not
matter whether the token is unknown or belongs to the session of another address
space or another job (@ref-lib-conv). When the count of an address space reaches
5, and each time it has doubled (10, 20, 40 and so on), UFSD writes the entry
00F3. The entry stands beside the entries 00F2 of the refused requests\; a
refused close of a session leaves none. A request with the ASID 0 is not counted.
UFSD keeps the counts of 16 address spaces. When the table is full, the
address space with the fewest refusals gives up its place and starts again at 0.
The counts start at 0 when UFSD starts. They are not locked: two requests
refused at the same moment may be counted as one. They go on while the trace is
off, but the entry is written only while it is on. The four entries below are from a run in which
the fifth refused request came from the address space 000A, and the token that
it named was 00010001:

#screen(raw(read("../ex/ug-ops/trace-refused.txt")))

The table is meant for the support of the product, not for the operator.

== REBUILD <ref-cmd-rebuild>

#idx("REBUILD")
*Syntax:* #cmd("F UFSD,REBUILD")

REBUILD scans nothing in release 2.0.0 and later. The disks that UFSD mounts
are of format 2, which has no list of free blocks and no cache of free blocks or
inodes to rebuild: the allocator keeps maps, and the check of them is the
program UFSFSCK (@ref-fsck). For each mounted file system REBUILD answers with
one line, and changes nothing on the disk:

#screen(raw(read("../ex/ug-ops/rebuild.txt")))

A file system that is mounted read only gets #cmd("UFSD072I REBUILD: SKIPPING ddname (READ-ONLY)"), every other one #cmd("UFSD072I REBUILD: SKIPPING ddname (FORMAT 2)"). The root is among the others: #cmd("MOUNT LIST") shows it as
#cmd("RO"), but it is not flagged read only, and the line says #cmd("FORMAT 2").
Only a root that got #cmd("UFSD164I") is flagged, and gets the
#cmd("READ-ONLY") line.
Without a mounted file system, the answer is #cmd("UFSD071W"). The ddname in the
messages is the name that UFSD allocated for the data set, not the data set
name. The lines are no sign of a fault.

REBUILD reads no disk, so it returns at once.

== REFRESH <ref-cmd-refresh>

#idx("REFRESH")
*Syntax:* #cmd("F UFSD,REFRESH")

Release 2.0.0 and later. REFRESH reads #cmd("/etc/passwd") and #cmd("/etc/group") again, the way the start
reads them (@ref-cfg-identity), and builds a new table of users, groups and memberships beside the old
one. When the new table is complete it replaces the old one, so that no request sees half of
one, and UFSD answers with the same messages as at the start:

#screen(raw(read("../ex/ug-config/id-refresh.txt")))

The first line is #cmd("UFSD176I") with the counts, and #cmd("UFSD177W") and #cmd("UFSD178W") come
before it for a file that is missing or cannot be read, and for each line that UFSD skips. The second line is the answer
of REFRESH. Two files that are gone leave no table: every caller that is not authorized is
#cmd("nobody") from then on, and the first line says 0 users.

A session that is open keeps the identity it was given. The next session gets the new one, and so does a
#cmd("SETUSER") that maps a user ID. If UFSD has not the storage for the new table, it says
#cmd("UFSD179E"), the old table stays in use, and #cmd("UFSD176I IDENTITY REFRESHED") is not given.

*A file that cannot be read.* REFRESH takes the new table into use only when UFSD could read
both files. When it cannot read one of them, the table in use stays. UFSD says
#cmd("UFSD177W") with #cmd("CANNOT BE READ") for the file, and then
#cmd("UFSD185W IDENTITY NOT REFRESHED, THE TABLE IN USE IS KEPT"). No #cmd("UFSD176I")
message follows. Nothing that you changed in either file is in effect: a right that you took
away stays in force until a REFRESH succeeds. Remove the cause and give REFRESH again.

A file that does not exist is no read error. UFSD says #cmd("UFSD177W") with
#cmd("NOT FOUND") and replaces the table, in which that file counts as empty.

The table is new only when #cmd("UFSD176I IDENTITY REFRESHED") comes. If UFSD has no storage
for the buffer that it reads the files with, it gives no message of its own, and the table in
use stays. The console then has only #cmd("Out of memory, bytes needed=n") and a traceback,
which the C library writes.

At the start there is no older table to keep. A file that cannot be read counts as empty, and
#cmd("UFSD176I") says what UFSD kept.

== HELP <ref-cmd-help>

*Syntax:* #cmd("F UFSD,HELP")

HELP answers with the one-line list that every unknown command gets, followed
by the syntax of seven commands, all as #cmd("UFSD020I"):

#screen(```
UFSD020I COMMANDS: STATS, SESSIONS, MOUNT, UNMOUNT, TRACE, REBUILD, REFRESH, HELP, SHUTDOWN
UFSD020I   MOUNT DSN=dsn,PATH=/path~,MODE=RW~~,OWNER=user~
UFSD020I   MOUNT LIST
UFSD020I   UNMOUNT PATH=/path
UFSD020I   TRACE ON|OFF|DUMP
UFSD020I   SESSIONS PRUNE  -- RELEASE STALE SESSIONS (ADDRESS SPACE OR JOB ENDED)
UFSD020I   REBUILD  -- NO FREE LIST TO REBUILD, EACH DISK IS REPORTED AS SKIPPED
UFSD020I   REFRESH  -- READ /ETC/PASSWD, /ETC/GROUP
```)

The text above is what the console of TK5 shows. UFSD sends square brackets
in the second line, around the optional operands, and the console shows each
of them as a tilde. Read the line as
#cmd("MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]").

== SHUTDOWN and P UFSD <ref-cmd-shutdown>

#idx("SHUTDOWN")
*Syntax:* #cmd("F UFSD,SHUTDOWN") or #cmd("P UFSD")

Both ask the same stop. UFSD stops accepting requests, so that #cmd("STATS")
then reads #cmd("INACTIVE"), and the main loop ends the server. The messages of
the stop are listed in @ref-stc-stop. The command itself gives no answer of
its own; the first message is #cmd("UFSD098I UFSD SHUTTING DOWN").
