#import "../bookmaster/bookmaster.typ": *

= The UFSDPRM Statements <ref-cfg>

#idx("configuration")
#idx("UFSDPRM")
UFSD (ufsd) reads its configuration from the DD statement #cmd("UFSDPRM") of
the procedure, once, at the start. A change takes effect at the next start;
the only change that can be made to a running server is the console command
#cmd("MOUNT") (@ref-cmd-mount). The _UFSD User's Guide_ shows how to plan and
write a member. This chapter is the definition of the statements.

== The Member <ref-cfg-member>

The DD statement #cmd("UFSDPRM") names a member of a partitioned data set or a
sequential data set with record length of up to 511 characters. The records
may be fixed (F, FB), variable (V, VB) or of undefined length (U). A spanned
record, one that a VS or VBS data set splits into segments, is not read and
ends the start with #cmd("UFSD106E").

#idx("concatenation")
#idx("UFSDPRM", "concatenated")
The DD statement may be a concatenation. Release 2.0.0 and later reads all its
data sets, one after another. They must all have the same record format and
the same record length, and the one with the largest block size comes first.
UFSD does not report every violation of this rule. A block that is longer than
the block size, in a concatenation that of the first data set, ends the start
with #cmd("UFSD106E"). A data set with another record format or record length
can be read wrongly instead: UFSD starts, and a #cmd("MOUNT") statement of that
data set can lose its #cmd("OWNER") (#cmd("UFSD104W") then shows the rest of
the line), or it can be missing without any message. After a change of the
concatenation, check the answer of #cmd("F UFSD,MOUNT LIST")
(@ref-cfg-errors).

The procedure in the sample library builds the name from two symbolic
parameters:

#tab(caption: [The DD statement UFSDPRM in the sample procedure])[
  #table(columns: (1.4in, 1fr),
    [Parameter], [Meaning],
    [#cmd("D='SYS2.PARMLIB'")], [The data set. The procedure's default; on TK5 there is no #cmd("SYS2.PARMLIB"), so start with #cmd("S UFSD,D='SYS1.PARMLIB'") or change the default.],
    [#cmd("M=UFSDPRM0")], [The member. The sample library holds a member of this name.],
  )
]

