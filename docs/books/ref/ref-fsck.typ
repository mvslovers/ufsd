#import "../bookmaster/bookmaster.typ": *

= The UFSFSCK Utility <ref-fsck>

#idx("UFSFSCK")
#idx("consistency check")
UFSFSCK is the batch program that checks a disk of format 2 and repairs what
the inodes decide. It exists from release 2.0.0. It is the load module
#cmd("UFSFSCK") of #cmd("UFSD.LINKLIB"), the member #cmd("UFSD.SAMPLIB(UFSFSCK)")
is a job for it, and it is not authorised, so it runs as a normal job step. It is
the check of a disk that UFSD mounts: #cmd("REBUILD") scans nothing
(@ref-cmd-rebuild). It is not a command of the server: it reads the whole disk and
needs the disk to itself. It also frees an inode that lost its last name while a
client had the file open and the server abended or was cancelled before the
close (@ref-stc-unlinked). How to use it after a failure is the subject of the
_UFSD User's Guide_ (chapter "Recovery After a Failure"). This chapter
describes the program itself.

== Job Control <ref-fsck-jcl>

#tab(caption: [The DD statements of UFSFSCK])[
  #table(columns: (1.1in, 1.2in, 1fr),
    [DD name], [Needed], [Use],
    [#cmd("STEPLIB")], [yes], [The library with the module, #cmd("UFSD.LINKLIB").
      The module is not authorised, so the library need not be in the APF list.],
    [#cmd("SYSIN")], [no], [The control statements (@ref-fsck-sysin). May be
      omitted or be #cmd("DUMMY"). Then #cmd("CHECK") and every default apply.],
    [#cmd("DISKFILE")], [yes], [The data set to check. The name can be changed
      with the statement #cmd("DDNAME"). Allocate it #cmd("DISP=OLD"): the program
      does not test the disposition, and #cmd("DISP=OLD") is what keeps UFSD and
      other jobs away from the data set.],
    [#cmd("SYSPRINT")], [yes], [The report (@ref-fsck-streams).],
    [#cmd("SYSTERM")], [yes], [Errors and warnings, in upper case.],
    [#cmd("SYSUDUMP")], [no], [The dump of an abend. The sample member has the DD.],
  )
]

#screen(```
//CHECK    EXEC PGM=UFSFSCK
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//DISKFILE DD  DISP=OLD,DSN=IBMUSER.UFSHOME
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSIN    DD  *
   REPAIR
/*
```)

A job that asks for a data set that UFSD has mounted waits for it, with
#cmd("IEF099I"), until the disk is unmounted or UFSD ends (_UFSD User's Guide_,
"Checking a Disk of Format 2").

#cmd("PARM=") is not supported. A parameter on the #cmd("EXEC") statement gets
#cmd("UFSFSC009W") on #cmd("SYSTERM") and is otherwise ignored; the job runs.

#screen(raw(read("../ex/ref-fsck/warn-parm.txt")))

The block size of the data set must be 4096 or 8192 (#cmd("UFSFSC020E")). The
program takes the work area from the region of the step (@ref-fsck-storage).

== The Control Statements <ref-fsck-sysin>

#idx("SYSIN", "UFSFSCK")
UFSFSCK reads #cmd("SYSIN") as a stream of tokens that are separated by blanks
or tab characters. A keyword and its value may be on one line or on two, and
several keywords may share a line. The rules are those of UFSFMT:

- Each record is read as a card image. Columns 73 to 80 are never part of a
  statement.
- A comment starts with #cmd("/*") and ends with #cmd("*/"). It may span
  records, and it separates two tokens. In an instream #cmd("SYSIN") the text
  #cmd("/*") must not stand in column 1, because JES takes that for the end of
  the data.
- Keywords are written in full. An abbreviation is not accepted. Lower case is
  accepted and folded to upper case, as is the value of #cmd("DDNAME").
- A keyword may appear once. A second occurrence is an error and not an
  override (#cmd("UFSFSC012E")); the value that follows a repeated keyword that
  takes one is skipped, so that it is not reported as a second error.

#tab(caption: [The keywords of UFSFSCK])[
  #table(columns: (1in, 1.5in, 0.9in, 1fr),
    [Keyword], [Value], [Default], [Meaning],
    [#cmd("CHECK")], [], [on], [Report what is wrong and write nothing. It is
      the default. With #cmd("CHECK") and #cmd("REPAIR") together the job ends
      with #cmd("UFSFSC023E").],
    [#cmd("REPAIR")], [], [off], [Write what the inodes decide
      (@ref-fsck-repair). The mark of the superblock is set to clean only when
      nothing is left.],
    [#cmd("WORK")], [Digits only, 4 to 1024 (kilobytes)], [16],
      [The work area (@ref-fsck-storage). A value below 4 or above 1024 ends
      with #cmd("UFSFSC024E") and return code 12.],
    [#cmd("DDNAME")], [1 to 8 characters (A to Z, 0 to 9, @, #sym.hash, \$), not
      starting with a digit], [#cmd("DISKFILE")],
      [The DD statement of the data set to check.],
    [#cmd("QUIET")], [], [off], [Suppress the informational messages of
      #cmd("SYSPRINT"): the banner, #cmd("UFSFSC090I") and the lines of the
      checker that end in #cmd("I"). Warnings and errors stay.],
    [#cmd("VERBOSE")], [], [off], [Print the effective parameters
      (#cmd("UFSFSC016I")), one line for each pass (#cmd("UFSFSC110I"),
      #cmd("UFSFSC111I"), #cmd("UFSFSC112I")) and the return code
      (#cmd("UFSFSC099I")).],
    [#cmd("HELP")], [], [], [Print the help text and stop, return code 4.],
  )
]

#cmd("UFSFSC016I") and #cmd("UFSFSC099I") are printed by #cmd("VERBOSE"), and
#cmd("QUIET") does not suppress them. The messages of #cmd("VERBOSE") that the
checker issues (#cmd("UFSFSC110I") to #cmd("UFSFSC112I")) are informational, so
#cmd("QUIET") does suppress them.

A value that is not valid gets the error that belongs to its keyword
(#cmd("UFSFSC024E") for #cmd("WORK"), #cmd("UFSFSC025E") for #cmd("DDNAME")).
UFSFSCK goes on reading, reports every error it finds, ends the scan with
#cmd("UFSFSC015E STATEMENT ERRORS -- DISK NOT CHECKED") and returns 12. An
unknown word is #cmd("UFSFSC011E"). A keyword that takes a value, with nothing
after it at the end of #cmd("SYSIN"), is #cmd("UFSFSC013E"), and a read error on
#cmd("SYSIN") is #cmd("UFSFSC017E"). A job without a #cmd("SYSIN") DD runs
#cmd("CHECK") and says nothing.

#screen(raw(read("../ex/ref-fsck/err-keyword.txt")))

=== HELP <ref-fsck-help>

#idx("HELP", "UFSFSCK")
#cmd("HELP") prints the banner and the help text on #cmd("SYSPRINT") and ends
with return code 4, without opening the data set. The text is the list of the
keywords, a note on what is not repaired, the DD names and an example job. The
example job at the end is cut from the screen. #cmd("HELP") wins over statement
errors: the errors are shown, but the help text is printed and the return code
is 4.

#screen(raw(read("../ex/ref-fsck/help.txt")))

== What UFSFSCK Checks <ref-fsck-passes>

#idx("UFSFSCK", "passes")
The checker makes four passes over the disk, in this order. The order keeps a
repair from contradicting a later pass. The second column lists the messages
that report what the pass finds (@apx-messages-fsck).

#tab(caption: [The passes of UFSFSCK])[
  #table(columns: (0.8in, 1.2in, 1fr),
    [Pass], [Messages], [What it does],
    [links], [#cmd("UFSFSC230W") to #cmd("UFSFSC233W")], [Reads every directory
      and counts the references to each inode, a window of inodes at a time
      (@ref-fsck-storage). Compares the counts with the link counts. Finds the
      inodes that no directory names, the entries that name a free inode or an
      inode that is not on the disk, and the directory chunks that cannot be
      read.],
    [inodes], [#cmd("UFSFSC200W") to #cmd("UFSFSC202W"), #cmd("UFSFSC205W"),
      #cmd("UFSFSC210W") to #cmd("UFSFSC215W")], [For each cylinder group, reads
      its group block and every inode of it: the type, the block pointers, the
      block count, the size. Compares the inode map and the counts of directories
      and free inodes with what the inodes say.],
    [blocks], [#cmd("UFSFSC203W"), #cmd("UFSFSC204W"), #cmd("UFSFSC205W"),
      #cmd("UFSFSC220W"), #cmd("UFSFSC221I")], [Follows the block pointers of every
      inode and builds the map of the fragments that are in use, a window of
      groups at a time. Compares it with the fragment map and the counts of each
      group block. Finds a fragment that two inodes claim and names both.],
    [summary], [#cmd("UFSFSC240W"), #cmd("UFSFSC241W")], [Compares the summary of
      each group, in the summary area of the disk, and the totals of the
      superblock with the counts that the passes found. Last, it sets the mark of
      the superblock (@ref-fsck-repair).],
  )
]

An inode pointer is valid when the run of fragments it names is inside the file
system, inside one cylinder group and one block, and clear of the tables of the
group. A pointer that is not valid is not followed. A short last block of a file
is a run of fragments; every other pointer names a whole block, which starts on a
block boundary. A symbolic link whose target is kept in the inode has no
blocks, and neither have a pipe, a character or a block device and a socket.

The check of the tables of the free blocks of each cylinder (the finding
#cmd("FREE BLOCKS OF CYLINDER") and #cmd("BLOCKS OF CYLINDER") of
#cmd("UFSFSC205W")) is made only for a superblock without the flag that 4.4BSD
sets when it keeps the counts in the group summaries
(#cmd("FS_FLAGS_UPDATED")). A disk that UFSFMT wrote has no such flag.

== What It Repairs and What It Does Not <ref-fsck-repair>

#idx("UFSFSCK", "REPAIR")
#cmd("REPAIR") writes what the inodes decide, and only that. The decision for
each kind of finding:

#tab(caption: [What REPAIR does])[
  #table(columns: (1.6in, 1fr),
    [Finding], [REPAIR],
    [#cmd("UFSFSC200W") a group block that is not sound], [Rebuilds the header of
      the block from the superblock, and the maps and the counts follow from the
      passes. Only when the layout is one that UFSD writes (@ref-fsck-limits);
      otherwise it is left.],
    [#cmd("UFSFSC201W"), #cmd("UFSFSC202W")], [Sets the inode map of the group from
      the inodes.],
    [#cmd("UFSFSC203W"), #cmd("UFSFSC204W")], [Sets the fragment map of the group
      from the inodes. A free fragment that is marked in use is left while a
      finding of #cmd("UFSFSC210W") or #cmd("UFSFSC212W") stands
      (#cmd("KEPT: A POINTER CANNOT BE FOLLOWED")).],
    [#cmd("UFSFSC205W")], [Sets the counts of the group.],
    [#cmd("UFSFSC211W") an inode not in use but not empty], [Clears the inode, all
      but its generation number.],
    [#cmd("UFSFSC213W") a wrong block count], [Sets it, unless the inode has a
      pointer outside the disk (#cmd("UFSFSC212W")).],
    [#cmd("UFSFSC230W") a wrong link count], [Sets it to the number of references
      that the directories hold.],
    [#cmd("UFSFSC231W") an inode no directory names], [A directory: left. A file
      with link count 0 or without data: the inode is cleared. Any other file:
      named #cmd("#inode") in #cmd("/lost+found"), link count 1
      (@ref-fsck-lf).],
    [#cmd("UFSFSC240W"), #cmd("UFSFSC241W")], [Sets the summary of the group and
      the totals of the superblock. When a file claims a part of the summary area
      (#cmd("UFSFSC220W")), no summary of a group is written, because the bytes are
      the data of that file\; #cmd("UFSFSC240W") then ends with
      #cmd("NOT REPAIRED"). The totals of the superblock are set all the same.],
  )
]

What it does not repair, because it is a decision about data, it reports with
the verdict #cmd("NOT REPAIRED") and keeps: a fragment that two inodes claim
(#cmd("UFSFSC220W")), a block pointer outside the data area (#cmd("UFSFSC212W")), a
type that does not exist (#cmd("UFSFSC210W")), an entry that names a free inode or
an inode that is not on the disk (#cmd("UFSFSC232W")), a directory chunk that
cannot be read (#cmd("UFSFSC233W")), a directory that no directory names, a size
that ends before the last block (#cmd("UFSFSC214W")) and a directory size that is
not a multiple of 512 (#cmd("UFSFSC215W")). It never frees the blocks of an inode
that has a pointer it cannot follow or a type it does not know. The directories
are not touched, except that a lost file is named in #cmd("/lost+found").

#idx("UFSFSC214W")
One #cmd("UFSFSC214W") is harmless: the one that is left when UFSD ended while a
file grew. It stays after #cmd("REPAIR"), so the run ends with return code 8.
@apx-messages-fsck-find says when the finding is that one and what to do.

The mark of the superblock is set after the passes. When #cmd("REPAIR") ends with
nothing left, the mark is set to clean and the program says
#cmd("UFSFSC102I SUPERBLOCK MARKED CLEAN") if it was not. When something is left,
the mark is set to not clean and the program says #cmd("UFSFSC102I SUPERBLOCK MARKED NOT CLEAN") if it was clean. #cmd("CHECK") never writes the mark. A
repair writes the superblock only when a count of it or the mark changed, and
the other blocks only when they changed. A repair that finds nothing and need not
set the mark writes nothing.

A disk that has cluster maps (a nonzero #cmd("fs_contigsumsize")), a shifted
cylinder group, other rotational tables than UFSD writes, a group block that
the tables do not fit, or superblock values that do not agree with each other,
is checked and not repaired. #cmd("REPAIR") says #cmd("UFSFSC151W") and runs as
#cmd("CHECK") (@ref-fsck-limits).

#idx("name", "twice in a directory")
#note[*A defect* (ufsd\#417): UFSFSCK does not look for a name that stands twice in one directory,
and can mark such a file system clean. A listing shows both entries, and a path finds only one of
them.]

== Lost Files <ref-fsck-lf>

#idx("lost+found")
A lost file is an inode in use that no directory names. The program counts every
reference to an inode in the directories. An entry named #cmd(".") or #cmd("..")
counts for the link count but does not name the inode.

#cmd("/lost+found") is found by name, in the root directory, as an entry that
reads #cmd("lost+found") in lower case. The inode it names must be a directory
and have a link count above 0. The program does not make the directory and does
not make it larger. It puts the entry of a lost file into an empty entry of the
directory or into the room behind an entry, in the blocks that the directory
already has. The entry has the name #cmd("#") followed by the number of the inode
in decimal and the type of the file; the inode gets link count 1, and nothing else
of it changes. A directory made by #cmd("mkdir") has one chunk of 512 bytes. An
entry of the name #cmd("#n") takes 12 to 16 bytes for an inode number below
10,000,000, so about thirty fit after the entries #cmd(".") and #cmd("..").

If there is no directory, the finding says #cmd("THERE IS NO /lost+found")
(#cmd("NO /lost+found") for #cmd("CHECK")). If the directory has no room, it says
#cmd("/lost+found HAS NO ROOM"). In both cases the verdict is #cmd("NOT REPAIRED"),
the inode stays as it was, and the return code is 8. A #cmd("CHECK") says
#cmd("WOULD GO TO /lost+found") when it finds the directory.

== Storage and the Work Area <ref-fsck-storage>

#idx("UFSFSCK", "storage")
The program takes one allocation at the start and frees it at the end:

#tab(caption: [The storage of UFSFSCK])[
  #table(columns: (1.7in, 1fr),
    [What], [Bytes],
    [Seven blocks], [7 times the block size: the record of the superblock, an
      inode block, a group block, a directory block or a map, and three indirect
      blocks.],
    [The work area], [16384, or the value of #cmd("WORK") times 1024.],
    [Eight bytes], [Rounding.],
    [Sixteen bytes for each group], [The expected summary of each cylinder
      group, in a second allocation.],
  )
]

The disk of 4 MB of the guide (blocks of 4096, one group) takes 28,672 + 16,384 +
8 + 16 = 45,080 bytes with the default, which #cmd("UFSFSC090I") shows. The
load module and the C library come on top of it. A work area from the statement
#cmd("WORK") is taken from the region of the step: a region that is too small
ends with #cmd("UFSFSC150E NO STORAGE FOR n BYTES").

The work area holds what the program must know about the whole disk. It is used
in two ways, and a disk that needs more than the area holds is read in more
passes, with the same findings:

- *The references of a window of inodes* (the pass #cmd("links")). It takes 17 bits
  for an inode, 16 for the count and one for the "named" mark. A window is
  (area in bytes times 8) divided by 17, rounded down to a multiple of 8, and at
  most all the inodes of the disk. The program reads all the directories once for
  each window. With 16 KB the window is 7,704 inodes, with 4 KB 1,920.
- *The map of the fragments in use of a window of groups* (the pass
  #cmd("blocks")). The window is as many whole groups as the area holds, a bit for
  each fragment. With 16 KB and groups of 16,384 fragments that is 8 groups, with
  4 KB it is 2.

The area must hold the map of one group, or the program ends with
#cmd("UFSFSC150E A GROUP OF n FRAGMENTS NEEDS A WORK AREA OF n BYTES, NOT n").
The report shows how many passes the program made over the directories and over
the blocks (#cmd("UFSFSC190I")). The example is a disk of 65 MB, 5 groups and 10,240 inodes, empty, checked with the
default work area (the first run) and then with #cmd("WORK 4"):

#screen(raw(read("../ex/ref-fsck/verbose.txt")))

#screen(raw(read("../ex/ref-fsck/verbose-small.txt")))

The first screen is the disk of 65 MB with the default: 1,616 records read, 2
passes over the directories and one over the blocks. The second is the disk of 4
MB with #cmd("WORK 4") (a single pass over the blocks and two over the
directories, because 2,048 inodes do not fit the window of 1,920). A record is
one read of one block, and a block that is read in two passes counts twice.

No static data is used, the largest stack frame is 624 bytes, and recursion is at
most three deep (the indirect blocks of an inode).

== Limits <ref-fsck-limits>

#idx("UFSFSCK", "limits")
A data set is checked when it holds a file system of format 2 (the superblock at
byte 8192, its magic number, and the inode format 2) and when the geometry is one
the program reads:

- The block size of the data set is 4096 or 8192 and the same as that of the
  file system (#cmd("UFSFSC020E"), #cmd("UFSFSC150E")).
- The fragment size is a power of two from 512 up to the block size, at most 8
  fragments to a block, and the fields of the superblock for fragments, inodes
  to a block and the shifts agree.
- The numbers of the geometry are in range: the groups, the inodes and fragments
  of a group (at most 32,767 inodes a group), the cylinders of a group, the
  summary area inside the disk.
- The file system has at most 16,777,216 blocks, which are the records of the
  data set: a block number of BDAM has 3 bytes. At a block size of 4096 this is
  64 GB.
- In every cylinder group the parts stand in this order and do not overlap: the
  copy of the superblock, the group block, the inode table, the data. They lie
  inside their group, also in a shorter last group and in a shifted one, and the
  summary area shares no fragment with the tables of a group.
- The data set holds the whole file system. The job step does not know the number
  of records of the data set, so it reads the last record of the file system
  before the passes begin. If it cannot, it ends with
  #cmd("UFSFSC150E CANNOT READ RECORD n, THE LAST ONE OF THE FILE SYSTEM"). This
  read is not counted in #cmd("UFSFSC090I").
- The map of the fragments of one group fits the work area.

A superblock with a number out of range, or with groups that are not laid out as
described here, ends with
#cmd("UFSFSC150E THE GEOMETRY OF THE FILE SYSTEM IS NOT ONE UFSFSCK READS"). A
file system with too many blocks ends with
#cmd("UFSFSC150E THE FILE SYSTEM HAS n RECORDS, MORE THAN 16777216 CANNOT BE ADDRESSED").
After these messages, and after the one about the last record, the return code is
12, in #cmd("CHECK") and in #cmd("REPAIR"), and nothing is written.

#idx("shifted cylinder group")
A disk that passes this is checked. It is repaired only when it also has no
cluster maps, no shifted group, one rotational position, tables that fit the
group block, and superblock values that agree with each other. Else
#cmd("REPAIR") says #cmd("UFSFSC151W") and checks only. A group is shifted when
#cmd("fs_old_cgoffset") and #cmd("fs_old_cgmask") of the superblock move its
tables away from the start of the group. A disk that UFSFMT wrote has no shifted
group.

#idx("superblock", "values that do not agree")
The superblock holds some values twice. They agree when all of these are true:

- The cylinders of a group times the sectors of a cylinder are the sectors of a
  group: #cmd("fs_old_cpg") times #cmd("fs_old_spc") equals #cmd("fs_fpg") times
  #cmd("fs_old_nspf").
- The inode table of a group ends where its data starts: #cmd("fs_ipg") divided
  by #cmd("fs_inopb"), times #cmd("fs_frag"), equals #cmd("fs_dblkno") minus
  #cmd("fs_iblkno").
- The size of the file system, #cmd("fs_old_size"), is a whole number of blocks.

The values of a disk that UFSFMT wrote agree, so a disk of UFSFMT where they do
not is damaged. The program then looks for the groups or their tables at the
wrong place, and the findings of the run can come from the wrong value alone. A
run that finds nothing ends with return code 0, also after #cmd("UFSFSC151W").
Restore the data set from a copy.

#note[*A defect* (ufsd\#540): #cmd("UFSFSCK") has no second value for some fields of
the superblock. When #cmd("fs_sblkno"), #cmd("fs_cblkno"), #cmd("fs_old_csaddr"),
#cmd("fs_cssize") or #cmd("fs_old_size") (by whole blocks) is slightly wrong,
#cmd("REPAIR") writes to the disk although the value stays wrong, and can end with
return code 4. Keep a copy of a data set whose superblock may be damaged before
you run #cmd("REPAIR") on it.]

A disk of format 1 is not read. The program ends with return code 12 and the message #cmd("UFSFSC150E THE DATA SET HOLDS NO FORMAT 2 FILE SYSTEM (NO SUPERBLOCK)").

#screen(raw(read("../ex/ref-fsck/err-noformat2.txt")))

The program finds the entries #cmd(".") and #cmd("..") and the name
#cmd("lost+found") by their bytes, in EBCDIC, as UFSD and UFSFMT write them.

== Messages and Streams <ref-fsck-streams>

#idx("SYSPRINT", "UFSFSCK")
#idx("SYSTERM", "UFSFSCK")
The messages of UFSFSCK go to one of two files:

#tab(caption: [Where the messages of UFSFSCK go])[
  #table(columns: (0.9in, 1fr),
    [File], [Messages],
    [#cmd("SYSPRINT")], [The banner #cmd("UFSFSC010I"), the progress and the
      report: #cmd("UFSFSC090I"), #cmd("UFSFSC100I") to #cmd("UFSFSC102I"),
      #cmd("UFSFSC110I") to #cmd("UFSFSC112I"), #cmd("UFSFSC190I"), every
      finding #cmd("UFSFSC200W") to #cmd("UFSFSC241W"), #cmd("UFSFSC221I"),
      #cmd("UFSFSC151W"), and #cmd("UFSFSC016I") and #cmd("UFSFSC099I") of
      #cmd("VERBOSE"). #cmd("QUIET") suppresses the informational ones.],
    [#cmd("SYSTERM")], [The warning #cmd("UFSFSC009W") and
      the errors #cmd("UFSFSC011E") to #cmd("UFSFSC025E") of the statements and the
      job. #cmd("QUIET") never suppresses them.],
  )
]

#cmd("UFSFSC150E") of the checker goes to both files. A message of the checker
has the identifier in its first ten characters, the seventh to ninth give the
number and the tenth the severity, as in all messages of UFSD. The text is in
upper case, except the name #cmd("lost+found")\; the version in the banner is
written as built, and the mode of an inode is in octal. A finding ends with one of three verdicts:
#cmd("REPAIRED"), #cmd("NOT REPAIRED"), and #cmd("NOT REPAIRED (CHECK)") for a run
of #cmd("CHECK"). The complete list with the exact texts is in
@apx-messages-fsck.

#screen(raw(read("../ex/ref-fsck/err-blksize.txt")))

#screen(raw(read("../ex/ref-fsck/err-nodd.txt")))

== The Report <ref-fsck-report>

#idx("report", "UFSFSCK")
Every run prints the banner (unless #cmd("QUIET")), then the lines of the
checker: #cmd("UFSFSC100I") for what is checked and the state of the superblock;
the findings, in the order of the passes; #cmd("UFSFSC101I") or
#cmd("UFSFSC102I") for the mark; #cmd("UFSFSC190I") with the totals; and last
#cmd("UFSFSC090I") with the records and the storage. The counts of
#cmd("UFSFSC190I") are: findings, of them repaired, of them left, the passes over
the directories and the passes over the blocks. Each line
#cmd("UFSFSC220W") counts as one finding, also the one that says #cmd("AND n MORE FRAGMENT(S)"). The lines #cmd("UFSFSC221I") are not findings. A run of #cmd("REPAIR") counts what the repair found: freeing an
inode makes the maps and the counts of its group wrong, and these are findings of
the same run (_UFSD User's Guide_, "An Inode Without a Name").

== Return Codes <ref-fsck-rc>

#idx("return codes", "UFSFSCK")
#tab(caption: [The return codes of UFSFSCK])[
  #table(columns: (0.6in, 1fr),
    [Code], [Meaning],
    [0], [Nothing was found. The disk is consistent. Superblock values that do
      not agree are no finding: a #cmd("REPAIR") names them with
      #cmd("UFSFSC151W") (@ref-fsck-limits). The mark of the superblock may still
      have been set (#cmd("UFSFSC102I")), or be not clean (#cmd("UFSFSC101I")).],
    [4], [A run of #cmd("REPAIR") found something and repaired all of it, and the
      disk is marked clean. Also #cmd("HELP").],
    [8], [Findings are left: a #cmd("CHECK") that found something, or a
      #cmd("REPAIR") that could not repair everything. In the second case the
      disk is marked not clean.],
    [12], [The disk was not checked: a statement error (#cmd("UFSFSC015E")), a
      DD that cannot be opened (#cmd("UFSFSC021E"), #cmd("UFSFSC022E")), a block
      size that is not 4096 or 8192 (#cmd("UFSFSC020E")), a data set that holds no
      file system of format 2 or one that the program cannot read, no storage, a
      record that cannot be read or written (#cmd("UFSFSC150E")).],
  )
]

A return code of 12 after the passes began may leave a #cmd("REPAIR") half done:
what the program had written stays. The count of #cmd("UFSFSC190I") is not
printed then. Run the program again.
