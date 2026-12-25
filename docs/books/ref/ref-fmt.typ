#import "../bookmaster/bookmaster.typ": *

= The UFSFMT Utility <ref-fmt>

#idx("UFSFMT")
#idx("format")
UFSFMT is the batch program that formats a BDAM data set as a UFSD file system
with a root directory. A disk of format 2 gets the directory #cmd("/etc") with the
files #cmd("passwd") and #cmd("group") in it (@ref-fmt-etc), and a disk of
format 1 gets nothing else. It is the load module #cmd("UFSFMT") of
#cmd("UFSD.LINKLIB"). It is not authorised and runs as a normal job step. How
to plan and allocate a disk is the subject of the _UFSD User's Guide_. This
chapter describes the program itself.

UFSFMT writes one of two formats. *Format 1* is the V7 layout that UFSD has
written since its first release. *Format 2* is the file system UFS of 4.4BSD
(UFS1). From release 2.0.0 UFSFMT writes format 2 unless the control
statements say #cmd("FORMAT 1"), and the report says which one it wrote. UFSD
2.0.0 mounts format 2 only: a disk of format 1 is refused with #cmd("UFSD041E")
and is never written (@ref-fmt-formats).

== Job Control <ref-fmt-jcl>

#tab(caption: [The DD statements of UFSFMT])[
  #table(columns: (1.1in, 1.2in, 1fr),
    [DD name], [Needed], [Use],
    [#cmd("STEPLIB")], [yes], [The library with the module, #cmd("UFSD.LINKLIB").
      The module is not authorised, so the library need not be in the APF list.],
    [#cmd("SYSIN")], [no], [The control statements (@ref-fmt-sysin). May be
      omitted or be #cmd("DUMMY"). Then every default applies.],
    [#cmd("DISKFILE")], [yes], [The data set to format. The name can be changed
      with the statement #cmd("DDNAME"). It must be allocated #cmd("DISP=OLD").],
    [#cmd("SYSPRINT")], [yes], [The progress messages and the report, in mixed case
      (@ref-fmt-streams).],
    [#cmd("SYSTERM")], [yes], [Warnings and errors, in upper case.],
  )
]

#screen(```
//FORMAT   EXEC PGM=UFSFMT
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=IBMUSER.UFSHOME
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   FORMAT   1
   BLKSIZE  4096
   INODES   10.0
   OWNER    IBMUSER
   GROUP    USER
/*
```)

The example formats a disk of format 1, which UFSD 2.0.0 does not mount. A job that omits
#cmd("FORMAT") formats format 2, and #cmd("OWNER") and #cmd("GROUP") then name the user and the group
of the files #cmd("/etc/passwd") and #cmd("/etc/group") that it writes (@ref-fmt-etc).

#cmd("PARM=") is not supported. A parameter on the #cmd("EXEC") statement gets
#cmd("UFSFMT09W") on #cmd("SYSTERM") and is otherwise ignored. The control
statements are read from #cmd("SYSIN") and from nowhere else.

Only the primary extent of the data set is formatted. A secondary quantity
would never be used, and the space it brings would be invisible to the file
system. MVS rounds an allocation up to a track boundary, so the disk may be a
little larger than requested. UFSFMT formats what the primary extent
provides and reports the true block count in #cmd("UFSFMT26I").

#cmd("DISP=OLD") is required. A data set that is allocated #cmd("DISP=SHR") is
refused with #cmd("UFSFMT25E"), because the format would wipe a disk that
another job may be reading.

== The Control Statements <ref-fmt-sysin>

#idx("SYSIN")
#idx("control statements")
UFSFMT reads #cmd("SYSIN") as a stream of tokens that are separated by blanks or
tab characters. A keyword and its value may be on one line or on two. Several
keywords may share a line. Four rules govern the text:

- Each record is read as a card image. Columns 73 to 80 are the sequence
  field and are never part of a statement.
- A comment starts with #cmd("/*") and ends with #cmd("*/"). It may span
  records, and it separates two tokens. In an instream #cmd("SYSIN") the
  text #cmd("/*") must not stand in column 1, because JES takes that for the
  end of the data.
- Keywords are written in full. An abbreviation is not accepted. Lower case
  is accepted and folded to upper case, as are the values of #cmd("DDNAME"),
  #cmd("OWNER") and #cmd("GROUP").
- A keyword may appear once. A second occurrence is an error and not an
  override (#cmd("UFSFMT12E")). The value that follows the repeated keyword is
  skipped, so that it is not reported as a second error.

#tab(caption: [The keywords of UFSFMT])[
  #table(columns: (1in, 1.7in, 0.9in, 1fr),
    [Keyword], [Value], [Default], [Meaning],
    [#cmd("FORMAT")], [1 or 2], [2],
      [The format to write (@ref-fmt-formats).],
    [#cmd("BLKSIZE")], [Digits only. A power of two, 512 to 8192. Format 2: 4096
      or 8192], [4096],
      [The block size in bytes. It should equal the #cmd("BLKSIZE") of the
      allocation.],
    [#cmd("DDNAME")], [1 to 8 characters (A to Z, 0 to 9, @, #sym.hash, \$), not
      starting with a digit], [#cmd("DISKFILE")],
      [The DD statement of the data set to format.],
    [#cmd("INODES")], [Digits with at most one decimal point. 1.0 to 50.0],
      [Format 1: 10.0. Format 2: one inode for each 8192 bytes (1.5625)],
      [Format 1: a percentage of the blocks that would be needed to give every
      block an inode. Format 2: the percentage of the space that the inodes
      take (@ref-fmt-geometry). The same number gives a very different disk on
      the two formats.],
    [#cmd("OWNER")], [The same rule as DDNAME], [none],
      [Format 1: the owner stored in the root directory. Format 2: the name of
      #cmd("UID") in #cmd("/etc/passwd") (@ref-fmt-etc).],
    [#cmd("GROUP")], [The same rule as DDNAME], [none],
      [Format 1: the group stored in the root directory. Format 2: the name of
      #cmd("GID") in #cmd("/etc/group") (@ref-fmt-etc).],
    [#cmd("UID")], [Digits only. 0 to 4294967294], [0],
      [Format 2 only. The number of the owner of the root directory.],
    [#cmd("GID")], [Digits only. 0 to 4294967294], [0],
      [Format 2 only. The number of the group of the root directory.],
    [#cmd("FRAGSIZE")], [Digits only. A power of two from 512, at most
      #cmd("BLKSIZE"), at most 8 fragments to a block], [1024],
      [Format 2 only. The size of a fragment in bytes.],
    [#cmd("GROUPSIZE")], [Digits only. 1 to 64], [16],
      [Format 2 only. The size of a cylinder group in megabytes.],
    [#cmd("FORCE")], [], [off], [Format over an existing file system.],
    [#cmd("QUIET")], [], [off],
      [Suppress the messages and the report of #cmd("SYSPRINT").],
    [#cmd("VERBOSE")], [], [off], [Print the effective parameters and one
      message for each phase.],
    [#cmd("HELP")], [], [], [Print the help text and stop, return code 4.],
  )
]

The statements #cmd("OWNER") and #cmd("GROUP") of format 1 and #cmd("UID") and
#cmd("GID") of format 2 are metadata of the root directory, and on format 2
#cmd("OWNER") and #cmd("GROUP") also name the lines of #cmd("/etc/passwd") and
#cmd("/etc/group"). They do not decide who may write to the file system. That is decided by the #cmd("OWNER()")
parameter of the #cmd("MOUNT") statement of the configuration
(@ref-cfg-access). Without #cmd("OWNER") and #cmd("GROUP") the root directory
of a disk of format 1 is unowned, and the report shows #cmd("(none)"). A disk
of format 2 has numbers and no names: without #cmd("UID") and #cmd("GID") its
root directory belongs to 0 and 0, and a user named by #cmd("OWNER") is the user 0
of #cmd("/etc/passwd").

A value that is not valid gets the error that belongs to its keyword
(#cmd("UFSFMT01E") to #cmd("UFSFMT04E") and #cmd("UFSFMT100E") to
#cmd("UFSFMT103E")). UFSFMT goes on reading, reports every
error it finds, ends the scan with #cmd("UFSFMT15E PARAMETER ERRORS -- DATASET NOT
FORMATTED") and returns 8. An unknown word is #cmd("UFSFMT11E"). A value
keyword with nothing after it at the end of #cmd("SYSIN") is
#cmd("UFSFMT13E"), and a read error on #cmd("SYSIN") is #cmd("UFSFMT17E").
Without a #cmd("SYSIN") DD, as with a #cmd("DUMMY") one, the defaults apply and
no message says so.

=== Format 1 and Format 2 <ref-fmt-formats>

#idx("format 1")
#idx("format 2")
#idx("FORMAT", "UFSFMT")
What a statement means depends on the format, so UFSFMT reads the whole of
#cmd("SYSIN") before it decides. The format is 2 unless #cmd("FORMAT 1") is
given.

*UFSD 2.0.0 mounts format 2 only.* UFSFMT still writes format 1 when it is told
#cmd("FORMAT 1"), and says so in #cmd("UFSFMT18I"): "UFSD 2.0.0 does not mount
it, UFSMIGR converts it to format 2". A disk of format 1 as the #cmd("ROOT") or in a
#cmd("MOUNT") statement is refused with #cmd("UFSD041E"), and UFSD does not
write it (@apx-messages-init). The program UFSMIGR converts such a disk
(@ref-migr). The data set that it writes is one that UFSFMT formatted as format 2
with the block size 4096.

#tab(caption: [The statements of each format])[
  #table(columns: (1.4in, 1fr),
    [Format], [Statements that apply],
    [1], [#cmd("BLKSIZE"), #cmd("INODES"), #cmd("OWNER"), #cmd("GROUP")],
    [2], [#cmd("BLKSIZE") (4096 or 8192), #cmd("INODES"), #cmd("OWNER"),
      #cmd("GROUP"), #cmd("UID"), #cmd("GID"), #cmd("FRAGSIZE"),
      #cmd("GROUPSIZE")],
  )
]

#cmd("DDNAME"), #cmd("FORCE"), #cmd("QUIET"), #cmd("VERBOSE") and #cmd("HELP")
apply to both. #cmd("UID"), #cmd("GID"), #cmd("FRAGSIZE") and #cmd("GROUPSIZE") belong
to format 2 only. With #cmd("FORMAT 1") they are an error and not something
that is ignored: #cmd("UFSFMT104E") names each such statement, then
#cmd("UFSFMT15E") ends the scan and the return code is 8. Nothing is written.
(If a value of #cmd("SYSIN") is already wrong in itself, only that error is
reported, and the check of the formats does not run.) A job
that was written for format 1 and meets the default says so before it formats
anything.

#note[*Jobs of earlier releases.* Before release 2.0.0 UFSFMT wrote format 1
only. A job without #cmd("FORMAT") now formats format 2. #cmd("OWNER") and
#cmd("GROUP") of such a job do not stop it. The root directory of the new disk
belongs to the numbers 0 and 0, unless the job gives #cmd("UID") and #cmd("GID"),
and the files #cmd("/etc/passwd") and #cmd("/etc/group") name the user and the group.
Put #cmd("FORMAT 1") in front of the statements to get the old result.]

A layout that cannot be written is refused in the same place, before the data
set is touched, with a message that says why and what to change:

- a block size other than 4096 or 8192 on format 2 (#cmd("UFSFMT01E"));
- a fragment size that is not a power of two from 512, is larger than the block
  or makes more than 8 fragments to a block (#cmd("UFSFMT102E"));
- a group size outside 1 to 64 (#cmd("UFSFMT103E"));
- a group block that does not fit in one block, or an inode count that cannot
  be laid out (#cmd("UFSFMT105E"), @ref-fmt-geometry-f2).

A data set that is too small is found only after the fill phase, because the
size of the extent is not known before (#cmd("UFSFMT27E"), @ref-fmt-fill). One
that has more groups than UFSD mounts is found before it, by a read of the data
set (#cmd("UFSFMT105E"), @ref-fmt-geometry-f2).

UFSD mounts a disk of format 2 that UFSFMT wrote read/write when the #cmd("MOUNT")
statement says #cmd("MODE(RW)"). The cylinder groups that UFSFMT writes have no
cluster maps, and the disk fits what UFSD keeps in storage for a disk that it
writes, if its block size is 4096. A disk of block size 8192 is mounted read
only with #cmd("UFSD164I") (_UFSD User's Guide_, "Disks of Format 2"). The
#cmd("MOUNT") line of the report of a disk of format 2 has #cmd("MODE(RO)") in
every case (@ref-fmt-report): change it to #cmd("MODE(RW)") for a disk that is
to be written.

=== HELP <ref-fmt-help>

#idx("HELP", "UFSFMT")
When #cmd("HELP") is given, UFSFMT prints a table of the keywords and the DD
statements, an explanation of the extent and an example job, and ends with
return code 4. It writes nothing to the data set. The text says that format 2
(4.4BSD UFS1) is written unless #cmd("FORMAT 1") is given, that UFSD 2.0.0 mounts
format 2 only, and that UFSMIGR converts a disk of format 1. The text goes to
#cmd("SYSPRINT") and is not suppressed by #cmd("QUIET"). #cmd("HELP") wins over
parameter errors: the errors are shown, but the return code is 4 and the help
text is printed.

== What UFSFMT Does <ref-fmt-phases>

#idx("phases", "format")
The program runs in phases. The order matters for what is left on the disk
when a phase fails.

#tab(caption: [The phases of UFSFMT])[
  #table(columns: (0.9in, 1fr),
    [Phase], [Work],
    [Parse], [Reads #cmd("SYSIN"). Prints the banner #cmd("UFSFMT10I"). The banner
      appears also when #cmd("HELP") or a parameter error ends the run.
      #cmd("QUIET") suppresses it.],
    [Check], [Applies the rules of the format that was asked for to the
      statements and refuses a layout that cannot be written
      (@ref-fmt-formats). Prints the format in #cmd("UFSFMT18I").],
    [Probe], [Reads block 0, and if that is not a boot block the block at
      byte 8192. If the data set holds a UFSD file system, the program stops
      with #cmd("UFSFMT05E")
      unless #cmd("FORCE") is given, in which case it prints #cmd("UFSFMT05W") and
      goes on (@ref-fmt-protect).],
    [Fill], [Opens the data set for output and writes zero blocks into the primary
      extent until the extent is full. The number of blocks written is the
      size of the file system (#cmd("UFSFMT26I")).],
    [Geometry], [Computes the layout from the block count, the block size and
      #cmd("INODES") (@ref-fmt-geometry). On format 2 also from
      #cmd("FRAGSIZE") and #cmd("GROUPSIZE") (@ref-fmt-geometry-f2).],
    [Format], [Format 1: writes the inode list and the chain of free blocks.],
    [Root], [Format 1: writes the root inode and the root directory block.],
    [Super], [Format 1: writes the superblock.],
    [Boot], [Format 1: writes block 0, the boot block, last.],
    [Write], [Format 2: writes the group block and a copy of the superblock of
      every group, the summary area of the groups, the root directory and
      #cmd("/etc") with its two files (@ref-fmt-etc), and last the superblock at
      byte 8192.],
    [Report], [Prints the summary and the #cmd("MOUNT") statement.],
  )
]

The last block written is the one that marks the data set as a UFSD file system:
on format 1 the boot block (block 0), on format 2 the superblock at byte 8192.
That is on purpose. A run that is interrupted before it leaves a data set that
UFSD refuses to mount (#cmd("UFSD044E")) and that UFSFMT treats as unformatted.
The boot area of a disk of format 2 (bytes 0 to 8191) and the inode table,
apart from the inodes of the root and of #cmd("/etc") with its files, stay zero.

=== The Directory /etc <ref-fmt-etc>

#idx("/etc/passwd")
#idx("/etc/group")
Release 2.0.0 and later, format 2. In the write phase UFSFMT makes, besides the root
directory, the directory #cmd("/etc") with two files, on every disk it formats
(inodes 3, 4 and 5; the root has the link count 3). #cmd("/etc") has the mode 0755 and
#cmd("passwd") and #cmd("group") 0644, and all three belong to #cmd("UID") and #cmd("GID"), like the root. Each file is
one fragment, and the text is written as the compiler of the program has it (EBCDIC). The
files are what UFSD reads when this disk is the root, or is mounted at #cmd("/etc")
(@ref-cfg-identity). The files hold:

#screen(```
root:x:0:0:root:/:
nobody:x:65534:65534:nobody:/:
OWNER:x:uid:gid:OWNER:/:
```)

#screen(```
root:x:0:root
nobody:x:65534:
GROUP:x:gid:OWNER
```)

The first of these is #cmd("passwd"), the second #cmd("group"). The line of #cmd("OWNER") is there when #cmd("OWNER") was
given and is not #cmd("root") or #cmd("nobody") in any case, and it carries the numbers of
#cmd("UID") and #cmd("GID"), which are 0 and 0 when not given. The line of #cmd("GROUP") is there
under the same rule, with #cmd("GID") and #cmd("OWNER") as its member (no member when there is
no #cmd("OWNER")). A name is written in upper case, as #cmd("UFSFMT") stores it.
The message #cmd("UFSFMT72I") names #cmd("root"), #cmd("nobody") and the #cmd("OWNER"). The directory
and the files take three inodes and some fragments: the report of a new disk of 4 MB
(1024 blocks) says 2042 free inodes and 951 free blocks with 3 free fragments, where a disk without
them would have 2045 free inodes (@ref-fmt-report).

=== The Fill Phase <ref-fmt-fill>

The size of the file system is not read from the catalog or the volume. UFSFMT
writes blocks until MVS reports the end of the extent. The completion codes
B37, D37 and E37 are taken as that end. Any other abend of a write is
#cmd("UFSFMT28E"), which gives the number of blocks written before it. If the
end of the extent is not reached after 1048575 blocks, the program stops
with #cmd("UFSFMT24E"), which names 1048576 as the count. The count is a
safeguard against a loop that never ends, not a limit of the file system. In
practice it means that an extent of 1048576 blocks or more (4 GB at the block
size 4096) is refused and not cut. If not even the first block can be written, the message is #cmd("UFSFMT24E NO
BLOCKS COULD BE WRITTEN").

A data set that is too small is refused with #cmd("UFSFMT27E"). On format 1
that is a data set of fewer than 8 blocks, or one in which the boot block, the
superblock, the inode list of at least two blocks and one data block for the
root directory do not fit. On format 2 it is a data set that does not hold one
whole cylinder of 1 MB and its tables, which is at the least 256 blocks of
4096 bytes. The check follows the fill phase, so the extent has already been
zeroed when the message appears.

=== Reformat Protection <ref-fmt-protect>

#idx("FORCE")
The probe reads the data set and not the catalog. It reads block 0 and looks
for the boot block of format 1. If that is not there, it reads the block at byte
8192 and looks for the magic number of UFS1 (hex 00011954) at byte 9564, where
the superblock of format 2 keeps it. Format 2 is therefore found too, and a
disk of format 2 is as safe from an accidental reformat as one of format 1.
The cases are:

#tab(caption: [What the probe finds])[
  #table(columns: (2in, 1fr),
    [Finding], [Result],
    [A UFSD file system, and no #cmd("FORCE")], [#cmd("UFSFMT05E"), which ends
      with the format found (#cmd("OF FORMAT 1") or #cmd("OF FORMAT 2")), then
      #cmd("UFSFMT06I") (size) and #cmd("UFSFMT07I") (creation time) when
      they are known, then #cmd("UFSFMT08I SPECIFY FORCE TO OVERWRITE"). Return
      code 8. Nothing was written.],
    [A UFSD file system, and #cmd("FORCE")], [#cmd("UFSFMT05W"), which ends with
      the format found, #cmd("UFSFMT06I") and #cmd("UFSFMT07I"), and the format
      goes on. The format that is written is the one asked for, whatever was
      there.],
    [No file system, or block 0 cannot be read], [The format goes on. A data
      set that was never written cannot be read, and there is nothing to
      protect.],
    [The block size of the data set is outside 512 to 8192], [The probe is
      skipped and the format goes on, also over an existing file system, and
      also without #cmd("FORCE").],
    [The block size of the data set is under 4096], [Format 2 is not looked for.
      A disk of format 1 is found as before.],
  )
]

Because the probe reads the tracks and not the catalog, a new data set that
reuses the tracks of a deleted file system is found as a file system too.
Specify #cmd("FORCE") in that case. The messages #cmd("UFSFMT06I") and
#cmd("UFSFMT07I") are in mixed case. A disk of format 2 has no creation time in
a place that UFSFMT reads, so #cmd("UFSFMT07I") is issued for a disk of format 1
only. For format 2, #cmd("UFSFMT06I") gives the size of the file system found,
which may be smaller than the data set (@ref-fmt-geometry-f2).

== Geometry <ref-fmt-geometry>

#idx("geometry")
#idx("inode")
The geometry of a disk follows from the size of the data set that the fill
phase found and from the statements. The rules of the two formats differ.

=== Format 1 <ref-fmt-geometry-f1>

The layout follows from three numbers: the block count _n_ that the fill
phase found, the block size _b_, and the percentage _p_ of #cmd("INODES").

#tab(caption: [How UFSFMT computes the layout])[
  #table(columns: (1.8in, 1fr),
    [Value], [Rule],
    [Inodes per block], [_b_ / 128],
    [Inode blocks], [_n_ / (_b_ / 128) × _p_ / 100, rounded to the nearest
      integer, but at least 2],
    [Inode slots], [inode blocks × (_b_ / 128)],
    [First data block], [2 + inode blocks],
    [Data blocks], [_n_ − first data block],
    [Free inodes], [inode slots − 2 (inode 1 is reserved and inode 2 is the
      root)],
    [Free blocks], [data blocks − 1 (the root directory takes one)],
  )
]

#cmd("INODES") is therefore not a percentage of the disk. It is the percentage
of the blocks that would be needed to give every block an inode of its own.
The inode list is never shorter than two blocks.

The root directory block is taken from the free block cache of the superblock
as the last of its entries: it is the 51st data block on a disk with 51 or
more data blocks, and the last data block on a smaller one. The free blocks
that do not fit in the 51 entries of the superblock are linked in chain
blocks (@ref-lim-format).

The check of the layout can fail in two ways. #cmd("UFSFMT27E") reports a
data set that is too small to hold the inode list and one data block. Any other
failure of the arithmetic is #cmd("UFSFMT48E"), which cannot be caused by a
statement that was accepted.

=== Format 2 <ref-fmt-geometry-f2>

#idx("cylinder group")
#idx("fragment")
A disk of format 2 is cut into blocks of #cmd("BLKSIZE") bytes (4096 or 8192).
A block is cut into fragments of #cmd("FRAGSIZE") bytes, 1024 unless given. The
file system is a whole number of _cylinders_ of 1 MB, grouped into _cylinder
groups_ of #cmd("GROUPSIZE") cylinders, 16 unless given. Each group has its own
inodes, its own table of free fragments and a copy of the superblock.

#tab(caption: [How UFSFMT computes the layout of format 2])[
  #table(columns: (1.8in, 1fr),
    [Value], [Rule],
    [Cylinders], [The size of the data set in bytes divided by 1 MB, rounded
      down.],
    [Groups], [The cylinders divided by #cmd("GROUPSIZE"), rounded up. The last
      group takes what is left. If it cannot hold its inode table, its tables
      and two blocks of data, it is not made, and its cylinders are not
      used.],
    [Bytes for an inode], [8192, when #cmd("INODES") is not given. Else 12800
      divided by the percentage _p_, rounded to the nearest integer. An inode
      is 128 bytes. The result is at least #cmd("FRAGSIZE")\; with less than
      that the layout is refused.],
    [Inodes in a group], [The bytes of a group divided by the bytes for an
      inode, rounded up to a whole number of inode blocks (_b_ / 128 inodes in
      a block). Every group, the last one too, has this number. At most
      32767.],
    [Inodes], [The groups times the inodes in a group. Three of them are not
      free: inodes 0 and 1, which are reserved, and inode 2, the root. A disk of
      format 2 that UFSFMT writes has three more used: #cmd("/etc") and its two
      files (@ref-fmt-etc).],
    [Group block], [168 bytes, plus 6 bytes for each cylinder of the group,
      plus 1 bit for each inode and 1 bit for each fragment of the group,
      rounded up to a whole fragment. It must fit in one block of
      #cmd("BLKSIZE").],
    [Data blocks], [What is left of the file system after its tables: the boot
      area, the superblock and its copies, the group block and the inode table
      of every group, and the summary area (16 bytes for each group). The root
      directory takes one fragment.],
  )
]

On format 2 #cmd("INODES") is the percentage of the space that the inodes take.
An inode is 128 bytes, so one inode for each 8192 bytes is 128 / 8192 = 1.5625
percent, which is the default. The percentage does not count the group blocks
and the other tables. The inode table of a group is made for the whole group
even when the disk is smaller than a group: a disk of 1 MB at the defaults has
2048 inodes and 184 data blocks of 4096 bytes.

The refusals of a layout before the data set is touched are #cmd("UFSFMT01E")
(block size), #cmd("UFSFMT102E") (fragment size), #cmd("UFSFMT103E") (group
size) and the three texts of #cmd("UFSFMT105E"). The first says that
the group block of the group size, the fragment size and the inode density
would need more bytes than one block holds: at the defaults a group of 32 MB
needs 5120 bytes, and so does a fragment size of 512. The second says that one
inode for each so many bytes gives a group more than 32767 inodes, or an inode
table that leaves no room for data. It is also given when one inode would have
to serve fewer bytes than a fragment has: at #cmd("FRAGSIZE 1024"),
#cmd("INODES") above 12.5. The third says that the data set would get more
groups than UFSD mounts, as follows.

UFSD mounts a disk of format 2 only if it has at most 240 groups
(#cmd("UFSD124E"), @ref-lim-format2). At the defaults that is a disk of 3840 MB. With
#cmd("GROUPSIZE 1") it is a disk of 240 MB. The third text of #cmd("UFSFMT105E")
refuses a layout of more groups: it names the group size, the number of groups
it would give, and the least group size in MB that brings it down to 240. Unlike
the other two it depends on the size of the data set, which #cmd("UFSFMT")
learns by reading: it asks the data set for the first block that would make the
number of groups too many, and if there is one, finds the size by halving, and
refuses the layout before the fill phase has written a byte. A file system that
was on the data set is still there, the run ends with return code 8, and there
is no #cmd("UFSFMT15E"). The blocks it asks for are numbered in the block size
the data set was allocated with, as the guide says it has to be the same as
#cmd("BLKSIZE")\; if it is not, #cmd("UFSFMT") measures the data set in its own
blocks and converts the size to blocks of #cmd("BLKSIZE"), so that the number in
the message is an estimate. Only when the data set cannot be read this way (it
has no block size, or the read ends in an error other than a block that is not
there) does the check wait for the fill phase, which measures the extent by
writing zeros; then the data set is zeroed when the message appears, and no
superblock is written. At the defaults a group of more than 26 MB is refused by
the first text (its group block does not fit in a block of 4096), and the fill
refuses an extent of 1048576 blocks or more (#cmd("UFSFMT24E")). A larger disk
needs #cmd("FRAGSIZE") or #cmd("INODES") changed as well.

The file system may be smaller than the data set. It is a whole number of
cylinders (and without a last group that is too small), and the report names the
blocks that are left at the end in #cmd("UFSFMT92I"). #cmd("UFSFMT83I") is
the size of the file system and not of the data set.

== Messages and Streams <ref-fmt-streams>

#idx("SYSTERM")
#idx("SYSPRINT")
The messages of UFSFMT go to one of two files, and the case of the text tells
which:

#tab(caption: [Where the messages of UFSFMT go])[
  #table(columns: (0.9in, 1.1in, 1fr),
    [File], [Case], [Messages],
    [#cmd("SYSPRINT")], [Mixed], [The banner #cmd("UFSFMT10I")\; #cmd("UFSFMT18I"),
      #cmd("UFSFMT26I"), #cmd("UFSFMT51I"), #cmd("UFSFMT52I"),
      #cmd("UFSFMT71I"), #cmd("UFSFMT72I")\; the report #cmd("UFSFMT80I") to #cmd("UFSFMT89I") and
      #cmd("UFSFMT92I")\; #cmd("UFSFMT90I") and #cmd("UFSFMT91I"). #cmd("QUIET")
      suppresses all of them. The messages
      of #cmd("VERBOSE") (#cmd("UFSFMT16I"), #cmd("UFSFMT19I"),
      #cmd("UFSFMT20I"), #cmd("UFSFMT39I"), #cmd("UFSFMT40I"),
      #cmd("UFSFMT59I"), #cmd("UFSFMT60I"), #cmd("UFSFMT65I"),
      #cmd("UFSFMT79I"), #cmd("UFSFMT99I")) are in upper case; #cmd("QUIET")
      suppresses them, too.],
    [#cmd("SYSTERM")], [Upper], [All warnings and errors. #cmd("QUIET") never
      suppresses them, because a format that failed must say so. The
      informational messages #cmd("UFSFMT06I"), #cmd("UFSFMT07I") and
      #cmd("UFSFMT08I") also go here, and #cmd("UFSFMT06I") and
      #cmd("UFSFMT07I") are in mixed case.],
  )
]

The complete list with the exact texts is in @apx-messages-fmt.

== The Report <ref-fmt-report>

#idx("report")
At the end of a successful run the program prints the report and, last, the
statement that mounts the new disk. The first run below formatted a data set of
16 MB (4096 blocks) as format 2, with #cmd("UID 1000"), #cmd("GID 100"),
#cmd("FRAGSIZE 2048") and #cmd("GROUPSIZE 8"). It was recorded with a build of
the source tree that became release 2.0.0, whose banner reads 2.0.0-dev. The
release prints its own version in the first line.

#screen(```
UFSFMT10I UFSFMT 2.0.0-dev -- UFS370 disk format utility
UFSFMT18I Format 2 (4.4BSD UFS1): block size 4096, fragment size 2048, group size 8 MB
UFSFMT26I Initialized 4096 blocks (16.00 MB)
UFSFMT71I Root directory created, uid=1000, gid=100, mode=0755
UFSFMT72I /etc/passwd and /etc/group written: root and nobody
 
UFSFMT80I Format summary
UFSFMT81I   Dataset . . . . . IBMUSER.DOC.OPT
UFSFMT87I   Format  . . . . . 2 (4.4BSD UFS1)
UFSFMT82I   Block size  . . . 4096
UFSFMT88I   Fragment size . . 2048
UFSFMT83I   Total blocks  . . 4096          (16.00 MB)
UFSFMT89I   Groups  . . . . . 2             (8 MB each, 1024 inodes each)
UFSFMT84I   Inodes  . . . . . 2048          (2042 free)
UFSFMT85I   Data blocks . . . 4021          (4019 free blocks and 1 free fragments)
UFSFMT86I   Root owner  . . . uid 1000, gid 100
 
UFSFMT90I Add to your UFSD parmlib member:
UFSFMT91I   MOUNT    DSN(IBMUSER.DOC.OPT) PATH(/your/mount/point) MODE(RO)
```)

The report of format 2 has two lines that format 1 does not have:
#cmd("UFSFMT88I") with the fragment size and #cmd("UFSFMT89I") with the number
of groups, their size, and the inodes in each. The line #cmd("UFSFMT84I")
counts the inodes of all groups, and #cmd("UFSFMT85I") the data blocks of the
file system, counted in blocks and, apart from them, in fragments. The root
owner is a pair of numbers. #cmd("UFSFMT83I") is the size of the file system,
which is a whole number of cylinders of 1 MB. When the data set is larger, the
line #cmd("UFSFMT92I") follows the root owner and names the blocks at the end
that the file system does not use:

#screen(```
UFSFMT83I   Total blocks  . . 1024          (4.00 MB)
UFSFMT92I   Not used  . . . . 4 blocks at the end of the dataset, less than one 1 MB cylinder
```)

(A data set of 1028 blocks. The text of the message says that the unused blocks
are fewer than one cylinder. That holds, except when the last group is left out
because it is too small for its tables (@ref-fmt-geometry-f2). Then all of its
cylinders are not used, and the line reports them.)

The second run formatted a data set of 256 blocks as format 1, with
#cmd("FORMAT 1"), #cmd("OWNER HERC01") and #cmd("GROUP ADMIN"). Format 1 has two
lines more than before release 2.0.0: #cmd("UFSFMT18I") after the banner, which
says that format 1 was asked for and that UFSD 2.0.0 does not mount it, and #cmd("UFSFMT87I")
in the summary. The banner of this run reads 2.0.0-dev.

#screen(raw(read("../ex/ug-disks/format-report.txt")))

The root directory gets the mode 0755 (#cmd("drwxr-xr-x")). The block size of
the format 1 example is 4096, so a block holds 32 inodes, and #cmd("INODES 10.0") of 256
blocks rounds to one inode block, which the minimum raises to two.

The line #cmd("UFSFMT91I") is a model for the configuration member. The path is
a placeholder that you replace. On format 1 the line carries #cmd("OWNER()")
only when the disk was formatted with #cmd("OWNER"), because an empty
#cmd("OWNER()") would be a syntax error to the parser of the configuration,
and a mount without an owner means that any user can write to it
(@ref-cfg-access). On format 2 the line has #cmd("MODE(RO)") and no
#cmd("OWNER()"): who may write to a disk is the business of the mount and not of
the numbers in its root, and the mode that you want is yours to write. If the
data set name is not known, the line shows #cmd("your.dataset.name").

== Return Codes <ref-fmt-rc>

#idx("return codes", "UFSFMT")
#tab(caption: [The return codes of UFSFMT])[
  #table(columns: (0.6in, 1fr),
    [Code], [Meaning],
    [0], [The data set was formatted. The report was printed, unless
      #cmd("QUIET") was given.],
    [4], [#cmd("HELP") was given. Nothing was written.],
    [8], [The run failed: a parameter error (#cmd("UFSFMT15E")), among them a
      statement of format 2 with #cmd("FORMAT 1") (#cmd("UFSFMT104E")) and a layout that
      cannot be written (#cmd("UFSFMT105E")), an existing
      file system without #cmd("FORCE") (#cmd("UFSFMT05E")), a DD that cannot be
      allocated or opened, a data set that is too small, or a failed write.
      Read #cmd("SYSTERM") for the message.],
  )
]

A parameter error, a layout that is refused and an existing file system without
#cmd("FORCE") end the run before the fill phase: nothing was written.

A return code of 8 after the fill phase may leave the data set zeroed and
without a boot block (format 1) or a superblock (format 2). Such a data set is
not a file system, and UFSD does not mount it. Format it again.