#screen(```
//UFSDPRM  DD  DISP=SHR,DSN=&D(&M),FREE=CLOSE
```)

A record is a line. Each line is one of: empty, a comment, a #cmd("ROOT")
statement, a #cmd("MOUNT") statement or an #cmd("SVC") statement. A statement is exactly one line;
there are no continuation lines. UFSD reads a line of at most 511 characters. The part of a longer line that is
beyond that is read as a new line and, as a rule, ends in #cmd("UFSD104W").
Columns are not special: the statement may begin in any column, and trailing
blanks are removed.

== Comments <ref-cfg-comments>

#idx("comments")
#tab(caption: [Comments in the member])[
  #table(columns: (1.5in, 1fr),
    [Form], [Effect],
    [A line whose first non-blank character is #cmd("#")], [The whole line is a comment.],
    [A line that begins with #cmd("/*") and contains #cmd("*/")], [The line is a comment.],
    [A line that begins with #cmd("/*") and does not contain #cmd("*/")], [A comment that goes on. Every following line is skipped, up to and including the first line that contains #cmd("*/"). Whatever else is on that last line is skipped, too.],
  )
]

There are no comments at the end of a statement line. A #cmd("#") or a
#cmd("/*") that does not begin the line is data. This is on purpose: the
characters #cmd("#"), #cmd("@") and #cmd("$") are valid in data set names, so
#cmd("DSN(MY.DATA#SET)") has to survive. Remember this when you comment out a
statement: put the #cmd("#") in front of it.

A block comment that is never closed hides the rest of the member, with no message.
If a mount you wrote is missing, look for a #cmd("/*") above it.

== Reading a Statement <ref-cfg-lex>

A statement begins with its word, #cmd("ROOT"), #cmd("MOUNT") or #cmd("SVC"), in upper case,
and at least one blank after it. The word must be the first word on the line,
after any blanks. A line that is not empty, not a comment, and begins with
anything else gets #cmd("UFSD104W PARMLIB: UNRECOGNIZED STATEMENT: text") with
the first 40 characters, and is skipped. #cmd("root") in lower case is
unrecognised, too.

The rest of the line holds parameters of the form #cmd("KEY(value)"). The rules
are the same for all keys:

- The key is upper case and is followed at once by the opening parenthesis. A
  blank between them (#cmd("DSN (X)")) makes UFSD overlook the key.
- The key must stand at the start of the line or after a blank. #cmd("XDSN(A)")
  is not a #cmd("DSN").
- The value is everything between the parenthesis and the first closing
  parenthesis. It is not trimmed: a blank inside the parentheses is part of
  the value. A value cannot contain a closing parenthesis. A key without a
  closing parenthesis is treated as missing.
- Parameters may come in any order. The key is searched in the whole line,
  so a key that is repeated counts at its first occurrence.
- Values are used as written, without any change of case. Write data set
  names, paths and user IDs the way the system expects them: data set
  names and user IDs in upper case.
- A value longer than the limit of the parameter is cut without a message.
  Parameters that UFSD does not know are ignored.

== ROOT <ref-cfg-root>

#idx("ROOT")
#screen(```
ROOT  DSN(dsn)  [BLKBUF(n)]  [CGBUF(n)]
```)

#tab(caption: [The parameters of ROOT])[
  #table(columns: (1in, 1.1in, 1fr),
    [Parameter], [Limit], [Meaning],
    [#cmd("DSN")], [44 characters], [Required. The data set that holds the root file system. It must exist and have been formatted with UFSFMT.],
    [#cmd("BLKSIZE")], [], [Accepted and ignored. UFSD reads the block size from the file system. The value is converted (a #cmd("K") or #cmd("M") after the digits is understood) but is not used for anything.],
    [#cmd("BLKBUF")], [1 to 64], [Release 2.0.0 and later. The number of block buffers that UFSD keeps for file systems of format 2 that are mounted read/write. The default is 8. A missing parameter, a value of 0 and a value without a leading digit give the default. A value above 64 is cut to 64, and UFSD says #cmd("UFSD162W"). The value is read like that of #cmd("BLKSIZE"), so #cmd("BLKBUF(1K)") is 1024 and is cut to 64. See @ref-cfg-blkbuf.],
    [#cmd("CGBUF")], [1 to 64], [Release 2.0.0 and later. The number of group buffers that UFSD keeps for file systems of format 2 that are mounted read/write. The default is 8. A missing parameter, a value of 0 and a value without a leading digit give the default. A value above 64 is cut to 64, and UFSD says #cmd("UFSD164W"). The value is read like that of #cmd("BLKSIZE"), so #cmd("CGBUF(1K)") is 1024 and is cut to 64. See @ref-cfg-cgbuf.],
  )
]

The root is mounted at #cmd("/"). It is the only file system that has no
#cmd("PATH"), no #cmd("MODE") and no #cmd("OWNER"). UFSD opens it for update
first and then keeps it read only: files and directories cannot be created
on the root. Its only job is to hold the directories on which the other
file systems are mounted.

The data set of the root is a disk of format 2, like every disk that UFSD 2.0.0
mounts. A disk of format 1 as the root is refused with #cmd("UFSD041E") and
#cmd("UFSD061E"), and UFSD ends with return code 8.

A member must have a #cmd("ROOT") statement with a #cmd("DSN"). If a second #cmd("ROOT")
statement follows, it replaces the first (the parameters it gives replace the
ones before; a parameter that it does not give keeps the earlier value). Without
a root, the start ends:

#screen(```
UFSD105W PARMLIB: ROOT STATEMENT MISSING
UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN
```)

#idx("BLKBUF")
#idx("block buffer")
=== The Block Buffer <ref-cfg-blkbuf>

The parameter #cmd("BLKBUF") of release 2.0.0 and later sets how many block
buffers UFSD keeps for the file systems that are mounted read/write. A file
system that is mounted read only does not use them. As long
as no file system is mounted read/write, the parameter has no effect
and UFSD takes no storage for the buffers.

There is one set of buffers for all mounted file systems, and it is one
allocation. UFSD takes it when the first file system that uses it is mounted
read/write and gives it back when the last one is unmounted. It does not grow
with the number of sessions or of open files. Each buffer holds one block of the file
system (4096 bytes in format 2) and 16 bytes of bookkeeping. The allocation is
rounded up to whole pages of 4096 bytes, so n buffers take n + 1 pages:

#tab(caption: [The storage of the block buffers])[
  #table(columns: (1.6in, 1fr),
    [#cmd("BLKBUF")], [Storage taken],
    [8 (the default)], [36,864 bytes (9 pages)],
    [64 (the largest)], [266,240 bytes (65 pages)],
  )
]

#idx("UFSD183W")
The storage comes out of the region of the step. If a read/write mount of a
file system of format 2 cannot get the block buffers, or the group cache
(@ref-cfg-cgbuf), UFSD mounts that file system read only and does not change
it. It says #cmd("UFSD183W dsn: NOT ENOUGH STORAGE FOR THE DISK BUFFERS") and
then #cmd("UFSD164I"). The values of #cmd("BLKBUF"), #cmd("CGBUF") and
#cmd("REGION") are read at the start: after a change of one of them, stop UFSD
and start it again. The work buffers of the requests come out of the same
region. A request that cannot get one fails, and the file system is not marked
clean (#cmd("UFSD182W")).

A change to part of a block is made in the buffer first. The block goes to
disk when the buffer is flushed or when its place is needed for another block.

A block that was changed in the buffer is written only after the changed group
blocks of its file system (@ref-cfg-cgbuf). While these cannot be written, the
block stays in its buffer, UFSD takes another buffer for the next block, and
reading goes on. When no buffer can be freed (with #cmd("BLKBUF(1)") this can
be so at once), UFSD reads a block past the buffers. It also writes a change
past the buffers for a file system whose group blocks can be written. A change
to part of a block of a file system whose group blocks cannot be written fails
then.

At an unmount and at the stop of UFSD, UFSD writes
what the buffers of that file system hold before it marks the disk clean, and
says #cmd("UFSD131I"), or #cmd("UFSD182W") when it leaves the disk not clean
because something failed since the mount. If a write of this close fails, UFSD says
#cmd("UFSD130W") and does not mark the disk clean. It then tries once more to
write what the buffers still hold, the group blocks first. If a block of the
block buffers cannot be written then either, UFSD says
#cmd("UFSD163W BLOCK BUFFER WRITEBACK FAILED FOR DSN=dsn"). If the group
blocks cannot be written, or one was dropped unwritten (@ref-cfg-cgbuf), UFSD
writes none of the blocks that the block buffers hold for the file system. It
says #cmd("UFSD163W") then, too, even if they held no change. The unmount or
the stop goes on, and the changes that were not written are lost. Check the file
system with #cmd("UFSFSCK") (@ref-fsck) before you use it again.

#idx("CGBUF")
#idx("group cache")
#idx("group buffer")
=== The Group Cache <ref-cfg-cgbuf>

The parameter #cmd("CGBUF") of release 2.0.0 and later sets how many group
buffers UFSD keeps for the file systems that are mounted read/write. A file
system that is mounted read only does not use them. As long
as no file system is mounted read/write, the parameter has no effect
and UFSD takes no storage for the group cache.

A file system of format 2 has cylinder groups. The block of a group holds the
tables of its free inodes and free blocks and the counts. UFSD reads the block
of a group when it needs it and keeps it in a group buffer. A group buffer
holds one such block (4096 bytes). The buffers are shared: one group buffer
belongs to whichever file system and group used it last, and when UFSD needs a
buffer for another group, it takes the empty one or else the one that was
used longest ago. It writes a changed group block to its disk before it takes
the buffer. No buffer is reserved for a file system, and the number of
buffers does not depend on the number of mounted file systems. One buffer is
enough for every file system to work.

There is one group cache for all mounted file systems, and it is one
allocation. UFSD takes it when the first file system of format 2 is mounted
read/write and gives it back when the last one is unmounted. It does not grow with the
number of file systems, of sessions or of open files. It holds, besides the
group buffers, one buffer of 4096 bytes in which UFSD reads indirect blocks,
a table for the file systems that use the cache (at most 64) and 16 bytes of
bookkeeping for each group buffer. The allocation is rounded up to whole pages
of 4096 bytes, so n group buffers take n + 2 pages:

#tab(caption: [The storage of the group cache])[
  #table(columns: (1.6in, 1fr),
    [#cmd("CGBUF")], [Storage taken],
    [1 (the smallest)], [12,288 bytes (3 pages)],
    [8 (the default)], [40,960 bytes (10 pages)],
    [64 (the largest)], [270,336 bytes (66 pages)],
  )
]

The storage of the group cache and that of the block buffers
(@ref-cfg-blkbuf) are two allocations. A site that mounts file systems of
format 2 pays both.

If a changed group block cannot be written when UFSD needs its buffer for
another group, UFSD tries the other buffers first. Only if none can be freed
(with #cmd("CGBUF(1)") this is the case at once), UFSD drops the oldest of
the unwritable group blocks. From then on the group cache refuses every
request for a group of the file system it belonged to, until that file system
is unmounted, because its groups on disk no longer match what UFSD did. Other
file systems are not affected.

At an unmount and at the stop of UFSD, UFSD writes the group blocks that the
group buffers hold for that file system before it marks the disk clean. If a
write of this close fails, or a group block was dropped as described above,
UFSD says #cmd("UFSD130W") and does not mark the disk clean. It then tries once
more to write what the buffers still hold, the group blocks first. If a group
block cannot be written then either, or one was dropped, UFSD does not write
the block buffers of the file system (#cmd("UFSD163W"), @ref-cfg-blkbuf) and
says #cmd("UFSD165W GROUP CACHE WRITEBACK FAILED FOR DSN=dsn"). The unmount or
the stop goes on, and the changes that were not written are lost. Check the file
system with #cmd("UFSFSCK") (@ref-fsck) before you use it again.

== MOUNT <ref-cfg-mount>

#idx("MOUNT")
#screen(```
MOUNT  DSN(dsn)  PATH(/path)  [MODE(RO|RW)]  [OWNER(user)]
```)

#tab(caption: [The parameters of MOUNT])[
  #table(columns: (1in, 1.1in, 1fr),
    [Parameter], [Limit], [Meaning],
    [#cmd("DSN")], [44 characters], [Required. The data set of the file system. Without it: #cmd("UFSD102W"), and the statement is skipped.],
    [#cmd("PATH")], [127 characters], [Required. The mount point. It must begin with a slash. Without it: #cmd("UFSD103W"), and the statement is skipped.],
    [#cmd("MODE")], [], [#cmd("RW") or #cmd("RO"). The default is #cmd("RO"). The mount is read/write only when the value begins with the letters #cmd("RW")\; anything else, including #cmd("rw") in lower case or a misspelling, silently gives #cmd("RO"). A file system is mounted read/write with #cmd("RW") if UFSD can write it (release 2.0.0 and later). If it cannot, UFSD mounts it read only and says #cmd("UFSD164I") (@ref-cfg-mount-start).],
    [#cmd("OWNER")], [8 characters], [The user ID that may write to the file system. Without it, any user may write to a read/write mount.],
  )
]

#idx("data set", "mounted twice")
*One mount for a data set that is written.* A data set may stand in two
statements, or in a statement and in #cmd("ROOT"), only if both mounts are
read only. #cmd("ROOT") counts as read/write, unless UFSD said
#cmd("UFSD164I") for it. A catalog alias counts as the same data set. UFSD
refuses the later mount with #cmd("UFSD184E"), says #cmd("UFSD123W") and
starts without it. Which statement is the later one follows from the order of
the mounts (@ref-cfg-mount-start).

*At most 64 file systems.* The table of mounted file systems has 64 slots, and
the root takes one. The member may therefore hold 63 #cmd("MOUNT") statements,
and all of them can be mounted. The 64th and later statements are not read:
each gets #cmd("UFSD101W PARMLIB: TOO MANY MOUNT STATEMENTS (MAX 63)"). UFSD
keeps the statements in storage while it reads the member, and frees it
before the first request. A member of releases before 2.0.0 held 16
statements, and the 16th failed at the mount with #cmd("UFSD061E") and
#cmd("UFSD123W").

=== Mounting at the Start <ref-cfg-mount-start>

After the root, UFSD mounts the other file systems in the order of the
number of path components, the shallowest first, so that a mount point can be
on a file system that was mounted before it. Statements with the same number
of components keep the order of the member. So when two statements name one
data set and one of them mounts it read/write, the mount made first stays. The
other is refused with #cmd("UFSD184E"), followed by #cmd("UFSD123W"). For
each statement UFSD:

+ creates the mount point directory on the file system above it, with all the
  directories on the way. A new directory takes a free inode and a directory
  entry on that file system. If that fails, #cmd("UFSD122W") is issued and the
  mount is tried all the same;
+ allocates the data set: #cmd("DISP=OLD") for #cmd("MODE(RW)") and
  #cmd("DISP=SHR") for #cmd("MODE(RO)"). UFSD names the DD
  #cmd("UFD00001"), #cmd("UFD00002") and so on;
+ opens the data set and finds its format (release 2.0.0 and later): the boot
  block of format 1 is looked for first, then the magic number of a UFS1
  superblock of format 2. A disk of format 1 is refused with #cmd("UFSD041E")
  and never written. A data set that is neither gets #cmd("UFSD044E"). UFSD
  checks the superblock of a disk of format 2, and one whose superblock is
  refused gets #cmd("UFSD124E")\;
+ reads the last block of the file system, before anything is written to the
  data set (release 2.0.0 and later, @ref-cfg-mount-size)\;
+ for a file system that was asked for with #cmd("MODE(RW)"), takes
  the block buffers and the group cache (@ref-cfg-blkbuf, @ref-cfg-cgbuf) and
  writes the superblock with the mark "not clean" (the mark of the disk, see
  the chapter "Limits and Disk Format"). If the disk cannot be written (a block
  size other than 4096, groups with cluster maps, superblock values that do not
  agree with each other, no storage for the buffers, or an I/O error on the
  mark), UFSD issues
  #cmd("UFSD164I dsn: FORMAT 2 DISK MOUNTED READ-ONLY") and goes on read only.
  When the storage is the cause, #cmd("UFSD183W") comes before it\; when the
  I/O error is the cause, #cmd("UFSD181W") does. The data set stays
  allocated with #cmd("DISP=OLD")\;
+ issues #cmd("UFSD060I MOUNTED dsn ON path (mode)").

A mount that fails gives #cmd("UFSD123W CANNOT MOUNT DSN=dsn ON path"), preceded
by the message that says why, and the start goes on with the next statement.
Only a failure of the root ends the start (#cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN")).

=== The Size of the Data Set <ref-cfg-mount-size>

#idx("data set", "shorter than the file system")
#idx("mount", "data set too small")
#idx("UFSD186E")
#idx("UFSD187W")
#idx("UFSD188E")
A data set can be shorter than the file system that its superblock names, for
example when a disk was copied into a data set that is too small. From release
2.0.0, every mount reads the last block of the file system: the #cmd("ROOT"),
a #cmd("MOUNT") statement and the command #cmd("MOUNT"). It does so after the
superblock and before anything is written.

#tab(caption: [The read of the last block at the mount])[
  #table(columns: (2.2in, 1fr),
    [Case], [Result],
    [The block can be read], [The mount goes on.],
    [It cannot be read, and the mount asks for read/write], [#cmd("UFSD186E"). The disk is not mounted, and it is not mounted read only instead. After a #cmd("MOUNT") statement #cmd("UFSD123W") follows.],
    [It cannot be read, and the mount asks for read only], [#cmd("UFSD187W"). The disk is mounted.],
    [It cannot be read on the root], [#cmd("UFSD187W"). The root is mounted as every root, and UFSD starts.],
    [There is no storage for the read], [#cmd("UFSD188E"). The disk is not mounted. After a #cmd("MOUNT") statement #cmd("UFSD123W") follows\; for the root #cmd("UFSD061E") follows, and UFSD does not start.],
  )
]

#cmd("UFSD063E I/O ERROR ON DSN=dsn BLOCK=n (READ)") comes before
#cmd("UFSD186E") and #cmd("UFSD187W"). @apx-messages-mnterr says what to do.

=== Who May Write <ref-cfg-access>

#idx("access", "write check")
The two checks of this section are made for a write, and are about a whole mount.
(From release 2.0.0 a third check, of the permission bits of each file and
directory, holds every call, for a read as well. It is in @ref-lib-perm.) A client
that writes (creates, removes, renames, truncates, or writes data) to a file system
gets:

#tab(caption: [The write check])[
  #table(columns: (2.2in, 1fr),
    [Situation], [Result],
    [The mount is #cmd("RO")], [The request fails with #cmd("UFSD_RC_ROFS") (68).],
    [The mount has an #cmd("OWNER") and the user ID of the session is not the same (the comparison is exact, including case). The user ID of a session is described in @ref-cfg-identity.], [The request fails with #cmd("UFSD_RC_EACCES") (72).],
    [The mount is #cmd("RW") and has no #cmd("OWNER")], [Any user may write.],
  )
]

The mount decides on writes only. A release before 2.0.0 had no other check:
every client could read every file, and the mode, the owner and the group stored
in an inode were information. From release 2.0.0 the permission bits decide on a read
as well, and they hold every client, also on a mount that has no #cmd("OWNER")
(@ref-lib-perm). The #cmd("OWNER") of a mount stays as a coarse limit in front of them.

If #cmd("OWNER()") and the owner stored in the root directory of the data set
are both names or both numbers, and they differ, UFSD warns with
#cmd("UFSD125W") and uses the owner of the statement. A number is not compared
with a name. The owner stored on a disk of format 2 is a number (0 unless
#cmd("UID") was given to UFSFMT), so a #cmd("MOUNT") with a user ID in
#cmd("OWNER()") gets no warning.

== The Identity of a Session <ref-cfg-identity>

#idx("identity")
#idx("/etc/passwd")
#idx("/etc/group")
#idx("nobody")
Release 2.0.0 and later. Every session has an identity: #cmd("uid"), #cmd("gid"), up to 16
further group numbers (#cmd("UFS_MAXGROUPS")), and the user ID of the session, a name of up to 8
characters and the one the #cmd("OWNER") of a mount is compared with. UFSD fixes it when it opens
the session, and a later #cmd("REFRESH") does not change it. The user ID is what the write check of
@ref-cfg-access compares with the #cmd("OWNER") of the mount, and the uid, the gid and the
further groups are what the permission bits of every file are held against
(@ref-lib-perm).

#tab(caption: [How the identity of a session is found])[
  #table(columns: (2.2in, 1fr),
    [The caller], [The identity],
    [Not authorized, with an ACEE, and a line for its user ID in #cmd("/etc/passwd")], [The #cmd("uid") and the #cmd("gid") of the line, the further groups from #cmd("/etc/group"). User ID of the session: the one of the ACEE. #cmd("source") is 1.],
    [Not authorized, with an ACEE and no line for it], [#cmd("nobody"): #cmd("uid") and #cmd("gid") 65534, no further group. User ID: the one of the ACEE. #cmd("source") is 0.],
    [Not authorized, without an ACEE], [#cmd("nobody"), and no user ID. #cmd("source") is 0.],
    [Authorized, before #cmd("SETUSER")], [#cmd("nobody"), and no user ID. UFSD does not read the ACEE of such a caller. #cmd("source") is 0.],
    [Authorized, after #cmd("ufs_setuser")], [The line of the user ID given, as above, or #cmd("nobody") when it has none. User ID and group name: as given. #cmd("source") is 2.],
    [Authorized, after #cmd("ufs_setids")], [The numbers given. User ID and group name: as given. #cmd("source") is 2.],
  )
]

*Who is authorized.* The SVC routine decides on each call, from the control blocks of the caller.
A caller is authorized when the SVC was issued in supervisor state or with a PSW key of 0 to
7, or when the job step is APF authorized. If none of the three holds, the routine reads the
user ID of the ACEE of the address space of the caller: it follows the chain from the address space
control block to the ACEE, checks the eye catcher #cmd("ACEE") and a length of the user ID of 1 to 8
characters, and uses nothing if any link is not what it should be. The caller supplies neither the
flag nor the user ID. A session belongs to the address space that opened it, so another address
space cannot use its token to take over the identity.

*The files.* UFSD reads #cmd("/etc/passwd") and #cmd("/etc/group") when it starts, after the
mounts, and on #cmd("F UFSD,REFRESH") (@ref-cmd-refresh). It looks for them the way a client looks
for a path: in the root, or in the file system mounted at #cmd("/etc") (then the files are
#cmd("passwd") and #cmd("group") at its top). Something that is not a regular file is
no file. The root cannot be written by a client, and a file system at #cmd("/etc") with
#cmd("MODE(RW)") can. UFSD reads the files from beginning to end, twice: the first pass counts
what is there, the second keeps it, so the table takes what the files hold.

#tab(caption: [The lines of the files])[
  #table(columns: (1.4in, 1fr),
    [File], [Line],
    [#cmd("/etc/passwd")], [#cmd("name:x:uid:gid:comment:home:shell"). At least four fields
      are needed. UFSD keeps the name, the uid and the gid. A line has at most 8 fields
      for UFSD, and what stands past them stays in the last one.],
    [#cmd("/etc/group")], [#cmd("name:x:gid:member,member"). At least three fields are needed, and
      the list of members is the fourth. UFSD keeps the gid and who is a member. It does not keep
      the name, so a group is its gid. A member is a user name. One that has no line in
      #cmd("/etc/passwd") above is left out without a message. A name over 8 characters is left out the same way.],
  )
]

#tab(caption: [Rules and limits of the files])[
  #table(columns: (1.6in, 1fr),
    [Rule], [What it is],
    [A user name], [1 to 8 characters and no blank. UFSD turns it to upper case, and matches without regard to
      case. If a name has two lines, the first counts.],
    [A number], [Decimal digits only, at most 4,294,967,294.],
    [A line], [At most 255 characters. A line of more is skipped (#cmd("LINE TOO LONG")). A blank line and a line
      whose first character other than a blank or a tab is #cmd("#") are skipped without a message.
      A line ends at X'15', X'25' or X'0A', and blanks and X'0D' before the end are removed. The characters are
      the ones that the compiler of the writing program uses, EBCDIC.],
    [Users], [At most 1,024. The next line is skipped (#cmd("TABLE FULL")).],
    [Groups], [At most 256 (#cmd("TABLE FULL")).],
    [Memberships], [At most 4,094. The rest of the line is skipped (#cmd("TOO MANY MEMBERSHIPS")).],
    [Further groups of a user], [At most 16, in the order of the file. The group of the gid of the user, and a gid
      that stands twice, are not counted.],
    [Storage], [24 bytes, 16 for each user, 4 for each group and 4 for each membership: 33,808 bytes at the
      limits. Two files that hold no entry give no table, and every caller that is not authorized is #cmd("nobody").],
  )
]

*Messages.* The start and #cmd("REFRESH") say what they found with #cmd("UFSD176I"). A
file that is missing or cannot be read is #cmd("UFSD177W"), and a line that UFSD skips is #cmd("UFSD178W"), each with the
file and the number of the line (all in the appendix "Messages"). At the start a file that cannot be read
counts as empty. At #cmd("REFRESH") the table in use stays, and UFSD says #cmd("UFSD185W"). Not enough storage for the table is
#cmd("UFSD179E"): the start ends with the return code 8, and at #cmd("REFRESH") the table in use stays.

*What the files are worth.* The identity is as trustworthy as the ACEE of the program and the
files. UFSD relies on SVC 244 being secured by RAKF, so that no program can authorize itself
(the FACILITY profile #cmd("SVC244"), the default of MVS/CE). A user with READ access to the
profile can authorize a program and name any user, uid 0 included. Where SVC 244 is
not secured, any program can. A line #cmd("root") with the uid 0 gives that uid to a user
#cmd("ROOT") of MVS, if there is one. The files are protected by their mode, which
#cmd("UFSFMT") sets to #cmd("rw-r--r--"), and by nothing else: whoever may write them
decides who is root, so they belong to the user that keeps them, on the root or on a
file system with an #cmd("OWNER()").

== SVC <ref-cfg-svc>

#idx("SVC")
#idx("SVC NUMBER")
#screen(```
SVC  NUMBER(n)
```)

#tab(caption: [The parameter of SVC])[
  #table(columns: (1in, 1.1in, 1fr),
    [Parameter], [Limit], [Meaning],
    [#cmd("NUMBER")], [200 to 255], [Required in the statement. The SVC number
      that UFSD takes for the transport of its clients. Without an #cmd("SVC")
      statement the number is 238. A value outside the range is
      #cmd("UFSD172E SVC n IS NOT IN 200-255 -- NOT STARTING")\; a statement without
      #cmd("NUMBER") is #cmd("UFSD174E PARMLIB: SVC MISSING NUMBER()"). The
      start goes on to read the member, then ends with
      #cmd("UFSD061E") and return code 8. If the member has more than one #cmd("SVC")
      statement, the last one counts.],
  )
]

Release 2.0.0 and later. UFSD takes the slot as the last step of the start
(@ref-stc-start), after the file systems are mounted. A slot is taken only if
its entry point is the one of the unused slots of the system (the address of
the routine of MVS for an invalid SVC) and it asks for no lock. Otherwise the
start ends with #cmd("UFSD168E SVC n NOT FREE (EP xxxxxxxx LOCK xx, UNUSED EP xxxxxxxx) -- NOT STARTING")
and return code 8. UFSD writes the entry as an SVC of type 3 that is not APF
authorised, so that a program without authority can reach the routine. The
entries that UFSD found are in #cmd("UFSD167I"), and the stop puts them back
(#cmd("UFSD169I")).

== A Complete Member <ref-cfg-sample>

This is an abridged copy of the member in the sample library, #cmd("UFSD.SAMPLIB(UFSDPRM0)"). The statements are those of the member; some of its comments are shortened or left out:

#screen(```
/* SYS2.PARMLIB(UFSDPRM0) */

