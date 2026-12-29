#import "../bookmaster/bookmaster.typ": *

= Introducing UFSD <ug-intro>

#idx("UFSD", "purpose")
UFSD (ufsd) is a started task for MVS 3.8j that keeps Unix-like file systems
and hands them to other programs. A program in another address space asks
UFSD to open a file, read it, write it, list a directory or create one, and
names the file by a path such as #cmd("/www/index.html"). UFSD is the one
place that reads and writes the disks. The programs that use it today are the
HTTP server HTTPD (httpd) and the FTP server FTPD (ftpd), and any program
that is linked with the client library #cmd("libufs") can do the same
(@ug-libufs).

== File Systems and Mounts <ug-intro-fs>

#idx("file system")
#idx("mount")
Each file system is one BDAM data set that holds a formatted image: a superblock,
the tables of inodes and the data blocks. The data set is
created and formatted by you before UFSD starts (@ug-disks). UFSD never
allocates or formats a disk by itself.

Release 2.0.0 and later: a file system is of format 2, the file system UFS of
4.4BSD (@ug-disks-f2). The earlier releases used the V7 layout, which is
format 1. UFSD 2.0.0 does not mount a disk of format 1: it refuses it and never
writes it (@ug-config-f1). #cmd("UFSFMT") writes format 2 unless it is told
#cmd("FORMAT 1").

All file systems form one tree. The first one is the _root_ and is mounted on
#cmd("/"). Every other one is mounted on a directory of a file system that is
already in the tree:

#screen(raw("/                  UFSD.ROOT          (root)
/www               HTTPD.WEBROOT.UFS  read only
/u/ibmuser         IBMUSER.UFSHOME    read/write, owner IBMUSER
/tmp               UFSD.SCRATCH       read/write"))

The configuration member #cmd("UFSDPRM0") lists the data sets and the places
where they are mounted (@ug-config). The operator can add and remove a mount
while UFSD runs (@ug-ops-mount).

== How UFSD Works <ug-intro-how>

#idx("subsystem", "UFS2")
#idx("SVC")
UFSD is a started task with the job name #cmd("UFSD"). It also registers an
entry of the subsystem name #cmd("UFS2"), through which clients find it. The
two names differ on purpose: MVS starts a task over a registered subsystem of
the same name in a different way, and that way does not find the procedure in
the usual procedure library.

At the start UFSD does the following:

+ It gets a block of common storage (CSA) for its control blocks, its
  request blocks, its buffers and its trace table.
+ It registers the subsystem entry #cmd("UFS2") and loads a small routine,
  #cmd("UFSDSVC"), into the common storage.
+ It opens the data sets that the configuration names and mounts them.
+ Last, when everything is ready, it takes one SVC number, 238 unless the
  configuration says otherwise (@ug-config-svc), and points it at the routine.

A client program finds UFSD through the entry #cmd("UFS2") and issues that
SVC. The routine runs in the address space and the task of the client. It
copies the request into the common storage, puts it on a queue, wakes UFSD,
and waits. UFSD takes the requests from the queue one at a time, does the work
on the disk, and posts the client. The routine copies the answer back to the
client. The client stays in its own address space and runs under its own
authority: it needs none. The routine copies in and out with the storage key
of the client, so that a program cannot make UFSD read or write storage that
the program itself may not use.

UFSD releases before 2.0.0 used the subsystem interface of MVS (the SVC 34
with the subsystem name #cmd("UFS1")) and a router, #cmd("UFSDSSIR"). That
way needed an authorised caller. It is gone, and so is the module
(@ug-install-upgrade).

UFSD handles one request at a time. A slow disk access delays the requests
of all clients behind it. This suits a web server with static content and a
FTP server with a few users. It does not suit a heavy parallel load.

== What UFSD Does Not Do <ug-intro-limits>

#idx("limits")
#idx("access control")
- *UFSD knows who a program is, and it trusts what an authorized program says.*
  A file system is mounted read only or read/write, and a read/write mount can
  name one user ID that may write to it. The permission bits of each file and
  directory are held against the uid, the gid and the groups of the session
  (@ug-config-perm). The user of a program that is not authorized is the one of
  its ACEE, and the program cannot change it. An authorized program names the
  user it acts for (@ug-config-identity), and UFSD does not check the name: a
  program that can authorize itself can be anybody, root included
  (@ug-config-idtrust). The permission bits protect a user from the others, and not
  from an authorized program. Releases before 2.0.0 had no check of the bits, and
  every program could read every file.
- *Every program can reach UFSD.* A client needs no authority since release
  2.0.0. The common storage can be read by every program on the system, and
  UFSD's requests and answers pass through it: the paths, the names and the
  contents of files that other programs send or read are visible there to any
  user of the system, while they are in flight and in the buffers after.
- *Two writers of one file are not serialised.* The programs that use the
  same file must agree among themselves who writes when.
- *A file has at most 4 GB − 1 bytes.* A file holds 12 direct blocks and
  the blocks that a single, a double and a triple indirect block lead to (the
  chapter "Limits and Disk Format" of the _UFSD Reference_ has the table). The
  size of a file is a 32-bit number, which ends a file at 4 294 967 295 bytes,
  and a disk of 4096-byte blocks is smaller than that. UFSD releases before
  2.0.0 did not follow the double indirect block, so a file ended at 4.06 MB at
  the block size 4096. UFSD cannot read a file of 4 GB or more
  (@ug-disks-f2-ds).
- *A file system has a fixed number of inodes.* It is set when the disk is
  formatted (@ug-disks-space). A directory takes an inode, too.
- *The sizes of the tables are fixed* when UFSD is built:

#tab(caption: [Fixed sizes of UFSD 2.0.0])[
  #table(columns: (1fr, auto),
    [What], [Number],
    [Mounted file systems, the root included], [64],
    [Mount statements in the configuration], [63],
    [Client sessions at the same time], [64],
    [Open files in one session], [64],
    [Open files in all sessions together], [256],
    [Request blocks in the common storage], [32],
    [Data buffers of 4096 bytes in the common storage], [16],
    [Entries in the trace table], [256],
    [Longest name in a directory], [255 characters (release 2.0.0 and later\;
      59 before)],
  )
]

