#import "../bookmaster/bookmaster.typ": *

= Creating Disks <ug-disks>

#idx("disk")
#idx("UFSFMT")
Every file system of UFSD lives in one BDAM data set. UFSD does not
allocate or format a data set, so each one must exist and be formatted
before it is named in the configuration. The utility #cmd("UFSFMT") formats
a data set that already exists. It runs as a batch job on MVS, needs nothing
to be uploaded, and writes a file system with a root directory. On a disk of
format 2 the root holds the two files that map a user ID to numbers
(@ug-disks-owner).

The sample library has a complete job, #cmd("UFSD.SAMPLIB(UFSFMT)"). It
allocates the data set and formats it in two steps. This chapter explains
the two steps. The statements and messages of #cmd("UFSFMT") are in the
_UFSD Reference_.

#cmd("UFSFMT") writes one of two formats. *Format 2* is the file system UFS of
4.4BSD (UFS1). From release 2.0.0 it is what #cmd("UFSFMT") writes unless the
control statements say #cmd("FORMAT 1"), and it is the only format that
UFSD 2.0.0 mounts. *Format 1* is the V7 layout of the earlier releases.
#cmd("UFSFMT") still writes it when it is told #cmd("FORMAT 1"), but UFSD
refuses to mount a disk of format 1, as the root of the server and as a mount
(@ug-disks-format1, @ug-config-f1). The root of the server is a disk of format 2
like every other.

#note[*Upgrading.* A job for an earlier release that has no #cmd("FORMAT")
statement now formats format 2. #cmd("OWNER") and #cmd("GROUP") of such a job do
not stop it: they name the user and the group of the files #cmd("/etc/passwd") and
#cmd("/etc/group") that the job writes on the disk (@ug-disks-owner). Put
#cmd("FORMAT 1") in front of the statements to get the old result, a disk that
UFSD 2.0.0 does not mount.]

The chapter plans the space and formats a disk of format 2 first
(@ug-disks-space to @ug-disks-format-f2). @ug-disks-format1 is about the disk of
format 1 that #cmd("UFSFMT") writes on request, @ug-disks-f2 about what UFSD
does with a disk, and @ug-disks-convert about a disk of format 1 that you
already have.

== Planning the Space <ug-disks-space>

#idx("space planning")
#idx("inode")
A file system is a number of blocks. UFSD mounts a disk of format 2, so the
plan of a disk of format 2 comes first. The plan of a disk of format 1, which
#cmd("UFSFMT") writes on request and UFSD does not mount, is at the end of the
section.

=== Planning a Disk of Format 2 <ug-disks-space-f2>

#idx("space planning", "format 2")
A disk of format 2 is made of cylinders of 1 MB, and the cylinders are grouped
into cylinder groups of 16 MB unless #cmd("GROUPSIZE") says otherwise. Every
group has its own inodes. At the defaults there is one inode for each 8192
bytes of a group, which is 2048 inodes in a group of 16 MB, and the inode table
is made for the whole group even when the disk is smaller. The smallest disk is
one cylinder, which is 256 blocks of 4096 bytes; a data set of fewer blocks is
refused with #cmd("UFSFMT27E"). The file system is a whole number of cylinders,
so a data set that is not one is formatted without its last blocks, and
#cmd("UFSFMT92I") says how many. These figures are those that #cmd("UFSFMT")
reported for data sets of the sizes below, at the block size 4096 and with the
defaults of every statement:

#tab(caption: [Space planning at block size 4096, format 2, defaults])[
  #table(columns: (auto, auto, auto, auto, auto),
    [Blocks], [Raw size], [Groups], [Inodes], [Data blocks],
    [256], [1.00 MB], [1], [2048], [184],
    [512], [2.00 MB], [1], [2048], [440],
    [1280], [5.00 MB], [1], [2048], [1208],
    [2560], [10.00 MB], [1], [2048], [2488],
    [5120], [20.00 MB], [2], [4096], [4981],
    [12800], [50.00 MB], [4], [8192], [12527],
  )
]

Three of the inodes are not free: the first two are reserved and the third is
the root directory. The rules behind the figures, and what #cmd("INODES"),
#cmd("FRAGSIZE") and #cmd("GROUPSIZE") change, are in the _UFSD Reference_
(chapter "The UFSFMT Utility", section "Geometry").

A root disk holds only the directories that serve as mount points, so one
cylinder of 256 blocks is enough. The size of a file is limited by the block
size and by the disk (@ug-intro-limits).

=== Planning a Disk of Format 1 <ug-disks-space-f1>

#idx("space planning", "format 1")
#idx("inode")
UFSD does not mount a disk of format 1 (@ug-disks-format1). This section is for
the disk that #cmd("UFSFMT") writes when it is told #cmd("FORMAT 1"). A file
system is a number of blocks. The block size is 4096 bytes unless you choose
another one. The blocks of format 1 are used like this:

- block 0 is the boot block, which makes the data set a file system;
- block 1 is the superblock;
- the next blocks are the inode list: one inode of 128 bytes for every file
  and every directory;
- all the rest are data blocks, and one of them holds the root directory.

The number of inodes is fixed when the disk is formatted. It cannot grow
afterwards. It follows from the statement #cmd("INODES"), which is not a
percentage of the disk: it is a percentage of the blocks that would be
needed to index everything. At the block size 4096 the default of 10.0
gives about one inode for every 10 blocks, so one file for every 40 KB. The inode list is never shorter than two blocks.
Therefore at the defaults a disk of up to 799 blocks (3.1 MB at the block
size 4096) holds at most 62 files, however much space is free. A directory takes an
inode, too.

This is the planning table from the job, for the block size 4096 and
#cmd("INODES 10.0"):

#tab(caption: [Space planning at block size 4096 and INODES 10.0])[
  #table(columns: (auto, auto, auto, auto, auto, 1fr),
    [Blocks], [Raw size], [Inode blocks], [Files], [Usable], [Use],
    [64], [0.25 MB], [2], [62], [0.23 MB], [],
    [128], [0.50 MB], [2], [62], [0.48 MB], [],
    [256], [1.00 MB], [2], [62], [0.98 MB], [Root disk],
    [512], [2.00 MB], [2], [62], [1.98 MB], [],
    [1280], [5.00 MB], [4], [126], [4.97 MB], [User home],
    [2560], [10.00 MB], [8], [254], [9.96 MB], [Web content],
    [5120], [20.00 MB], [16], [510], [19.93 MB], [],
    [12800], [50.00 MB], [40], [1278], [49.83 MB], [],
  )
]

#cmd("UFSFMT") refuses an extent of 1048576 blocks or more (4 GB at the block
size 4096).

== Allocating the Data Set <ug-disks-alloc>

#idx("allocation")
The first step of the job allocates the data set:

#screen(```
//ALLOC    EXEC PGM=IEFBR14
//DISKFILE DD  DSN=IBMUSER.UFSHOME,DISP=(NEW,CATLG),
//             UNIT=SYSDA,SPACE=(4096,1280),
//             DCB=(DSORG=PS,RECFM=U,BLKSIZE=4096)
```)

#tab(caption: [The allocation of a UFS data set])[
  #table(columns: (1.2in, 1.2in, 1fr),
    [Parameter], [Value], [Notes],
    [#cmd("DSORG")], [#cmd("PS")], [Physical sequential. UFSD reads and writes
      it with BDAM.],
    [#cmd("RECFM")], [#cmd("U")], [Undefined record format.],
    [#cmd("BLKSIZE")], [#cmd("4096")], [Must be the same as the #cmd("BLKSIZE")
      statement of the format step. UFSD takes the block size of the data set from
      the data set label when it mounts the disk, not from the disk itself. If
      the two differ, the mount fails with #cmd("UFSD124E").],
    [Space], [blocks], [The primary quantity only.],
  )
]

On a system with RAKF, look at the name before you allocate: the user under
which UFSD runs must be allowed to update the data set (@ug-install-rakf).

*Give a primary quantity and no secondary one.* #cmd("UFSFMT") sizes the file
system by writing zero blocks into the primary extent until it is full, and
that count is the size of the file system. Blocks in a secondary extent would
never be formatted and never be reachable.

MVS rounds an allocation up to a track boundary, so the disk usually ends
up a little larger than asked. #cmd("UFSFMT") formats what the primary
extent holds and reports the true count in #cmd("UFSFMT26I"). At the block
size 4096 a track holds 4 blocks on a 3350, 10 on a 3380 and 12 on a 3390.

== Formatting <ug-disks-format>

#idx("format")
The second step runs the utility. The step below is that of the sample library
with the numbers of the owner and the group of the root directory changed: it
names no #cmd("FORMAT"), so the format is 2, and the sample gives #cmd("UID 0")
and #cmd("GID 0"):

#screen(```
//FORMAT   EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=IBMUSER.UFSHOME
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSUDUMP DD  SYSOUT=*
//SYSIN    DD  *
   /* UFS370 filesystem for IBMUSER, mounted at /u/ibmuser */
   BLKSIZE  4096
   UID      1001
   GID      100
/*
```)

The data set must be allocated with #cmd("DISP=OLD"). #cmd("UFSFMT") refuses a
#cmd("DISP=SHR") allocation with #cmd("UFSFMT25E"), rather than wipe a data
set that another job may be reading. UFSD itself mounts a #cmd("DISP=SHR")
disk read only.

The control statements are read from #cmd("SYSIN") and from nowhere else.
#cmd("PARM=") is not supported and gives #cmd("UFSFMT09W"). A keyword may appear
once. A repeated keyword is an error (#cmd("UFSFMT12E")) and no silent
override. #cmd("SYSIN") may be omitted or be #cmd("DUMMY")\; then every default
applies, and the report shows what they were. Comments are written between
#cmd("/*") and #cmd("*/"). They must not start in column 1 of an instream
#cmd("SYSIN"), because that ends the input. Columns 73 to 80 are ignored.