/* Root filesystem - the dataset must already exist */
ROOT     DSN(UFSD.ROOT)

/* Read-only web content */
MOUNT    DSN(HTTPD.WEBROOT.UFS)  PATH(/www)          MODE(RO)

/* User home directory, writable only by IBMUSER */
MOUNT    DSN(IBMUSER.UFSHOME)    PATH(/u/ibmuser)    MODE(RW) OWNER(IBMUSER)
MOUNT    DSN(MVSCE01.UFSHOME)    PATH(/u/mvsce01)    MODE(RW) OWNER(MVSCE01)
MOUNT    DSN(MVSCE02.UFSHOME)    PATH(/u/mvsce02)    MODE(RW) OWNER(MVSCE02)

/* Shared scratch area, writable by any authenticated user */
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)

# MOUNT    DSN(UFSD.ARCHIVE)      PATH(/archive)     MODE(RO)
```)

== Errors in the Member <ref-cfg-errors>

#tab(caption: [What UFSD does with a faulty member])[
  #table(columns: (2.2in, 1fr),
    [Fault], [Result],
    [The DD statement is missing, or the member cannot be opened], [#cmd("UFSD100W"), then #cmd("UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN"). The step ends with return code 8. Despite the text of #cmd("UFSD100W"), UFSD does not use defaults.],
    [No #cmd("ROOT") with a #cmd("DSN")], [#cmd("UFSD105W"), then #cmd("UFSD061E"), return code 8.],
    [The member cannot be read to the end: an input/output error, a spanned record, a block that is too long or a damaged data set (@ref-cfg-member)], [#cmd("UFSD106E"), then #cmd("UFSD061E"), return code 8. UFSD does not start with the part it has read.],
    [A statement that is neither #cmd("ROOT") nor #cmd("MOUNT")], [#cmd("UFSD104W"). The line is skipped; the start goes on.],
    [An #cmd("SVC") statement without #cmd("NUMBER()")], [#cmd("UFSD174E"), then, after the member is read, #cmd("UFSD061E"), return code 8.],
    [An #cmd("SVC") number below 200 or above 255], [#cmd("UFSD172E"), then, after the member is read, #cmd("UFSD061E"), return code 8.],
    [A #cmd("MOUNT") without #cmd("DSN()") or without #cmd("PATH()")], [#cmd("UFSD102W") or #cmd("UFSD103W"). The statement is skipped.],
    [More than 63 #cmd("MOUNT") statements], [#cmd("UFSD101W") for each one after the 63rd.],
    [No storage for the #cmd("MOUNT") statements], [#cmd("UFSD107E"), then #cmd("UFSD061E"), return code 8.],
    [#cmd("BLKBUF") above 64], [Release 2.0.0 and later. #cmd("UFSD162W PARMLIB: BLKBUF(n) ABOVE 64, USING 64"). UFSD uses 64, and the start goes on.],
    [#cmd("CGBUF") above 64], [Release 2.0.0 and later. #cmd("UFSD164W PARMLIB: CGBUF(n) ABOVE 64, USING 64"). UFSD uses 64, and the start goes on.],
    [The root cannot be mounted], [The message of the cause (#cmd("UFSD120E"), #cmd("UFSD043E"), #cmd("UFSD041E"), #cmd("UFSD044E"), #cmd("UFSD124E")), then #cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN"), return code 8. #cmd("UFSD188E") (release 2.0.0 and later) is such a cause, too.],
    [The data set of the root is shorter than its file system (release 2.0.0 and later)], [#cmd("UFSD063E") and #cmd("UFSD187W"). The start goes on (@ref-cfg-mount-size).],
    [Another file system cannot be mounted, for example a disk of format 1 (#cmd("UFSD041E"))], [The message of the cause, then #cmd("UFSD123W"). The start goes on without it.],
  )
]

A warning in the table is only a warning: the start continues and ends in
#cmd("UFSD001I"). Check the console for #cmd("UFSD1") messages after every
change to the member, and compare the answer of #cmd("F UFSD,MOUNT LIST") with
what you meant to write.