Because the root counts as one of the 64 file systems, at most 63 further
file systems can be mounted, and a member holds at most 63 mount statements.
UFSD releases before 2.0.0 held 16 file systems.

== What Is in the Package <ug-intro-package>

#idx("package")
UFSD comes as a release on GitHub, in the repository mvslovers/ufsd. Release
2.0.0 has four product files, which the table lists. Only the first is needed
for an installation. The release also has the User's Guide and the Reference
as PDF files, and #cmd("SHA256SUMS"), the checksums of all these files.

#tab(caption: [The files of the release 2.0.0])[
  #table(columns: (2.4in, 1fr),
    [File], [Contents],
    [#cmd("ufsd-2.0.0-dist.zip") or #cmd("ufsd-2.0.0-dist.tar.gz")], [The
      installation package: the two XMIT files, the three JCL jobs and a
      README, the installation guide as a text file (@ug-install-files).],
    [#cmd("ufsd-2.0.0-load.xmit")], [The load modules alone, as an XMIT
      file. It is also in the installation package.],
    [#cmd("ufsd-2.0.0-lib.tar.gz")], [The headers and #cmd("libufs.a") for
      programs that use UFSD. It is not needed to install or run UFSD.],
  )
]

The installation package holds these files (@ug-install-files). Six load
modules come from them:

#deflist(width: 1.2in,
  [#cmd("UFSD")], [The server, the started task.],
  [#cmd("UFSDSVC")], [The SVC routine that UFSD loads into the common
    storage.],
  [#cmd("UFSDCLNP")], [The cleanup utility for the common storage after a
    failure (@ug-recover).],
  [#cmd("UFSFMT")], [The utility that formats a data set as a file system
    (@ug-disks).],
  [#cmd("UFSFSCK")], [The utility that checks, and repairs, a file system of
    format 2 (@ug-recover-f2).],
  [#cmd("UFSMIGR")], [The utility that converts a file system of format 1 into
    one of format 2 (@ug-disks-migr).],
)

== How to Read This Book <ug-intro-read>

A new installation follows the chapters in the order of the book:
@ug-install installs the product, @ug-disks creates the disks, @ug-config
describes them to UFSD, and @ug-ops starts it. @ug-recover and @ug-remove are
for the day something goes wrong and the day UFSD leaves the system. Every
command, parameter and message, with all its details, is in the _UFSD
Reference_.

The screens with console text and job output are real. They were taken from
UFSD running on TK5 in a test system, and only the time stamp and the job
name that the console puts before each message are left out. The screens of
the installation, the formatting and the removal come from UFSD 1.5.2; the others were taken from UFSD 1.5.0, and the chapter on
libufs says which versions it used. The screens of the start, the stop, the
recovery after a cancel, the cleanup program and the SVC (@ug-config-svc) come
from builds of the source tree that became release 2.0.0 (their banners read
2.0.0-DEV, and 2.0.0-RC1 on the start screen with six file systems). So do the screens of the mounts, of #cmd("MOUNT LIST"), #cmd("STATS")
and #cmd("REBUILD"), of the identity of a session (@ug-config-identity and
@ug-libufs-who), of the reports of #cmd("UFSFMT") with #cmd("UFSFMT72I"), and of the refusal of a disk of format 1 (@ug-config-f1),
which ran on MVS/CE, and of the conversion of a disk of format 1 with
#cmd("UFSMIGR") (@ug-disks-migr), which ran on MVS/CE with the banner of
2.0.0-dev. Where a screen comes from a build of the
source tree that became release 2.0.0 (its banner reads 1.6.0-DEV, its FMID
#cmd("TUFS160")), the text says so. The examples use
the user ID HERC01 and the data sets of that test system. Replace them with your
own names.
