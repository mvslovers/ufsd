#import "../bookmaster/bookmaster.typ": *

= The UFSMIGR Utility <ref-migr>

#idx("UFSMIGR")
#idx("conversion", "format 1 to format 2")
UFSMIGR is the batch program that converts a disk of format 1 to format 2. It
exists from release 2.0.0. It is the load module #cmd("UFSMIGR") of
#cmd("UFSD.LINKLIB"), the member #cmd("UFSD.SAMPLIB(UFSMIGR)") is a job for it, and
it is not authorised, so it runs as a normal job step. It does not need UFSD:
it reads the old disk with a reader of format 1 of its own, and it writes the new
disk with the code of format 2 that the server itself writes with
(@ref-lim-format2-write), so what it makes is what the server would have made.
It reads the old disk and never writes it. How to use it is the subject of the
_UFSD User's Guide_ (chapter 4, "Converting a Disk of Format 1"). This chapter
describes the program itself.

== Job Control <ref-migr-jcl>

#tab(caption: [The DD statements of UFSMIGR])[
  #table(columns: (1.1in, 1.2in, 1fr),
    [DD name], [Needed], [Use],
    [#cmd("STEPLIB")], [yes], [The library with the module, #cmd("UFSD.LINKLIB").
      The module is not authorised, so the library need not be in the APF list.],
    [#cmd("SOURCE")], [yes], [The disk of format 1, opened for input. #cmd("DISP=SHR")
      is enough. Nothing in the program writes to it.],
    [#cmd("TARGET")], [yes], [The disk of format 2 that #cmd("UFSFMT") wrote, with
      the block size 4096. Allocate it #cmd("DISP=OLD") for a run that writes. The
      program does not test the disposition, and #cmd("DISP=OLD") is what keeps UFSD
      and other jobs away from the data set. With #cmd("CHECK") the program writes
      nothing, and #cmd("DISP=SHR") is enough.],
    [#cmd("PASSWD")], [no], [Lines of the form #cmd("name:x:uid:gid:comment:home:shell"),
      one to a record (@ref-migr-names).],
    [#cmd("GROUP")], [no], [Lines of the form #cmd("name:x:gid:member,member"), one to
      a record.],
    [#cmd("SYSIN")], [no], [The control statements (@ref-migr-sysin). May be omitted
      or be #cmd("DUMMY"). Then every default applies.],
    [#cmd("SYSPRINT")], [yes], [The report (@ref-migr-streams).],
    [#cmd("SYSTERM")], [yes], [Errors and warnings, in upper case.],
    [#cmd("SYSUDUMP")], [no], [The dump of an abend. The sample member has the DD.],
  )
]

#screen(```
//CONVERT  EXEC PGM=UFSMIGR,REGION=2M
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//SOURCE   DD  DISP=SHR,DSN=IBMUSER.WEB.DISK
//TARGET   DD  DISP=OLD,DSN=IBMUSER.WEB.DISK2
//PASSWD   DD  *
ibmuser:x:1001:200:Mike:/u/ibmuser:/bin/sh
/*
//GROUP    DD  *
staff:x:200:ibmuser
/*
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   CHECK
/*
```)

A job that asks for a data set that UFSD, or a server of an earlier release, has
mounted waits for it, with #cmd("IEF099I"), until the disk is unmounted or the
server ends. UFSMIGR needs both disks to itself: it cannot tell a shared data set
that a running server has mounted read/write, and it would write to a disk that
the server holds in storage.

#cmd("PARM=") is not supported. A parameter on the #cmd("EXEC") statement gets
#cmd("UFSMIG009W") and is otherwise ignored; the job runs.

#screen(raw(read("../ex/ref-migr/warn-parm.txt")))

The sample member asks for #cmd("REGION=2M"). Its comments say that the step
takes about 412 KB with a source of 6 MB, and that the rest of the 2 MB is room for
the tables of a disk with many files. The program takes its storage from the region
(@ref-migr-storage). Its C stack is 64 KB, set in the module.

== The Control Statements <ref-migr-sysin>

UFSMIGR reads #cmd("SYSIN") before it does anything else. A statement is a keyword
and has no value. Several keywords may stand on one line, separated by blanks. A
keyword is written in upper or lower case, and each may appear once.
#cmd("SYSIN") is read in columns 1 to 72; columns 73 to 80 are ignored. A comment
begins with slash-star and ends with star-slash, and may run over lines. It must
not begin in column 1, where slash-star ends an in-stream data set.

#tab(caption: [The keywords of UFSMIGR])[
  #table(columns: (1.1in, 1fr),
    [Keyword], [Meaning],
    [#cmd("CHECK")], [Do everything but the copy: open both disks, look at the
      target, walk the whole source (the directories, the inodes and the targets of the
      symbolic links, but not the data of the files), resolve every owner and group
      name, test the room. Report what would be converted and which names have no
      entry. Nothing is written. #cmd("TARGET") may be #cmd("DISP=SHR"). The run ends with
      #cmd("UFSMIG140I") and return code 0 or 4 when the conversion would go through.],
    [#cmd("NOBODY")], [A name that has no entry becomes 65534, as uid for an owner and
      as gid for a group, and the run goes on (@ref-migr-names). Each such name is
      reported with #cmd("UFSMIG123I").],
    [#cmd("QUIET")], [No informational messages (@ref-migr-streams). The summary of a
      conversion, #cmd("UFSMIG160I") to #cmd("UFSMIG162I"), still comes.],
    [#cmd("VERBOSE")], [A message, #cmd("UFSMIG151I"), for each directory made, and
      #cmd("UFSMIG099I") at the end.],
    [#cmd("HELP")], [Print the help text and end with return code 4. Nothing else is
      done. A statement error comes first (@ref-migr-help).],
  )
]

An unknown keyword gets #cmd("UFSMIG011E"), a keyword that appears twice
#cmd("UFSMIG012E"). The program reads the whole of #cmd("SYSIN") and reports every
such statement, then ends with #cmd("UFSMIG015E") and return code 8, and
nothing is read from either disk.

#screen(raw(read("../ex/ref-migr/err-keyword.txt")))

Without a #cmd("SYSIN") DD the defaults apply. A read error of #cmd("SYSIN") is
#cmd("UFSMIG017E") and return code 8.

=== HELP <ref-migr-help>

#idx("HELP", "UFSMIGR")
When #cmd("HELP") is given, UFSMIGR prints a short description, a table of the
keywords and the DD statements, and an example job, and ends with return code 4.
It writes nothing to either data set. The text goes to #cmd("SYSPRINT") and is
not suppressed by #cmd("QUIET"). The banner comes first, unless #cmd("QUIET") is
given. A statement error takes precedence over #cmd("HELP"): #cmd("HELP BOGUS")
ends with #cmd("UFSMIG011E"), #cmd("UFSMIG015E") and return code 8, and the help
text is not printed.

#screen(raw(read("../ex/ref-migr/help.txt")))

== The Order of the Run <ref-migr-order>

#idx("UFSMIGR", "order of the run")
The program does the same thing in the same order every time, and it stops at
the first stage that fails. Up to the end of the fifth stage it writes nothing.

+ *The statements.* #cmd("SYSIN") is read. The banner #cmd("UFSMIG010I") is issued
  after it, also for #cmd("HELP") and for statement errors, but not with
  #cmd("QUIET").
+ *The source.* #cmd("SOURCE") is opened for input. The program reads the boot
  block and the superblock and applies the checks of a mount of format 1: the
  boot block is the one of format 1 (the halfwords 0002 and FFFD), the volume is
  not empty, the data area follows the list of inodes, an inode of 128 bytes
  fills a record, and the block size of the data set is the one that the disk was
  formatted with. A data set that fails the first check is
  #cmd("UFSMIG022E"), the other checks #cmd("UFSMIG023E"), both with return code 8.
+ *The target.* #cmd("TARGET") is opened for input. Its block size must be 4096
  (#cmd("UFSMIG024E")). The data sets #cmd("PASSWD") and #cmd("GROUP") are read
  (@ref-migr-names); a line that is no entry is #cmd("UFSMIG027E"), and the run ends
  after all lines were read.
+ *The look at the target.* The target is mounted read only. The program looks at
  the data set to see which format it holds (#cmd("UFSMIG025E")) and reads the
  superblock (#cmd("UFSMIG026E")). The target must hold nothing but the directory
  #cmd("/etc") that #cmd("UFSFMT") wrote, with #cmd("passwd") and #cmd("group") in it
  (@ref-migr-target). Its #cmd("/etc/passwd") and #cmd("/etc/group") join the names of
  the job.
+ *The look at the source.* The program walks the whole tree. It counts what it finds,
  notes every owner and group name, and notes every object that collides with the
  target (@ref-migr-etc). It reads the directories, the inodes and the targets of
  the symbolic links, but not a block of the data of a regular file. A source whose
  directories or inodes cannot be read stops the run here. A block of a file that
  cannot be read shows only in the copy (@ref-migr-rc). When the walk found no collision the program issues #cmd("UFSMIG115I"). Then
  every name must have an id (@ref-migr-names), and the target must have the inodes
  and the room (@ref-migr-room). It issues #cmd("UFSMIG116W") when times will be cut
  (@ref-migr-times). A run with #cmd("CHECK") ends here, with #cmd("UFSMIG140I").
+ *The copy.* The target is closed and opened again for update. It is mounted
  read/write. The program walks the tree a second time and makes every directory,
  file, link and symbolic link, in the order of the source's directories. The
  write goes through the format 2 layer of the server. At the end the program
  writes the cylinder groups and the superblock and compares what it made with
  what it counted in stage 5 (#cmd("UFSMIG153E")). Then it closes the disk: when
  every write of the close goes through, the superblock says that the disk is
  clean. The program
  reports with #cmd("UFSMIG160I") to #cmd("UFSMIG162I").

The target is mounted read only until the copy begins, so a refusal in the stages 1
to 5 leaves the data set of the target byte for byte as it was, its clean flag
included.

== Where the Names Come From <ref-migr-names>

#idx("UFSMIGR", "owner and group")
#idx("passwd", "UFSMIGR")
#idx("group", "UFSMIGR")
A disk of format 1 names the owner and the group of a file with up to 8
characters, as the user ID of the session that made it. A disk of format 2
numbers them, and the server does not map a name to a number. UFSMIGR does it,
by the rules of the host tool #cmd("ufsd-utils convert"):

- *An owner* is looked up in the user lines (#cmd("passwd")), and gives the
  #cmd("uid") of the line.
- *A group* is looked up in the group lines (#cmd("group")), and gives the #cmd("gid"). A group
  name that is not there is looked up as the name of a user, and gives the
  #cmd("gid") of that user's line.
- *No name* is root: 0, for an owner and for a group.
- *The case does not matter.* A name matches in any case, as UFSD matches a user ID.
- *The first line counts.* When a name stands in two lines, the first is used. The lines
  of the data sets of the job come first, then those of the target's
  #cmd("/etc/passwd") and #cmd("/etc/group").
- *A name of more than 8 characters* is dropped from the files, since no owner of
  format 1 can match it.

The lines are Unix text. A line of #cmd("PASSWD") has at least four fields
separated by colons, and the third and the fourth are numbers (uid and gid), the
other fields are not looked at. A line of #cmd("GROUP") has at least three, the third is
a number (gid). A blank line, and a line whose first character is a hash sign,
are ignored. Blanks at the end of a record (a fixed-length data set is padded) are
removed. A record is read up to 1,023 characters; the rest of a longer record is
cut. A line that is no entry is reported with its number, #cmd("UFSMIG027E"), and
the run ends with return code 8 after all lines were read.

#screen(raw(read("../ex/ref-migr/err-names-line.txt")))

The same rules apply to the target's #cmd("/etc/passwd") and #cmd("/etc/group"),
but a line there that is no entry is only skipped, with #cmd("UFSMIG103W"), and a
file that cannot be read is left out, with #cmd("UFSMIG104W"). A file of more than 1 MB
is not read.

#idx("UFSMIG100E")
#idx("UFSMIG104W")
Which message an unreadable #cmd("/etc") gets depends on when the read fails. The
look at the target (@ref-migr-order) reads #cmd("/etc") first, and the inodes of
#cmd("passwd") and #cmd("group") in it. When one of these reads fails, the run ends
with #cmd("UFSMIG100E") and return code 12. #cmd("UFSMIG104W") comes when a block of
#cmd("passwd") or #cmd("group") cannot be read, or when #cmd("/etc") was read and
the later read that looks the file up fails. The run then goes on.

Every owner and group name that the source uses is looked up once, after the
walk. A name without an entry is reported with #cmd("UFSMIG120E") (owner) or
#cmd("UFSMIG121E") (group), each name once, and the run ends with
#cmd("UFSMIG122E") and return code 8. Nothing was written. Add the names to the
data sets #cmd("PASSWD") and #cmd("GROUP"), or give #cmd("NOBODY"): then each
such name becomes 65534, #cmd("UFSMIG123I") says so, and the run goes on.

#screen(raw(read("../ex/ref-migr/nobody.txt")))

A number above 99,999,999 cannot be stored in the owner field of the inode, which
holds the number as text. It is reported with #cmd("UFSMIG124E") and return code 8.
The program holds at most 4,096 different names of owners and groups
(#cmd("UFSMIG110E")). The table has one entry for each pair of kind and name, so a
name that is both an owner and a group counts twice. The data sets #cmd("PASSWD") and
#cmd("GROUP") hold at most 65,536 different names in each of the two tables of ids,
the users and the groups (#cmd("UFSMIG028E")). The target's own #cmd("/etc/passwd") and
#cmd("/etc/group") that overflow give #cmd("UFSMIG110E NO STORAGE FOR THE NAMES").

== The Target <ref-migr-target>

#idx("UFSMIGR", "target")
The target is a data set that #cmd("UFSFMT") formatted as a disk of format 2. It
holds nothing but what #cmd("UFSFMT") leaves there: the root directory, and in
it the directory #cmd("/etc") with the regular files #cmd("passwd") and
#cmd("group"). Anything else is an object that UFSMIGR would have to
overwrite or merge, and it refuses. Each other object of the root directory or of
#cmd("/etc") is listed with #cmd("UFSMIG101E"), up to ten of them, and the run ends with
#cmd("UFSMIG102E") and return code 8. This is also what a second run of the
same job gets, after the first has converted:

#screen(raw(read("../ex/ref-migr/err-notempty.txt")))

Format the target again with #cmd("FORCE") (_UFSD Reference_, "The UFSFMT
Utility") and run the job again.

The block size of the target must be 4096. A data set that is not a disk of
format 2 is refused with #cmd("UFSMIG025E"), and the message shows what the
program found in the first halfwords and at bytes 9564 to 9567: #cmd("00000000")
and #cmd("00000000") for a data set that was never formatted.

#screen(raw(read("../ex/ref-migr/err-unformatted.txt")))

A data set of format 1 as the target is #cmd("UFSMIG025E") too, with its own text,
and a format 2 disk as the source is #cmd("UFSMIG022E"):

#screen(raw(read("../ex/ref-migr/err-target-f1.txt")))
#screen(raw(read("../ex/ref-migr/err-source-f2.txt")))

=== The /etc of the Target and of the Source <ref-migr-etc>

#idx("UFSMIGR", "/etc")
The files #cmd("/etc/passwd") and #cmd("/etc/group") of the target are the ones that
#cmd("UFSFMT") wrote from #cmd("OWNER"), #cmd("GROUP"), #cmd("UID") and #cmd("GID"),
with root and nobody. A directory #cmd("/etc") of the source joins the #cmd("/etc") of
the target: its files are copied into it. A source file #cmd("/etc/passwd") or
#cmd("/etc/group") would replace what #cmd("UFSFMT") wrote, so it stops the run:
#cmd("UFSMIG112E") names it, and #cmd("UFSMIG114E") counts the objects that collide
with the target. The same holds for an object #cmd("/etc") of the source that is not
a directory, when the target has one. Return code 8, nothing written.

#screen(raw(read("../ex/ref-migr/err-collide.txt")))

== What Is Converted <ref-migr-what>

#idx("UFSMIGR", "what is converted")
#tab(caption: [What UFSMIGR makes of each object of the source])[
  #table(columns: (1.5in, 1fr),
    [In the source], [In the target],
    [A directory], [A directory, with the owner, group, permission bits, code page and
      times of the source. Its own attributes are set when its last entry was made.
      The root of the source is not made again: its owner, group, permission bits and
      times are set on the root of the target, when the copy is done. The same
      holds for #cmd("/etc") (@ref-migr-etc).],
    [A regular file], [A regular file with the same size, the same bytes and the same
      attributes. A block that the source does not have (a hole) is not allocated in
      the target either; a hole at the end is made by the size.],
    [A further name of a file], [A hard link to the file that was made first. A
      file counts as having further names when its link count in the source is above 1.],
    [A symbolic link], [A symbolic link with the same target.],
    [A device, a pipe, a socket], [Not converted. #cmd("UFSMIG113W") names it, and the
      return code is 4.],
    [A symbolic link whose target cannot be used (none, of 256 bytes or more, or with
      a zero byte)], [Not converted, #cmd("UFSMIG113W"), return code 4.],
  )
]

The permission bits are those of the inode, and the three times of an inode
(change, modification and access) keep their microseconds. The owner and the group
are numbers (@ref-migr-names). The link counts are not copied from the source.
A directory has 2 plus the number of its directories, and a file has as many as
it has names in the target, hard links included. The counts of a disk before 2.0.0
were not enforced, so the source's counts are not trusted. A file with a link
count above 1 in the source is remembered by its inode, so that its next name
becomes a link and not a second copy. A file whose count says 1, and a symbolic
link, are not remembered: a second name of the same inode becomes a second,
independent copy.

A directory that is reached by two names (a directory has one) is
#cmd("UFSMIG111E") and return code 12, as is a directory nested more than 127 deep below the root.

#screen(raw(read("../ex/ref-migr/warn-skipped.txt")))

=== Times <ref-migr-times>

#idx("UFSMIGR", "times")
#idx("2038")
A time of a disk of format 2 is a 32-bit number of seconds that ends on
19 January 2038, 03:14:07 UTC. A time of the source that is later gets that
second, with its microseconds, as #cmd("ufsd-utils convert") does it. The plan counts
them, one for each time that is cut, and says so with #cmd("UFSMIG116W"). An object
whose three times are all after 2038 counts 3. The return code is 4.

#screen(raw(read("../ex/ref-migr/warn-2038.txt")))

== The Room <ref-migr-room>

#idx("UFSMIGR", "room")
Before it writes, the program asks the target for its free inodes and its free
fragments. The source needs one inode for each directory, file and symbolic link
(a further name of a file needs none). If the target has fewer, the run ends with
#cmd("UFSMIG130E"): format the target again with more inodes. The data of the
source needs, at least, the size of each file rounded up to fragments, and a
fragment for each directory. If the target has less room, the run ends with
#cmd("UFSMIG131E"): format a larger data set. Both are return code 8, and nothing
was written.

#screen(raw(read("../ex/ref-migr/err-room.txt")))

The figure of #cmd("UFSMIG131E") is a lower bound for a file without holes: the
indirect blocks of the large files, and the blocks that a file takes whole, are not
in it. The plan counts the size of every file, holes included, and the copy does not
allocate a hole, so a sparse source can be refused where it would fit. A target that
is just large enough can still fill during the copy. Then the copy stops with
#cmd("UFSMIG150E NO SPACE LEFT ON THE TARGET") and return code 12, and the
target is formatted again (@ref-migr-rc).

== Storage and Limits <ref-migr-storage>

#idx("UFSMIGR", "storage")
#idx("UFSMIGR", "limits")
UFSMIGR takes its storage from the region of the step, with the heap. It holds:
the reader of the source (the control block, and a few records of the source: an
inode record, a directory block, and one indirect block of each level), one
record of the source for the data of the file in hand, the stack of the walk (128
directories, about 26 KB), a table of the owner and group names, a table of the
directories seen, and a table of the files with several names. The tables are one
allocation each, which doubles when it is full. The format 2 layer holds the
block buffer and the cylinder-group buffers of the target, 32 KB each. There is no
recursion. The directories and files of a large disk add to the tables, and the
sample job asks for a region of 2 MB.

#tab(caption: [Limits of UFSMIGR])[
  #table(columns: (1.9in, 1fr),
    [Limit], [Value],
    [Block size of the source], [A power of two from 512 to 32768 that is the block
      size the disk was formatted with (#cmd("UFSMIG023E")). UFSD 1.x formatted
      sizes from 512 to 8192.],
    [Block size of the target], [4096 (#cmd("UFSMIG024E")).],
    [Directories one inside the other], [127 below the root, the 128th is refused
      (#cmd("UFSMIG111E")); a path of 255 characters holds 127.],
    [A name], [59 characters in the source, the longest that format 1 has.],
    [Distinct owner and group names], [4,096 (#cmd("UFSMIG110E")).],
    [Lines of one table of ids], [65,536 (#cmd("UFSMIG028E")).],
    [The largest id], [99,999,999 (#cmd("UFSMIG124E")).],
    [The target's #cmd("/etc/passwd") or #cmd("/etc/group")], [1 MB each
      (#cmd("UFSMIG104W")).],
    [A line of #cmd("PASSWD") or #cmd("GROUP")], [1,023 characters are read.],
    [A time], [2038-01-19 03:14:07 UTC (@ref-migr-times)],
  )
]

== Messages and Streams <ref-migr-streams>

#idx("UFSMIGR", "SYSPRINT and SYSTERM")
The program writes to two places. The report and every message go to
#cmd("SYSPRINT"). An error (an #cmd("E") message) and the warning
#cmd("UFSMIG009W") also go to #cmd("SYSTERM"), so that the listing of the job holds the
reason, and #cmd("SYSTERM") holds nothing else. The other warnings go to
#cmd("SYSPRINT") only.

#cmd("QUIET") suppresses the informational messages that the walk and the checks
issue (#cmd("UFSMIG010I"), #cmd("UFSMIG090I"), #cmd("UFSMIG115I"),
#cmd("UFSMIG123I"), #cmd("UFSMIG140I") and #cmd("UFSMIG151I")). It does not suppress
a warning or an error, and not the three lines that end a conversion,
#cmd("UFSMIG160I") to #cmd("UFSMIG162I"). #cmd("UFSMIG099I") is issued with
#cmd("VERBOSE") only, and then also with #cmd("QUIET").

#screen(raw(read("../ex/ref-migr/quiet.txt")))

#cmd("VERBOSE") adds a line for each directory made, and the line with the return
code:

#screen(raw(read("../ex/ref-migr/verbose.txt")))

The lines of an error of the statements and of the job step (the numbers 009 to
028) are written when they are found, and so can come before the banner. The messages
of the numbers 100 and up are written in the order of the run
(@ref-migr-order).

== Return Codes <ref-migr-rc>

#idx("UFSMIGR", "return codes")
#tab(caption: [Return codes of UFSMIGR])[
  #table(columns: (0.6in, 1fr),
    [Code], [Meaning],
    [0], [Converted, or, with #cmd("CHECK"), the conversion would go through. Nothing
      was left out.],
    [4], [Converted (or, with #cmd("CHECK"), would go through), and the report names objects
      that were left out (#cmd("UFSMIG113W")) or times that were cut
      (#cmd("UFSMIG116W")). Also the return code of #cmd("HELP").],
    [8], [Refused, and nothing was written: a statement error, a SOURCE that is not
      a disk of format 1, a TARGET that is not an empty disk of format 2 or has another
      block size, a line of #cmd("PASSWD") or #cmd("GROUP") that is no entry, a name without an
      entry, a collision in #cmd("/etc"), a target without the inodes or the room, or a DD
      that cannot be opened for input.],
    [12], [A read or a write failed, or the program had no storage. The old disk is
      never touched. What it means for the target depends on where the run was
      (below).],
  )
]

*Return code 12 from the plan leaves the target as it was.* When the program fails
before the copy, for example on a record of the source that cannot be read, on a
directory that it meets twice, or for lack of storage (#cmd("UFSMIG023E"),
#cmd("UFSMIG028E"), #cmd("UFSMIG100E"), #cmd("UFSMIG110E"), or #cmd("UFSMIG111E")
without #cmd("UFSMIG152E") after it), the target was only read. The same holds when
the copy cannot open the target again (#cmd("UFSMIG021E ... FOR UPDATE")) or mount it
for writing (#cmd("UFSMIG026E ... FOR WRITING")): nothing was copied, and
#cmd("UFSMIG152E") does not follow. Correct the cause and
run again; the target does not need a new #cmd("UFSFMT").

*Return code 12 from the copy needs a new #cmd("UFSFMT").* A copy that failed
says so with #cmd("UFSMIG152E THE TARGET IS INCOMPLETE AND NOT CLEAN, FORMAT IT AGAIN"), also when only the last write fails, that of the superblock that marks
the disk clean. It says so, too, when a read or a write of the target failed at
any time during the copy, or a work buffer for the target could not be had,
although the copy went on. A copy whose counts differ from the plan's says so with
#cmd("UFSMIG153E"). In both cases the target was written to, and it is not a disk
to use. A block of a file that
cannot be read, or a block pointer of a file outside the volume, ends the copy this
way (#cmd("UFSMIG111E") with the path of the file), because #cmd("CHECK") does not
read the data of the files. Format
it again with #cmd("FORCE"), and run again. The source is never touched.

The end of the copy is #cmd("UFSMIG160I") with return code 0 or 4. A target of a
run that did not reach it, whatever the reason, is not a disk to use.

== Examples <ref-migr-examples>

The messages of the refusals of the data sets and of the statements are in
@apx-messages-migr. A disk with a block size that is not 4096 is refused
before anything is read from it:

#screen(raw(read("../ex/ref-migr/err-blksize.txt")))

A job without the #cmd("TARGET") DD cannot open it:

#screen(raw(read("../ex/ref-migr/err-notarget.txt")))