#tab(caption: [The control statements of UFSFMT])[
  #table(columns: (1in, 1.6in, 0.8in, 1fr),
    [Keyword], [Value], [Default], [Meaning],
    [#cmd("FORMAT")], [1 or 2], [2], [The format to write.],
    [#cmd("BLKSIZE")], [a power of two, 512 to 8192 (format 2: 4096 or 8192)], [4096], [The block size.],
    [#cmd("DDNAME")], [a DD name], [#cmd("DISKFILE")], [The DD statement of the data set to format.],
    [#cmd("INODES")], [1.0 to 50.0], [format 1: 10.0], [Format 1: percent of the blocks needed to index everything. Format 2: percent of the space for inodes, one inode for each 8192 bytes when not given.],
    [#cmd("OWNER")], [1 to 8 characters], [none], [Format 1: the owner of the root directory. Format 2: the name of #cmd("UID") in #cmd("/etc/passwd") (@ug-disks-owner).],
    [#cmd("GROUP")], [1 to 8 characters], [none], [Format 1: the group of the root directory. Format 2: the name of #cmd("GID") in #cmd("/etc/group").],
    [#cmd("UID"), #cmd("GID")], [0 to 4294967294], [0], [Format 2 only. The numbers of the owner and the group of the root directory.],
    [#cmd("FRAGSIZE")], [a power of two from 512], [1024], [Format 2 only. The size of a fragment.],
    [#cmd("GROUPSIZE")], [1 to 64], [16], [Format 2 only. The size of a cylinder group in MB.],
    [#cmd("FORCE")], [], [off], [Overwrite an existing file system.],
    [#cmd("QUIET")], [], [off], [Suppress the messages and the report.],
    [#cmd("VERBOSE")], [], [off], [Extra messages for each phase.],
    [#cmd("HELP")], [], [], [Print the help text and stop.],
  )
]

The return code is 0 when the data set was formatted, 4 when #cmd("HELP") was
asked for (nothing was written), and 8 when the format did not complete.

A disk of format 2 keeps its free space in a map for each cylinder group. The
disk is ready to be mounted when the job ends. #cmd("UFSFMT") writes the
superblock with the mark *clean* (@ug-disks-f2-clean).

=== Owner and Group <ug-disks-owner>

#idx("owner")
The root directory of a disk of format 2 has an owner and a group, and both are
numbers. #cmd("UID") and #cmd("GID") give them, and both are 0 when not given.
From release 2.0.0 they are the owner and the group of the root directory in
the sense of Unix. The root directory has the mode #cmd("rwxr-xr-x"), so only
that user may make a file or a directory in it, and the others may list it
(@ug-config-perm). They do not decide on the #cmd("OWNER()") of the
#cmd("MOUNT") statement, which limits who may write to the mount at all
(@ug-config-access).

#cmd("OWNER") and #cmd("GROUP") give names, which is what a disk of format 1
stores in its root directory. A disk of format 2 stores no names, and
#cmd("UFSFMT") uses the two names for the files that it writes on every disk of
format 2: #cmd("/etc/passwd") and #cmd("/etc/group"), the files that map a user ID
to numbers (@ug-config-identity). They hold #cmd("root") and #cmd("nobody"), and
the user #cmd("OWNER") with the numbers #cmd("UID") and #cmd("GID"), and the
group #cmd("GROUP") with the number #cmd("GID") (@ug-config-idsetup has an
example). A name is 1 to 8 letters, digits, #cmd("@"), #cmd("#") or #cmd("$"), the first not
a digit, and #cmd("UFSFMT") writes it in upper case. Without #cmd("UID") the owner
gets the number 0, the number of #cmd("root"). #cmd("UID"), #cmd("GID"),
#cmd("FRAGSIZE") and #cmd("GROUPSIZE") are statements of format 2 only, and with
#cmd("FORMAT 1") they are refused (@ug-disks-format-f2).

UFSD compares the owner stored in the root directory with the #cmd("OWNER()")
of the mount only when both are numbers or both are names. A number is not a
user ID, so a mount with #cmd("OWNER(IBMUSER)") of a disk that was formatted
with the default #cmd("UID 0") gets no message. #cmd("OWNER()") of the
statement is what counts in every case (@ug-config-access).

== Reformat Protection <ug-disks-protect>

#idx("FORCE")
#cmd("UFSFMT") reads the data set before it writes anything. If the data set
already holds a UFS file system, of format 1 or of format 2, the job stops with
return code 8 and describes what it found. These lines go to #cmd("SYSTERM"). The
first example is a disk of format 1. The message names the format, and a disk of
format 1 also has the time of its creation:

#screen(raw(read("../ex/ug-disks/format-refused.txt")))

A disk of format 2 gives its size and no creation time:

#screen(raw(read("../ex/ug-disks/format-refused-f2.txt")))

Add #cmd("FORCE") to the control statements to overwrite it. The format that is
written is the one the statements ask for, whatever was there: #cmd("FORCE")
with the default over a disk of format 1 gives a disk of format 2. There is no
undo: the first phase of the format zeroes the whole extent. A forced format
still describes what it replaced, so the job log records it:

#screen(raw(read("../ex/ug-disks/format-force.txt")))

The check reads the disk and not the catalog. Therefore a data set that you
have just allocated can trigger it, too: deleting a data set frees its tracks
without erasing them, and a new data set on the same tracks still has the
old boot block under it. #cmd("UFSFMT05E") on a new data set means that the
space was used before and nothing is wrong. Specify #cmd("FORCE"). The check
is best effort: on a data set that has never been written, reading block 0
fails and the format goes on, which is the case with nothing to protect.
The check is also skipped when the block size of the data set is outside the
range 512 to 8192, for instance 0 or 32760: then an existing file
system is overwritten without #cmd("FORCE"). Give the same #cmd("BLKSIZE") in
the allocation as in the format step. A disk of format 2 is found only in a data
set with a block size of 4096 or more.

== The Report <ug-disks-report>

#idx("report")
The report goes to #cmd("SYSPRINT"). It says which format was written, and it
ends with the #cmd("MOUNT") statement for the configuration. The example is the
report of a data set that was allocated with 1024 blocks of 4096 bytes (4 MB)
and formatted by a step with no statement at all (#cmd("SYSIN DD DUMMY"), so
every default applies):

#screen(```
//FORMAT   EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=IBMUSER.DOC.HOME
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  DUMMY
```)

The example was recorded with a build of the source tree that became release
2.0.0, and the banner of that build reads 2.0.0-dev. The release prints its
own version in the first line. The block size is 4096, the fragment size 1024,
and a cylinder group is 16 MB. The root directory belongs to the numbers 0
and 0:

#screen(raw(read("../ex/ug-disks/format2-report.txt")))

#cmd("UFSFMT72I") says that the job wrote #cmd("/etc/passwd") and #cmd("/etc/group")
(@ug-disks-owner). They take three of the inodes, and the report counts them: 2042 of
2048 inodes are free, where a disk without the files would have 2045.

The line #cmd("UFSFMT91I") asks for #cmd("MODE(RO)"), whatever the disk is for.
UFSD mounts a disk read/write when the statement says #cmd("MODE(RW)")
(@ug-disks-f2-mount), so change the line to #cmd("MODE(RW)") for a disk that
clients write to. The line has no #cmd("OWNER()"). A mount without
#cmd("OWNER()") means that any user can write to the disk, and an empty
#cmd("OWNER()") would be a syntax error to the parser. Add #cmd("OWNER()") to
the line when only one user is to write (@ug-config-access).

The job log of the format step contains the system message
#cmd("IEC031I D37-04") with the name of the data set, although the step ends
with the return code 0. It is expected. #cmd("UFSFMT") finds the size of the
data set by writing until the extent is full, and the system reports the end of
the extent (@ug-disks-alloc). Do not mistake it for an error.

The messages of the utility go to two places. The report and the progress
messages go to #cmd("SYSPRINT"). Warnings and errors go to #cmd("SYSTERM"),
and #cmd("QUIET") never suppresses them. Mind the case: the messages of
#cmd("SYSTERM") are in upper case, except the lines that describe an existing
file system (#cmd("UFSFMT06I") and #cmd("UFSFMT07I")), and the messages of
#cmd("SYSPRINT") are in mixed case. The whole list is in the appendix of the
_UFSD Reference_.

== Control Statements and Refusals <ug-disks-format-f2>

#idx("format 2", "formatting")
#idx("FORMAT", "UFSFMT")
This section applies to release 2.0.0 and later. #cmd("UFSFMT") formats a disk of
format 2 when the control statements do not say #cmd("FORMAT 1"). The data set is
allocated as in @ug-disks-alloc.

The statements #cmd("UID") and #cmd("GID") set the numbers of the owner and
the group of the root directory. #cmd("FRAGSIZE") and #cmd("GROUPSIZE") change
the fragment size and the size of a cylinder group, and #cmd("INODES") the
number of inodes (@ug-disks-space-f2 and the _UFSD Reference_, chapter "The
UFSFMT Utility"). The names of the root directory of a disk that
#cmd("UFSFMT") writes are in EBCDIC, as UFSD compares them (@ug-disks-f2-see).

=== When the Job Is Refused <ug-disks-format-f2-refused>

#idx("UFSFMT104E")
#idx("UFSFMT105E")
#cmd("UFSFMT") reads the whole of #cmd("SYSIN") before it decides what to do.
If a statement does not belong to the format, or the layout cannot be written,
the job ends with the return code 8 and #cmd("UFSFMT15E"), and *nothing is
written*: the data set is as it was. The messages go to #cmd("SYSTERM"). A line
of #cmd("SYSTERM") has room for about 130 characters, and a longer message
continues on the next line.

A data set that would get more than 240 groups is refused in the same way, with
the third text of #cmd("UFSFMT105E"): UFSD mounts at most 240 groups, and the
size of the data set decides how many there are. #cmd("UFSFMT") reads the data
set to find out, and writes nothing, so a file system that was on it is still
there. The run ends with the return code 8, without #cmd("UFSFMT15E"). At the
defaults (groups of 16 MB) that is a data set of more than 3840 MB. Give the
#cmd("GROUPSIZE") that the message names, or a larger one, and run the job
again. The Reference has the message (the appendix "Messages") and the limits
(the chapter "The UFSFMT Utility").

#cmd("UID"), #cmd("GID"), #cmd("FRAGSIZE") and #cmd("GROUPSIZE") are statements of
format 2. A job that has one of them together with #cmd("FORMAT 1") is refused, one
message for each statement:

#screen(raw(read("../ex/ug-disks/format-wrongfmt.txt")))

Take the statements away, or give #cmd("FORMAT 2") (it is the default), for a disk
that UFSD 2.0.0 mounts. (With #cmd("FORMAT 1") the statements #cmd("OWNER") and
#cmd("GROUP") are accepted, and the disk is one that UFSD 2.0.0 refuses,
@ug-disks-format1.)

A layout that cannot be written is refused with a message that says why and what
to change. The example is a group of 32 MB at the defaults. Its group block
would need 5120 bytes, and a group block is limited to one block of 4096:

#screen(raw(read("../ex/ug-disks/format-layout.txt")))

A block size other than 4096 or 8192, a fragment size that does not fit and a
group size that is out of range are refused in the same way (#cmd("UFSFMT01E"),
#cmd("UFSFMT102E"), #cmd("UFSFMT103E")).

Only the size of the data set is not known until the fill phase has run, apart
from the question whether it is too big (above). A data set that is too small for one cylinder of 1 MB and its tables is refused after
the fill, and the extent has been zeroed by then:

#screen(raw(read("../ex/ug-disks/format-toosmall.txt")))

== Formatting a Disk of Format 1 <ug-disks-format1>

#idx("format 1")
#idx("format 1", "formatting")
#idx("UFSD041E")
#cmd("UFSFMT") writes a disk of format 1 when the control statements say
#cmd("FORMAT 1"). UFSD 2.0.0 does not mount such a disk. It answers
#cmd("UFSD041E") and does not write to it (@ug-config-f1), at the start as the
root or as a mount of the member, and at the console command #cmd("MOUNT")
(@ug-ops-f1). The space of such a disk is planned as in
@ug-disks-space-f1. The step below formats a data set of 256 blocks as format 1,
for the owner HERC01 and the group ADMIN:

#screen(```
//FORMAT   EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=IBMUSER.DOC.F1
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   FORMAT   1
   OWNER    HERC01
   GROUP    ADMIN
/*
```)

The report says what the second line says: the format was asked for, and UFSD
2.0.0 does not mount it. The banner of the build that wrote this report reads
2.0.0-dev.

#screen(raw(read("../ex/ug-disks/format-report.txt")))

#cmd("OWNER") and #cmd("GROUP") are statements of format 1 (@ug-disks-owner).
Without them the root directory of the disk has no owner, and the report shows
#cmd("(none)"). The #cmd("MOUNT") line of the report carries #cmd("OWNER()")
when the disk was formatted with an #cmd("OWNER"). UFSD refuses a mount of the
disk all the same. #cmd("INODES") of format 1 is a percentage of the blocks that
would be needed to index everything (@ug-disks-space-f1), and #cmd("BLKSIZE") may
be any power of two from 512 to 8192.

The second line names UFSMIGR, the program that converts a disk of format 1 to
format 2 on MVS (@ug-disks-migr). @ug-disks-convert-host describes the host
tool #cmd("ufsd-utils"), which does the same from a copy of the data set.

A disk of format 1 that is formatted again with #cmd("FORCE") and no #cmd("FORMAT")
statement becomes a disk of format 2 (@ug-disks-protect).

== Disks Made on a Host <ug-disks-host>

If a disk should arrive with files on it, the tool #cmd("ufsd-utils") (a separate project,
mvslovers/ufsd-utils) builds an image on a host, fills it with files and
uploads it as a data set. From its release 2.0.0 it writes format 2 unless it is
told #cmd("--format 1"), and it converts a disk of format 1 into format 2
(@ug-disks-convert). UFSD 2.0.0 mounts a disk of format 2 only, so use the
default. The workflow is described in the User's Guide of #cmd("ufsd-utils")
and not in this book. A disk of format 2, which a host tool writes in the form
of 4.4BSD, is the subject of the next section.

#idx("ufsd-utils")

== Disks of Format 2 <ug-disks-f2>

#idx("format 2")
#idx("UFS1")
#idx("disk", "format 2")
This section applies to release 2.0.0 and later. UFSD mounts one format of file
system. *Format 2* is the file system UFS of 4.4BSD (also called UFS1), with the
numbers in big-endian order, blocks of 4096 bytes cut into fragments, and names
of up to 255 characters. #cmd("UFSFMT") writes it (@ug-disks-report), and a
host tool can write an image of it. UFSD mounts a disk of format 2 and *reads
and writes* it: it looks names up, lists directories, reads files and symbolic
links, reports the totals, and, when the mount is read/write, creates, writes,
shortens and removes files and directories, renames them, makes links and
symbolic links, and sets times. A disk can be written only if it fits what UFSD
keeps in storage for it (@ug-disks-f2-mount); UFSD mounts a disk that does not
fit read only.

*Format 1* is the format of the earlier releases, which #cmd("UFSFMT") writes
only with #cmd("FORMAT 1") (@ug-disks-format1). UFSD refuses it with
#cmd("UFSD041E") and never writes to it (@ug-config-f1). A disk of format 1 is
converted to format 2, on MVS with UFSMIGR or on a host (@ug-disks-convert).

UFSD finds the format by itself when it mounts the data set. The boot block of
format 1 is looked for first, so that a disk of format 1 can be named, and then
the magic number of UFS1. A data set that is neither is refused with
#cmd("UFSD044E"), and the message shows what UFSD found there
(@ug-install-trouble).

#note[Releases before 2.0.0 do not know format 2. They look at the boot block
only and refuse a data set of format 2 with #cmd("UFSD044E"). They do not
write to it. As a mount, UFSD goes on with its other disks. As the root, UFSD
issues #cmd("UFSD061E") and ends with return code 8.]

=== What the Data Set Must Be <ug-disks-f2-ds>

#idx("format 2", "data set")
The data set is allocated as in @ug-disks-alloc: physical sequential, record
format U, and a block size that is the block size of the file system, written
byte for byte. UFSD takes the block size of the data set from its
label. It accepts the disk only if the superblock agrees with it. UFSD refuses
the disk (#cmd("UFSD124E")) if one of these holds:

- the magic number or the form of the inodes of the superblock is not that of
  UFS1 with 32-bit user and group numbers (the inode format 2);
- the block size of the file system is not the block size of the data set, or it
  is less than 4096 or not a power of two;
- the fragment size is not the block size divided by 1, 2, 4 or 8, or it is less
  than 512 bytes;
- the number of inodes in a block is not the block size divided by 128;
- the number of cylinder groups, of inodes in a group or of fragments in a group
  is 0, or the number of cylinder groups is more than 240 or not the number that
  the size of the file system gives\;
- the group block, the first block of inodes, the shift of the groups or the
  number of fragments in a group is not a multiple of the number of fragments in
  a block (the group block, the inode table and every group must start on a
  block boundary)\;
- the parts of a cylinder group do not lie inside it in their order (copy of the
  superblock, group block, inode table, data), or the summaries of the groups
  lie over them or outside the file system\;
- the group block is larger than a block, or the superblock places the summaries of
  the groups at fragment 0 or gives them less than 16 bytes for each group, or gives
  0 sectors or 0 cylinders for a group\;
- the file system has more than 16,777,216 blocks, or another value of the
  superblock is one that no file system has\;
- the superblock or the summaries of the groups cannot be read.

UFSD writes nothing to a disk that it refuses.

The data set must also hold the whole file system. When the last block of the
file system cannot be read, the disk is not mounted read/write
(#cmd("UFSD186E"), @ug-ops-mount).

UFSD cannot read the inode of a file of 4 GB or more. A call that needs the
inode gets 52 (IO). The Reference has the checks in full (the chapter "Limits
and Disk Format").

An image from a host is loaded as described here. A disk that #cmd("UFSFMT")
wrote is a data set already, and needs no loading. Which host tool writes the
image is not UFSD's concern. The test images of UFSD
were made with the program #cmd("makefs") of NetBSD, which writes
big-endian UFS1 with 4096-byte blocks of 1024-byte fragments. How such an image
is made is the subject of that tool and is not repeated here.

=== Loading an Image <ug-disks-f2-load>

#idx("format 2", "loading an image")
UFSD reads the data set as it is, so the image must arrive without any
conversion of its bytes. A tool that writes a binary file into a data set of
record format U without changing the bytes does this. The session below uses #cmd("curl") against mvsMF
(mvsmf). The image is 8 MB, which is 2048 blocks of 4096 bytes. A track of the
3350 of the test system holds 4 of them, so the allocation asks for 516 tracks, a few
more than 512. Replace the user, the password and the address with your own.

#screen(raw(read("../ex/ug-disks/f2-load.txt")))

The first call allocated the data set and the second wrote the image into it.
The status 201 and 204 are those of mvsMF. Give a primary quantity and no
secondary one, as in @ug-disks-alloc.

=== Mounting It <ug-disks-f2-mount>

#idx("format 2", "mount")
A disk of format 2 is mounted like any other: with a #cmd("MOUNT") statement of
the member (@ug-config-member) or with the console command (@ug-ops-mount). The
statement of the example names the data set and the mount point and asks for
read/write:

#screen(```
MOUNT    DSN(IBMUSER.UFS1.IMAGE)  PATH(/f2)  MODE(RW)
```)

A disk of format 2 that #cmd("UFSFMT") formatted is mounted read/write, and
UFSD says nothing more than the #cmd("UFSD060I") of the mount. The example is
the disk of 4 MB of @ug-disks-report, named in the member by

#screen(```
MOUNT    DSN(IBMUSER.DOC.HOME)    PATH(/F2W)  MODE(RW)
```)

The messages of the start are:

#screen(raw(read("../ex/ug-disks/f2-rw-mount.txt")))

The three home disks were formatted with the default #cmd("UID 0") and are
mounted with an #cmd("OWNER()"). That gives no #cmd("UFSD125W")
(@ug-disks-owner). #cmd("MOUNT LIST") marks every disk with #cmd("FORMAT=2") and
shows the mode of the disk, here #cmd("RW") for #cmd("/F2W"):

#screen(raw(read("../ex/ug-disks/f2-rw-mount-list.txt")))

The disk gets its storage at the mount: a read/write mount of format 2 uses the
block buffers and the group buffers (@ug-config-blkbuf and @ug-config-cgbuf).
The first read/write mount of format 2 takes them, and the unmount of the last
one gives them back. A read only mount of format 2 takes none.

#idx("UFSD183W")
*Without storage for the buffers, a disk is mounted read only.* When a
read/write mount cannot get the storage for the block buffers or for the group
buffers, UFSD mounts the disk read only and does not change it. It says
#cmd("UFSD183W dsn: NOT ENOUGH STORAGE FOR THE DISK BUFFERS"), then
#cmd("UFSD164I"), then #cmd("UFSD060I") with the mode #cmd("RO"). For the root,
#cmd("UFSD060I") says #cmd("ROOT") as always, and #cmd("MOUNT LIST") shows
#cmd("RO"). Do not format the disk: nothing is wrong with it. Give the step of
UFSD a larger #cmd("REGION") (@ug-config-proc), or set smaller numbers for
#cmd("BLKBUF") and #cmd("CGBUF"), and start UFSD again. All three are read at
the start, so after a change of them it is not enough to mount the disk again.

*A disk that does not fit is mounted read only.* UFSD keeps a group of the
disk in one buffer of 4096 bytes and a block of the disk in one block buffer of
the same size. A disk for which that does not work is mounted read only, though
the mount asked for read/write, and UFSD says so with #cmd("UFSD164I") before it
reports the mount. This is the case when

- the block size of the disk is not 4096. #cmd("UFSFMT") formats a disk of
  8192 as well. UFSD reads it and does not write it\;
- the groups of the disk have maps for the free blocks in runs (cluster maps),
  which UFSD does not keep. The groups of a disk that #cmd("UFSFMT") wrote have
  none. The program #cmd("makefs") of NetBSD writes them unless it is told
  otherwise.

The disk of the examples in this chapter, which #cmd("makefs") wrote with the
maps, shows the second case. The example asks for read/write and gets read
only:

#screen(raw(read("../ex/ug-disks/f2-start.txt")))

#cmd("MOUNT LIST") shows the mode #cmd("RO") for it:

#screen(raw(read("../ex/ug-disks/f2-mount-list.txt")))

Ask for #cmd("MODE(RO)") when the disk is not to be written: the message is
then not issued. A mount that asked for read/write holds the data set with
#cmd("DISP=OLD") all the same, so that no other job can read it while UFSD has
it. A mount of mode read only holds it with #cmd("DISP=SHR")
(@ug-config-open).

#idx("UFSD164I", "damaged superblock")
#idx("superblock", "values that do not agree")
#idx("damaged disk", "mounted read only")
*A damaged disk can be mounted read only.* The superblock holds some values
twice. UFSD also mounts a disk read only, with #cmd("UFSD164I"), when one of
these holds:

- the cylinders of a group times the sectors of a cylinder are not the sectors
  of a group\;
- a group has more fragments than its group block has bits\;
- the inode table of a group does not end where the data of the group begins\;
- the size of the file system is not a whole number of blocks.

#cmd("UFSFMT") writes none of these, so on a disk that it formatted each of them
is damage. The message is the same as for the cases above, and UFSD does not say
which case it is. When a disk that #cmd("UFSFMT") formatted with blocks of 4096
bytes gets #cmd("UFSD164I") without #cmd("UFSD183W") or #cmd("UFSD181W") before
it, treat it as damaged:

+ Copy the files that you need off the disk, and check their content. On such a
  disk a read can give wrong data or an error, too.
+ Unmount the disk (for the root, stop UFSD) and check it with #cmd("UFSFSCK")
  and #cmd("CHECK") (@ug-recover-f2-check). #cmd("UFSFSCK") does not repair such
  a disk.
+ Restore the data set from a copy, or format it again, which destroys what is on
  it, and copy the files back.

A mount that asks for #cmd("MODE(RO)") says nothing about such a disk.

#idx("UFSD124E")
When the disk is refused, UFSD gives #cmd("UFSD124E"). The example is an image of 4096-byte blocks that was
written into a data set with blocks of 8192 bytes:

#screen(raw(read("../ex/ug-disks/f2-refused.txt")))

The mount fails, and UFSD releases the data set without writing to it. At the
start of the server, a child that is refused gives #cmd("UFSD123W") and the start
goes on without it.

#cmd("UFSD124E") alone does not mean that the disk is damaged. Do not format the
disk before you have ruled out these causes:

- *Storage.* The C library writes #cmd("Out of memory, bytes needed=n") and a
  traceback before #cmd("UFSD124E"). Give UFSD a larger #cmd("REGION")
  (@ug-config-proc), then stop UFSD and start it again. Nothing is wrong with
  the disk.
- *An input/output error.* #cmd("UFSD063E") comes before #cmd("UFSD124E"). Check
  the data set, its volume and the device.
- *The block size.* The data set does not have the block size of the disk, as in
  the example, or it has one below 4096 or not a power of two. Allocate a data
  set as @ug-disks-f2-ds says, and load the image into it again.
- *A disk that UFSD does not take.* An image from another system can be sound
  and still have more than 240 cylinder groups, more than 16 777 216 blocks, or
  inodes of the old form. Make the image again within these limits. UFSFMT does
  not format a disk of more than 240 groups. #cmd("UFSFSCK") with
  #cmd("CHECK") shows the number of groups (#cmd("UFSFSC100I")).

When none of these is the cause, check the disk with #cmd("UFSFSCK") and
#cmd("CHECK") (@ug-recover-f2-check). Treat a disk that UFSFMT formatted as
damaged only when #cmd("UFSFSCK") refuses its superblock too: it ends with
#cmd("UFSFSC150E") and a text about the superblock, the fragments or the
geometry. Then restore the data set from a copy, or format it again, which
destroys what is on it. A #cmd("UFSFSC150E") about storage, the block size or a
record that cannot be read does not say that the superblock is damaged.

=== The Clean Flag <ug-disks-f2-clean>

#idx("format 2", "clean flag")
#idx("fs_clean")
#idx("UFSD181W")
#idx("UFSD182W")
The superblock of a disk of format 2 has a flag that says whether the disk was
closed properly. #cmd("UFSFSCK") and #cmd("fsck_ffs") read it, and so does UFSD.

- When UFSD mounts the disk read/write, it sets the flag to *not clean* and
  writes the superblock at once. The flag stays so as long as the disk is
  mounted. When UFSD cannot write it, it mounts the disk read only instead and
  says #cmd("UFSD181W"), then #cmd("UFSD164I") (release 2.0.0 and later,
  @ug-recover-f2-io).
- When UFSD unmounts the disk or stops (#cmd("P UFSD") or
  #cmd("F UFSD,SHUTDOWN")), it first writes what it still holds for the disk.
  Only when every one of these writes went through, and nothing failed since
  the mount, does it set the flag to *clean* again, with a write of its own,
  and say #cmd("UFSD131I").
- From release 2.0.0, UFSD remembers until the unmount that a read or a write
  of the disk failed, or that a request got no storage for a work buffer. The
  unmount or the stop then writes what UFSD still holds, says #cmd("UFSD182W")
  in the place of #cmd("UFSD131I") and leaves the flag *not clean*: a change
  can be only half on the disk, however well the later writes went. This holds
  also when the request that failed only read, or had written nothing. The same
  happens when the unmount or the stop cannot free a removed file that is still
  open. Check the disk with #cmd("UFSFSCK") (@ug-recover-f2-io).
- The read of the last block at the mount (#cmd("UFSD187W")) is the one
  exception. A root disk that is too short can be marked clean again at the
  stop, so the mark does not say that the disk is complete.
- The root is written like a disk that is mounted read/write, although
  #cmd("MOUNT LIST") shows it as #cmd("RO"). It can get #cmd("UFSD182W") too.
- When a write of the unmount or of the stop fails, UFSD says #cmd("UFSD130W")
  and does not set the flag: the disk stays *not clean*
  (release 2.0.0 and later). Check it with #cmd("UFSFSCK") (@ug-recover-f2).
- An abend of the server, and a cancel, which ends in the abend path, do not set
  the flag: the disk stays *not clean* (release 2.0.0 and later). The abend path
  writes a superblock all the same and says #cmd("UFSD131I") for the disk, but
  for a disk of format 2 that message does not say that the disk is clean. What a
  request that was in progress had changed only in the caches is not written
  (@ug-recover-ends).
- If the server ends without running any shutdown, for instance when the system
  fails while the disk is mounted, the flag stays *not clean* too.
- A disk that was not clean at the mount stays not clean: UFSD puts back only
  what it set itself. A disk that was not clean is checked with #cmd("UFSFSCK")
  before it is trusted again (@ug-recover-f2).
- A mount read only does not write the flag, or anything else.

=== What a Program Sees <ug-disks-f2-see>

#idx("format 2", "names")
#idx("format 2", "owner and group")
A program reads and writes the files of a disk with the calls of
@ug-libufs (@ug-libufs-f2 and @ug-libufs-f2-write have programs). These things
are particular to the disk:

- *A disk that is mounted read only is not written.* Every call that would write
  answers 68 (ROFS): creating, removing and renaming a name, making a link or a
  symbolic link, and setting a time. A file opened for writing is refused with
  the same code (@ug-libufs-errors). This holds for a disk of mode #cmd("RO") and
  for a disk that got #cmd("UFSD164I"). #cmd("F UFSD,REBUILD") skips such a
  disk (#cmd("UFSD072I ... (READ-ONLY)")). A disk that is mounted read/write has
  no free list to rebuild: #cmd("REBUILD") skips it as well, with
  #cmd("UFSD072I REBUILD: SKIPPING ddname (FORMAT 2)"), and changes nothing
  (@ug-ops-rebuild). #cmd("UFSFSCK") checks the disk (@ug-recover-f2).
- *A name has up to 255 characters,* and a file or a directory with such a name
  can be made. Releases before 2.0.0 stopped at 59. A path still has at most 255 characters, so a file with a
  long name is reached through the directory it is in (@ug-libufs-f2).
- *The owner and the group are numbers.* The directory entry gives the owner and
  the group of the inode as a decimal number (#cmd("1000") and #cmd("100")). A
  number with more than eight digits shows as an empty name. UFSD does not map a
  number to a user ID, and it does not use it to allow or to refuse an access.
  A new file or directory gets the user ID and the group of the session, which
  are names, and the disk stores numbers. A name that consists of digits only,
  at most nine, is stored as that number. Any other name, such as #cmd("IBMUSER"),
  is stored as 0, the owner and the group of the root user. UFSD does not map a
  name to a number when it writes an inode: the uid of the identity of the
  session (@ug-config-identity) is not what it stores. The programs of
  @ug-libufs-f2-write ran as #cmd("IBMUSER"), and the objects that they made
  show 0 and 0.
- *The free space has a reserve.* The superblock holds a percentage of the disk,
  #cmd("minfree"), that a write may not use. A write that would take the free
  space below it fails with 44 (NOSPACE), as on a full disk, though blocks are
  still free. #cmd("UFSFMT") writes 5 per cent. On the disk of 952 data blocks of
  @ug-libufs-f2-write the write stopped with 47 blocks free. The call
  #cmd("ufs_statfs") shows the free blocks, with the reserve in them.
- *The names must be in EBCDIC.* UFSD compares a name with the bytes that a
  client sends, which are EBCDIC. A host tool such as #cmd("makefs") writes names in ASCII, and
  UFSD does not convert them. A file #cmd("hello.txt") that was made on the host
  is listed with the bytes #cmd("68 65 6C 6C 6F 2E 74 78 74"), and a program
  that asks for #cmd("\"hello.txt\"") does not find it. The same holds for the
  entries #cmd(".") and #cmd(".."). The images in the examples of this book
  were made with their names in EBCDIC. The tool #cmd("ufsd-utils") of release
  2.0.0 writes the names of a disk of format 2 in EBCDIC too, the two names
  #cmd(".") and #cmd("..") of every directory included (@ug-disks-convert).
  The two names of the root directory of a disk that #cmd("UFSFMT") formatted are
  written in EBCDIC, so such a disk lists them correctly. A host program that
  reads the data set as ASCII does not see them as dots. UFSD stores the name of
  a new file as it receives it, and a client sends EBCDIC, so a disk that UFSD
  wrote has EBCDIC names and dots in every directory it made.
  #cmd("fsck_ffs") does not accept them (@ug-recover-f2-host), and #cmd("UFSFSCK"),
  which runs on MVS, does.
- *The contents are what the disk holds.* UFSD does not convert the bytes of a
  file either, so a text file from a host is ASCII on MVS.
- *The times* of a file are those of its inode, with their fractions. UFSD gives
  them to a client in milliseconds.

The root of the server (the #cmd("ROOT") statement) is a disk of format 2 like
the others. A disk of format 1 as the root ends the start (@ug-config-f1).

== Converting a Disk of Format 1 <ug-disks-convert>

#idx("convert")
#idx("format 2", "converting a disk of format 1")
#idx("ufsd-utils", "convert")
#idx("UFSMIGR")
This section applies to release 2.0.0 and later. An upgrade does not change a
disk: a disk of format 1 stays format 1, and UFSD 2.0.0 refuses to mount it
(@ug-config-f1). The refusal names UFSMIGR. UFSD itself has no command that
changes the format of a disk, but two programs convert one into a new disk of
format 2:

- *UFSMIGR* runs on MVS, as a job step, from the load library of the release
  (@ug-disks-migr). It needs neither UFSD nor a host.
- *#cmd("ufsd-utils convert")* runs on a host, on a copy of the data set
  (@ug-disks-convert-host).

Both read the old disk and never write it, so you can go back to it
(@ug-disks-convert-back). Both keep the tree of directories, files, symbolic
links and hard links, every name and every byte of a file, the permission bits and
the times. What changes is what format 2 does differently. A disk of format 1 names
the owner and the group of a file, and a disk of format 2 numbers them
(@ug-disks-migr-names). Format 2 keeps a time as a number of seconds that ends on
19 January 2038, 03:14:07 UTC: a later time is set to that second.

=== Converting with UFSMIGR <ug-disks-migr>

#idx("UFSMIGR", "job")
#idx("UFSMIGR", "CHECK")
UFSMIGR is the load module #cmd("UFSMIGR") of #cmd("UFSD.LINKLIB"), and
#cmd("UFSD.SAMPLIB(UFSMIGR)") is a job for it. It copies the old disk into a new
data set that #cmd("UFSFMT") formatted as format 2, and it looks at everything
before it writes anything (it does not read the data of the files until the copy). It is not authorised, so the library need not be in the
APF list, and the job needs no more than a user who may read the old data set and
write the new one. The statements, the stages and the messages are described in the
_UFSD Reference_ (chapter 8, "The UFSMIGR Utility").

The session converts a disk of 5 MB that holds a small web site. Its owner is
#cmd("IBMUSER"), its group #cmd("STAFF"), and the directory #cmd("css") belongs
to another user, #cmd("ALICE"), of the group #cmd("DEV"). The old data set is
#cmd("IBMUSER.WEB.DISK"), the new one is #cmd("IBMUSER.WEB.DISK2").

+ *Free the data sets.* A job that asks for a data set that a server has mounted
  waits for it (#cmd("IEF099I")). UFSD 2.0.0 does not mount a disk of format 1, so it
  holds the old one only if it is mounted by a server of an earlier release:
  unmount it, or stop that server. The new data set is nobody's yet.
+ *Allocate and format the new disk.* The first two steps of the sample job do
  that. The data set must not exist, its record format is #cmd("U") and its block
  size 4096. #cmd("UID") and #cmd("GID") are numbers, and #cmd("OWNER") and
  #cmd("GROUP") are names, of the user of the disk. The size is yours: the new disk
  needs the inodes and the room for everything on the old one, and UFSMIGR says when
  it has not (@ug-disks-migr-trouble, @ug-disks-space-f2). The sample asks for 1280
  blocks, 5 MB.

  #screen(raw(read("../ex/ug-disks/migr-format-job.txt")))

  The report is that of @ug-disks-report. #cmd("UFSFMT72I") says what is on the
  new disk already: #cmd("/etc/passwd") and #cmd("/etc/group"), with root, nobody and
  the user #cmd("IBMUSER"), who has the numbers #cmd("UID") and #cmd("GID") of the
  job. UFSMIGR uses these two files (@ug-disks-migr-names).

  #screen(raw(read("../ex/ug-disks/migr-format.txt")))

  The banner of the build that wrote this report, and the banners of the
  reports below, read 2.0.0-dev.
+ *Run CHECK.* The step that converts is the next one. Run it with the statement
  #cmd("CHECK") first. #cmd("CHECK") does everything but the copy, changes nothing,
  and ends with return code 0 or 4 when the conversion would go through. Here the
  job has no names yet, only those that #cmd("UFSFMT") wrote:

  #screen(raw(read("../ex/ug-disks/migr-check-job.txt")))

  The old disk has files of #cmd("ALICE") and of the group #cmd("DEV"), and
  the new disk does not know them. UFSMIGR lists every such name, once, and ends
  with return code 8. Nothing was written, so the data set of the new disk is
  byte for byte as it was. The same lines are on #cmd("SYSTERM"), so that they are
  in the listing of the job.

  #screen(raw(read("../ex/ug-disks/migr-check-refused.txt")))
+ *Give the names.* A name of the old disk is looked up in the data sets
  #cmd("PASSWD") and #cmd("GROUP") of the job (@ug-disks-migr-names). The job gets
  two DD statements, with the lines of #cmd("ALICE") and of the groups. They go
  in front of #cmd("SYSPRINT"):

  #screen(raw(read("../ex/ug-disks/migr-names-job.txt")))

  Run it again. #cmd("CHECK") says that the conversion would go through. The line
  #cmd("UFSMIG115I") counts what the old disk holds: the directories (the root is
  not one), the files and their size, the symbolic links, and the further names that
  hard-linked files have.

  #screen(raw(read("../ex/ug-disks/migr-check-ok.txt")))
+ *Convert.* Take #cmd("CHECK") out of #cmd("SYSIN"), and submit the job again. With
  no statement in #cmd("SYSIN") the program converts. A run that writes needs
  #cmd("DISP=OLD") on #cmd("TARGET"), as in the job below: the program cannot tell a
  shared data set that a running server has mounted, and #cmd("DISP=OLD") keeps the
  server away from it. Only a run of #cmd("CHECK") may use #cmd("DISP=SHR"). The copy
  ends with the three lines #cmd("UFSMIG160I") to #cmd("UFSMIG162I") and return code 0:

  #screen(raw(read("../ex/ug-disks/migr-convert-job.txt")))

  #screen(raw(read("../ex/ug-disks/migr-run.txt")))

  The old disk is as it was: its data set was opened for input only. The program
  compared what it made with what it had counted, and the counts are those of
  #cmd("UFSMIG115I"). Return code 4 would say that objects were left out, or that
  times were cut. Return code 8 or 12 is in @ug-disks-migr-trouble. Run the job once.
  A second run finds files on the new disk, and refuses it (@ug-disks-migr-trouble).
+ *Check the new disk.* The report of UFSMIGR ends with the advice to run
  #cmd("UFSFSCK") on the new disk. The sample library has a job for it
  (@ug-recover-f2-check). It finds nothing to say about a disk that UFSMIGR wrote,
  and it changes nothing:

  #screen(raw(read("../ex/ug-disks/migr-fsck-job.txt")))

  #screen(raw(read("../ex/ug-disks/migr-fsck.txt")))
+ *Mount the new disk.* Name the new data set in the member of UFSD
  (@ug-config-member), or mount it with the console command (@ug-ops-mount). The
  example mounts it read/write on #cmd("/WEB2"):

  #screen(```
F UFSD,MOUNT DSN=IBMUSER.WEB.DISK2,PATH=/WEB2,MODE=RW,OWNER=IBMUSER
```)

  #screen(raw(read("../ex/ug-disks/migr-mount.txt")))

  The disk mounts without #cmd("UFSD164I"), as every disk that #cmd("UFSFMT")
  wrote. A program with the loop of @ug-libufs-f2-write (the program of
  @ug-recover-f2-lf, with the paths #cmd("/WEB2") and #cmd("/WEB2/css")) lists what
  the conversion made. The owners are numbers. #cmd("ALICE") and #cmd("DEV") have the
  numbers that the data sets of the job gave them, and the second name of
  #cmd("index.html") is the file #cmd("home-copy.html"). #cmd("etc") is the
  directory that #cmd("UFSFMT") made:

  #screen(raw(read("../ex/ug-disks/migr-ls.txt")))

The old data set is still there, unchanged. Keep it until you are sure that you
stay on release 2.0.0 or later (@ug-disks-convert-back).

==== What UFSMIGR Does With Names, Times and Other Objects <ug-disks-migr-names>

#idx("UFSMIGR", "owner and group")
#idx("passwd")
#idx("group")
A disk of format 1 stores the owner and the group of a file as names of up to 8
characters. A disk of format 2 stores numbers, and UFSD does not map a name to a
number. UFSMIGR does it by the rules of #cmd("ufsd-utils convert"):

- An *owner* is looked up in the user lines, and a *group* in the group lines. A
  group name that is not there is looked up as the name of a user, and takes that
  user's group number.
- *No name* is root, with the number 0.
- The case does not matter, and when a name stands in two lines, the first line
  counts. The lines of the data sets of the job come first, then those of the
  files #cmd("/etc/passwd") and #cmd("/etc/group") of the new disk, which
  #cmd("UFSFMT") wrote.
- The data sets are Unix text, one line a record: #cmd("name:x:uid:gid:comment:home:shell")
  for #cmd("PASSWD") and #cmd("name:x:gid:member,member") for #cmd("GROUP"). Lines
  that are blank or start with a hash sign are ignored. A line that is no entry stops
  the run, after all lines were read, with return code 8.
- A name that is in none of them stops the run, with the list that the session showed.
  The statement #cmd("NOBODY") makes the run go on: each such name becomes 65534, and
  the report says which.

The root directory of the old disk, and its directory #cmd("/etc") if it has one, give
their owner, group, permission bits and times to the root directory and to the
directory #cmd("/etc") of the new disk. So the owner of the root of the new disk is
the owner of the root of the old one, whatever #cmd("UID") and #cmd("GID") the job
that formatted it gave. A directory #cmd("/etc") of the old disk joins the one of
the new disk. A file #cmd("/etc/passwd") or #cmd("/etc/group") of the old disk would
replace the files that #cmd("UFSFMT") wrote, so UFSMIGR does not take it
(@ug-disks-migr-trouble).

A time after 19 January 2038 becomes that day, 03:14:07 UTC, and the report counts
the times that were cut (#cmd("UFSMIG116W")); the return code is 4. An object that is no
directory, no file and no symbolic link, a device or a pipe, is not converted, and
#cmd("UFSMIG113W") names it; the return code is 4 as well. The link counts are not
taken over from the old disk. A directory has 2 plus the number of its directories,
and a file has as many as it has names on the new disk.

==== When UFSMIGR Stops <ug-disks-migr-trouble>

#idx("UFSMIGR", "refusal")
UFSMIGR writes nothing until it has looked at everything. A refusal, return code 8,
leaves the data set of the new disk as it was, and #cmd("CHECK") finds every one of
them without writing:

#tab(caption: [What to do when UFSMIGR refuses])[
  #table(columns: (1.9in, 1fr),
    [The report says], [What to do],
    [#cmd("UFSMIG120E") and #cmd("UFSMIG121E"), then #cmd("UFSMIG122E")],
    [The old disk has owners or groups that the new disk does not know. Add them to
      #cmd("PASSWD") and #cmd("GROUP"), or give #cmd("NOBODY").],
    [#cmd("UFSMIG101E") and #cmd("UFSMIG102E")],
    [The new disk holds more than the #cmd("/etc") of #cmd("UFSFMT"): a conversion
      was run into it, or something else was. Format it again, with #cmd("FORCE"), and run
      the job once more.],
    [#cmd("UFSMIG130E") or #cmd("UFSMIG131E")],
    [The new disk has too few inodes, or too little room. Format a larger data set, or
      one with more inodes (the statement #cmd("INODES"), @ug-disks-space-f2).],
    [#cmd("UFSMIG112E") and #cmd("UFSMIG114E")],
    [The old disk has a file #cmd("/etc/passwd") or #cmd("/etc/group"), and
      #cmd("UFSFMT") wrote these two files on the new disk. UFSMIGR does not change
      the old disk. Take the file off it with a client of the release that mounts it
      (copy it elsewhere first if you need it), and run UFSMIGR again.],
    [#cmd("UFSMIG022E")], [The #cmd("SOURCE") is not a disk of format 1. A disk of format 2
      needs no conversion.],
    [#cmd("UFSMIG024E") or #cmd("UFSMIG025E")], [The #cmd("TARGET") must be a data set with the block
      size 4096 that #cmd("UFSFMT") formatted as format 2, and not a disk of format 1.],
  )
]

*Return code 12* says that a read or a write failed, or that there was no storage.
The old disk is never touched. If the report has #cmd("UFSMIG152E THE TARGET IS INCOMPLETE AND NOT CLEAN, FORMAT IT AGAIN") or #cmd("UFSMIG153E"), the copy had
begun, and the new disk is not one to use: format it again with #cmd("FORCE"), and
run the job again. Without these, the program only read the new disk, and it
needs no new #cmd("UFSFMT"). A block of a file that cannot be read shows only in the
copy, because #cmd("CHECK") does not read the data of the files: that run ends with
#cmd("UFSMIG111E") and the path of the file, #cmd("UFSMIG152E") follows, and the new
disk is formatted again. Ask for a larger region if the report says
#cmd("NO STORAGE"): the sample job asks for 2 MB.

=== Converting on a Host with ufsd-utils <ug-disks-convert-host>

#idx("ufsd-utils", "convert")
The tool #cmd("ufsd-utils") (@ug-disks-host) does the same from a copy of the data
set, from its release 2.0.0: #cmd("ufsd-utils convert") reads a disk of format 1,
as a file on a host, and writes a new file of format 2. The session shows a disk
of 10 MB with a few files. Its owner is #cmd("IBMUSER"), its group #cmd("STAFF").

+ *Free the data set.* A server holds a data set that it has mounted read/write
  with #cmd("DISP=OLD"), and a download of it fails (@ug-recover-f2). UFSD 2.0.0
  does not mount a disk of format 1, so it holds none. A server of an earlier
  release may still hold it: unmount the disk or stop that server first.
+ *Download the data set* without any conversion of its bytes, as in
  @ug-disks-f2-load. The tool shows the format of the file it finds:

  #screen(raw(read("../ex/ug-disks/conv-download.txt")))
+ *Write the files of the owners.* A disk of format 1 names the owner and the
  group of a file. A disk of format 2 numbers them, and UFSD does not map a name to
  a number. #cmd("convert") takes the numbers from two files in the form of Unix, the
  #cmd("passwd") file and the #cmd("group") file. The example gives #cmd("IBMUSER") the user number 1001 and
  #cmd("STAFF") the group number 200. The first file is #cmd("passwd"):

  #screen(raw(read("../ex/ug-disks/conv-passwd.txt")))

  The second is #cmd("group"). A group name that is not in it is looked up as a
  user name in #cmd("passwd"):

  #screen(raw(read("../ex/ug-disks/conv-group.txt")))

  A name that neither file knows ends the conversion before anything is written. The
  message names every such name:

  #screen(raw(read("../ex/ug-disks/conv-noowner.txt")))

  Add the names to the files, or give the option #cmd("--nobody"), which takes
  the number 65534 for the owner and the group of every file whose name is in no
  file.
+ *Convert.* The old file is not changed, and the new file must not exist. If the
  conversion fails, no new file is left. The counts say what was found:

  #screen(raw(read("../ex/ug-disks/conv-convert.txt")))

  The tool keeps the tree of directories, files, symbolic links and hard links,
  every name and every byte of a file, the permissions and the times. Format 2 keeps a
  time as a number of seconds that ends on 19 January 2038, 03:14:07 UTC. A time
  after it is set to that second, and the tool says how many times it changed. The new file is as large as the old
  one unless the option #cmd("--size") says another size. The
  #cmd("ufsd-utils") User's Guide has the other options, and the limits.
+ *Load the file* into a data set of its own. #cmd("ufsd-utils upload") allocates
  the data set (record format U, the block size of the file) and writes the
  bytes. The user, the password and the address of the system come from the
  environment of the tool. The data set of the old disk is not touched:

  #screen(raw(read("../ex/ug-disks/conv-upload.txt")))
+ *Mount the new data set,* as the last step of @ug-disks-migr says. The example
  mounts the new disk read/write with the console command (@ug-ops-mount). The root
  of the new disk holds the number 1001 that #cmd("convert") took from the file
  #cmd("passwd"), and the mount names #cmd("IBMUSER"). A number is not compared with a
  name, so there is no #cmd("UFSD125W") (@ug-disks-owner):

  #screen(raw(read("../ex/ug-disks/conv-mount.txt")))

  #cmd("MOUNT LIST") shows the new disk with #cmd("FORMAT=2"), like every disk:

  #screen(raw(read("../ex/ug-disks/conv-mount-list.txt")))

A disk made by the tool is mounted read/write without #cmd("UFSD164I"), as the
disk of @ug-disks-f2-mount that #cmd("UFSFMT") wrote.

The names #cmd(".") and #cmd("..") of every directory of such a disk are written
in EBCDIC, as UFSD writes them itself. UFSD lists both, and a path that goes
through #cmd("..") is found. #cmd("fsck_ffs") looks for them in ASCII, so check
such a disk as @ug-recover-f2-host says.

#note[An image of format 2 that a build of #cmd("ufsd-utils") from before release
2.0.0 wrote has #cmd(".") and #cmd("..") in ASCII. UFSD lists them as two
entries with the bytes #cmd("2E") and #cmd("2E2E"), and a path that goes
through #cmd("..") is not found (the return code is 28, NOENT). #cmd("ufsd-utils")
reads both forms, but it has no command that repairs the dots, and a write to
such an image does not change them. Make the image again, with #cmd("convert")
from the disk of format 1 or with #cmd("create") and a copy of the files.]

=== Going Back <ug-disks-convert-back>

A release before 2.0.0 refuses the new data set with
#cmd("UFSD044E") (@ug-disks-f2). There is no tool that converts a disk of format 2
into format 1: neither UFSMIGR nor #cmd("convert") reads format 2. Keep the data set of the old disk until you are
sure that you stay on release 2.0.0 or later. To go back after you have written files to
the new disk, format a new data set with #cmd("FORMAT 1") (@ug-disks-format1) and copy
the files into it. Only a release before 2.0.0 mounts that data set.

== Next Step <ug-disks-next>

When the data sets exist, name them in the configuration (@ug-config).
