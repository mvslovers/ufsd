#import "../bookmaster/bookmaster.typ": *

= Configuring UFSD <ug-config>

#idx("configuration")
UFSD reads its configuration from one PARMLIB member when it starts. The
member names the root file system and the other file systems with the places
where they are mounted. This chapter shows the procedure that starts UFSD,
the member, and the rules by which UFSD reads it. Every parameter is listed in
the _UFSD Reference_.

== The Procedure <ug-config-proc>

#idx("procedure")
The procedure #cmd("UFSD") in #cmd("UFSD.SAMPLIB") is the started task. Copy
it into a procedure library of the started tasks (@ug-install-proc):

#screen(```
//UFSD     PROC M=UFSDPRM0,
//            D='SYS2.PARMLIB'
//UFSD     EXEC PGM=UFSD,REGION=4M,TIME=1440
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//UFSDPRM  DD  DISP=SHR,DSN=&D(&M),FREE=CLOSE
//SYSUDUMP DD  SYSOUT=*
```)

The shipped file carries the name #cmd("@LINKLIB@") in the #cmd("STEPLIB")
statement. The package puts the name of the library there when it is built,
so the copy in #cmd("UFSD.SAMPLIB") already reads #cmd("UFSD.LINKLIB").

#deflist(width: 1.3in,
  [#cmd("STEPLIB")], [The library with the load modules. UFSD, the SVC routine and
    the utilities are all loaded from there.],
  [#cmd("UFSDPRM")], [The configuration member. UFSD reads it once, at the
    start, and the procedure frees it afterwards.],
  [#cmd("SYSUDUMP")], [Where a dump goes if UFSD abends.],
  [#cmd("M")], [The member. The default is #cmd("UFSDPRM0").],
  [#cmd("D")], [The PARMLIB data set. The default is #cmd("SYS2.PARMLIB").],
)

The region is 4 MB, and the value 1440 for the time limit means that there is no limit. On
TK5 the data set #cmd("SYS2.PARMLIB") does not exist. Edit the default in your
copy, or override it when you start (@ug-install-parmlib):

#screen(```
S UFSD                              default configuration
S UFSD,M=UFSDPRM1                   another member
S UFSD,D='SYS1.PARMLIB'             another PARMLIB
S UFSD,M=UFSDPRM1,D='MY.PARMLIB'    both
```)

== The Member <ug-config-member>

#idx("UFSDPRM")
#idx("ROOT")
#idx("MOUNT")
The member has three kinds of statements, #cmd("ROOT"), #cmd("MOUNT") and
the optional #cmd("SVC"):

#screen(```
/* SYS2.PARMLIB(UFSDPRM0) */

ROOT     DSN(UFSD.ROOT)

MOUNT    DSN(HTTPD.WEBROOT.UFS)  PATH(/www)          MODE(RO)
MOUNT    DSN(IBMUSER.UFSHOME)    PATH(/u/ibmuser)    MODE(RW) OWNER(IBMUSER)
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)
```)

A statement is on one line. After the name of the statement come the
parameters, each as a keyword followed by a value in parentheses, in any
order. The data sets named must exist and be formatted (@ug-disks).

*ROOT.* There is one #cmd("ROOT") statement, and it is required. It names the
data set of the root file system, mounted on #cmd("/"). One megabyte is
enough, because the root holds only the directories where the other file
systems are mounted, and #cmd("/etc") with the two files of the identity
(@ug-config-idfiles). Clients can never write to the root: UFSD makes it
writable only while it creates the mount points, and switches it to read
only before the first client can reach it. A second #cmd("ROOT") statement
replaces the first. The root must be a disk of format 2. A disk of format 1 is
refused, and the server ends (@ug-config-f1).

*MOUNT.* A #cmd("MOUNT") statement names a data set, the path where it is
mounted, and optionally the mode and the owner:

#tab(caption: [The parameters of the MOUNT statement])[
  #table(columns: (1.6in, 1fr),
    [Parameter], [Meaning],
    [#cmd("DSN(name)")], [Required. The data set to mount.],
    [#cmd("PATH(/path)")], [Required. The absolute path of the mount point.],
    [#cmd("MODE(RO)") or #cmd("MODE(RW)")], [Read only or read/write. The
      default is read only. A file system is mounted read/write
      when it can be written. If it cannot, UFSD mounts it read only, also
      with #cmd("MODE(RW)"), and says #cmd("UFSD164I")
      (@ug-disks-f2-mount).],
    [#cmd("OWNER(userid)")], [Only this user ID may write to the file system
      (@ug-config-access).],
  )
]

A #cmd("MOUNT") statement without #cmd("DSN()") gets #cmd("UFSD102W"), and one
without #cmd("PATH()") gets #cmd("UFSD103W"). UFSD skips that statement and
reads on.

=== The Mount Points <ug-config-points>

#idx("mount point")
UFSD creates the directory for a mount point itself, in the file system that
holds it, when it processes the statement at the start. It does so even if
that file system is the read-only root. The new directory belongs to the
owner and group of the directory above it. The directory takes a free inode
and a directory entry on that file system, so a file system without a free
inode cannot hold a mount point. If the directory cannot be created, UFSD says
#cmd("UFSD122W") and tries the mount anyway. The file system is then
reachable by its path, but UFSD may not find the mount point on the file
system above and say #cmd("UFSD126W"). Release 2.0.0 and later: if a directory
on the way cannot be read, #cmd("UFSD122W") ends with #cmd("(RC=52)"), and
#cmd("UFSD126W") says #cmd("CANNOT BE READ ON PARENT DISK"): check the data set
of that file system. Keep free inodes on a file system that
holds many mount points, the root above all.

File systems may be nested. UFSD sorts the statements by the depth of the
path and mounts the shallow ones first, so the order in the member does not
matter for nesting. It matters when two statements name one data set and one of
them writes it: only the one that UFSD mounts first stays (see "Mounting at the
Start" in the _UFSD Reference_). In the example the path #cmd("/u/ibmuser") needs the directory
#cmd("/u"), which UFSD creates in the root.

A file system mounted at a place hides what its parent holds under that
path. Do not mount on a directory that has files in it.

=== How the Data Sets Are Opened <ug-config-open>

UFSD allocates each data set itself, and gives it the ddname #cmd("UFD00001")
and the following. The root is allocated with #cmd("DISP=OLD"). A child is
allocated with #cmd("DISP=OLD") if it is mounted read/write, and with
#cmd("DISP=SHR") if it is mounted read only. This has two results:

- No other job can use a read/write file system while UFSD runs. Another job
  that needs it must wait, or fail with an allocation error.
- A read only file system can be read by another job at the same time.

A file system that is asked for read/write is
allocated with #cmd("DISP=OLD") even when UFSD mounts it read only because it
cannot write it (#cmd("UFSD164I")). Give it #cmd("MODE(RO)") if another job is
to read it.

=== The Number of Mounts <ug-config-number>

UFSD has 64 places for file systems, and the root takes one. So at most 63
child mounts succeed, and a member may hold 63 #cmd("MOUNT") statements. A
64th gets #cmd("UFSD101W PARMLIB: TOO MANY MOUNT STATEMENTS (MAX 63)") when the
member is read, and so does every later one. The statements are kept in
storage while the member is read and freed before UFSD serves the first
request. If UFSD cannot get the storage for them, it says #cmd("UFSD107E"),
then #cmd("UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN"), and does
not start.

A mount that is made later with the console command (@ug-ops-mount) meets
the same limit of 64: on a full table it gets
#cmd("UFSD061E MOUNT: DISK TABLE FULL (64 SLOTS)").

With the root and 63 #cmd("MOUNT") statements, all of them disks of format 2, and
a group cache of 4 buffers (@ug-config-cgbuf), the start says:

#screen(raw(read("../ex/ug-config/mount64.txt")))

UFSD releases before 2.0.0 had 16 places and a member held 16 statements. The
16th statement was read, but its mount failed with #cmd("UFSD061E") and
#cmd("UFSD123W"), and the 17th and later got #cmd("UFSD101W").

== The SVC Number <ug-config-svc>

#idx("SVC", "number")
#idx("SVC NUMBER")
Clients reach UFSD through an SVC (@ug-intro-how). UFSD takes the SVC number
238 unless a statement names another one:

#screen(```
SVC      NUMBER(238)
```)

The number is from 200 to 255. Other products may use some of these numbers.
On the MVS/CE system of this book, the numbers 240 to 255 were in use and the
numbers 200 to 239 were free. The client reads the number from UFSD and
issues whatever UFSD has taken, so nothing is compiled into a client: a
change of the number needs no new link of the clients.

UFSD takes the slot as the last step of the start, when it is ready to answer
(@ug-ops-start). It looks at the slot first. A slot is free when it holds
the entry that MVS keeps for an SVC that nobody has defined (the address of
the system's own routine for an invalid SVC, and no lock request). If it holds
anything else, UFSD does not touch it. It says #cmd("UFSD168E") and stops. The
screen is the console of a system on which a program had taken SVC 240:

#screen(raw(read("../ex/ug-config/svc-notfree.txt")))

Name another number in that case. A statement with a number outside the
range stops the start, too, as does a statement without a number:

#screen(raw(read("../ex/ug-config/svc-range.txt")))

#screen(raw(read("../ex/ug-config/svc-nonumber.txt")))

The statement is read like the others (see the chapter on the UFSDPRM statements of the _UFSD Reference_): the word #cmd("SVC") in
upper case and a blank after it, and #cmd("NUMBER") with the value in
parentheses. If the member has two #cmd("SVC") statements, the last one counts.
With a number that is free, the start says which entry UFSD found and where its
routine is:

#screen(raw(read("../ex/ug-config/svc-other.txt")))

At a stop UFSD puts the entry back as it found it and says so with
#cmd("UFSD169I"). A cancel and an abend give the entry back, too
(@ug-recover).

== Access Control <ug-config-access>

#idx("access control")
#idx("OWNER")
UFSD decides on an access in three places, and in this order:

+ *The mode of the mount.* A file system mounted read only refuses every
  write: opening a file for writing, writing, creating or removing a
  directory, and removing a file. The client gets the return code
  #cmd("UFSD_RC_ROFS").
+ *The owner of the mount.* If the #cmd("MOUNT") statement has an #cmd("OWNER"),
  only a session of that user ID may write. The comparison is exact, case
  included. A session of any other user ID, and a session that has none, gets
  #cmd("UFSD_RC_EACCES"). The user ID of a session is the one of the ACEE of
  the program, unless the program is authorized and names another
  (@ug-config-identity). A program that is not authorized therefore writes to
  a mount with #cmd("OWNER(IBMUSER)") when it runs under #cmd("IBMUSER"), and
  to no other mount with an owner, and it cannot say that it is somebody else.
  A mount without #cmd("OWNER") accepts a write from any session, if it is
  read/write.
+ *The permission bits of the file and the directory.* Release 2.0.0 and later. The
  uid, the gid and the further groups of the session (@ug-config-identity) are
  held against the owner, the group and the mode of each file and directory that a
  call touches, for a read as well as for a write (@ug-config-perm). The refusal is
  #cmd("UFSD_RC_EACCES"), or #cmd("UFSD_RC_PERM") for what only an owner may do.

The first two checks are about a whole file system, and are for the administrator
who writes the member. The third is the one of every Unix system, and it
decides who may read, write and search each file and directory. A release before
2.0.0 had the first two only: it did not read the mode bits, and every session
could read every file of every mounted file system.

The owner stored in the root directory of a disk (the
#cmd("UID") of #cmd("UFSFMT")) and the #cmd("OWNER()") of the #cmd("MOUNT")
statement are two different things, and they can differ. #cmd("OWNER()") is a
name, and it limits who may write to the mount. The owner in the inode is a
number, the uid, and the third check compares it with the uid of the session.
The owner stored on a disk of format 2 is a number, and
#cmd("UFSFMT") writes 0 unless it is given a #cmd("UID"). A user ID such as
#cmd("IBMUSER") is a name. UFSD does not compare a number with a name, because
it has no way to map one to the other, so a #cmd("MOUNT") statement with
#cmd("OWNER(IBMUSER)") on such a disk gets no message (the start in
@ug-ops-start has three such mounts). UFSD compares the two only when both are
numbers or both are names. If they differ, it points out the difference with
#cmd("UFSD125W dsn ROOT OWNER=a, MOUNTED OWNER=b") when it mounts, and it
follows the #cmd("OWNER()"). A disk of format 2 stores numbers, so in release
2.0.0 the message appears when #cmd("OWNER()") is a number that is not the one
stored. In both cases the mount goes on. To change who may write to the mount, change the
#cmd("OWNER()"). To change who owns a file or a directory, use #cmd("ufs_chown")
(@ug-libufs-perm).

== Permissions of Files and Directories <ug-config-perm>

#idx("permissions")
#idx("mode bits")
#idx("rwxrwxrwt")
Release 2.0.0 and later. Every file and every directory has an owner (a uid), a
group (a gid) and twelve mode bits, and UFSD holds each call to them. The rules
are the ones of Unix, and the _UFSD Reference_ has the table of what each call
needs (the section "The Permission Check"). What the administrator has to know is
this:

- *A program is held to what it is.* A program that is not authorized is the user
  of its job, mapped through #cmd("/etc/passwd") and #cmd("/etc/group")
  (@ug-config-identity). An authorized program, a server such as FTPD, is
  #cmd("nobody") until it names a user, and #cmd("nobody") is an ordinary user
  with the uid 65534: it may do what the bits for the others allow, and what the bits
  for the owner and the group allow where it is the owner or in the group.
- *The user 0 passes every check.* Whoever the file #cmd("/etc/passwd") maps to
  the uid 0 is root for UFSD. The files are protected by their mode and by nothing
  else, so keep them writable for root and for nobody else. #cmd("UFSFMT") writes
  both files #cmd("rw-r--r--") and gives them, and the root directory, to the
  #cmd("UID") and #cmd("GID") that it was given (@ug-config-idsetup).
- *A new file system belongs to one user.* The root directory of a disk that
  #cmd("UFSFMT") formats has the mode #cmd("rwxr-xr-x") and belongs to its #cmd("UID")
  and #cmd("GID"). Only that user may make a file or a directory in it. For a
  directory that other users write in, such as #cmd("/tmp"), change the mode
  once: to #cmd("rwxrwxrwt") (#cmd("1777")) for a directory where everybody
  writes and nobody removes the files of the others, or give it to a group
  that they are in, with the bits #cmd("rwxrwx---"). The change is for the user 0,
  or for the owner of the directory (below).
- *A program that is authorized can become root for one call.* The program
  #cmd("UFSROOT") takes the path as its parameter, calls #cmd("ufs_setids") with the
  uid 0, and gives the directory the mode #cmd("1777"). It was run on the mount
  #cmd("/tmp") of a system whose file systems had been formatted with the #cmd("UID")
  1000 and the #cmd("GID") 100 of #cmd("IBMUSER"):

#code(read("../ex/ug-libufs/ufsroot.c"), numbers: true)

#screen(raw(read("../ex/ug-libufs/root-tmp.txt")))

  The first #cmd("ufs_chmod") came from #cmd("nobody") and was refused with 84, the
  second from the uid 0 and passed. The listing shows nine bits, so the sticky bit,
  which UFSD stores and honours, does not show in #cmd("rwxrwxrwx").
- *The owner of a directory may change its mode*, and a program that is not
  authorized, and runs for the owner, can do it with #cmd("ufs_chmod") (@ug-libufs-perm).
- *A mount that was set up for a release before 2.0.0 may stop working.* A server
  that was authorized, was #cmd("nobody") and wrote to a directory that was open to
  everybody on the mount (the mount had no owner) now meets the bits of the
  directory. Look at the mode of each directory that your servers write in, and at
  the owner of the files that they create: a new file belongs to the uid of the
  session that makes it (@ug-libufs-perm).

== Who a Program Is <ug-config-identity>

#idx("identity")
#idx("ACEE")
#idx("nobody")
UFSD gives each session an identity: a user number (the uid), a group number
(the gid), up to 16 further group numbers, and a name, the user ID of the
session. The name is what the #cmd("OWNER()") of a mount is compared with
(@ug-config-access). UFSD fixes the identity when the session is opened, and it
belongs to the session until the session ends. @ug-libufs-auth shows what a
program sees of it.

Where the identity comes from depends on whether the program is authorized.
The SVC routine finds that out on every call from the control blocks of the
caller. The program supplies neither the answer nor a user ID. A program is
authorized when its job step is APF authorized, or when it issues the SVC in
supervisor state or with a PSW key of 0 to 7. A batch program that calls
#cmd("clib_apf_setup") is authorized after the call.

#tab(caption: [Where the identity of a session comes from])[
  #table(columns: (1.5in, 1fr),
    [The program], [The identity of its session],
    [Not authorized], [The user ID of the ACEE of its address space, mapped
      through #cmd("/etc/passwd") and #cmd("/etc/group") to a uid, a gid and up
      to 16 further groups. The session is named for the user ID. A program with
      no ACEE is #cmd("nobody"), with uid and gid 65534, no further group and no
      user ID. A program whose user ID has no line in #cmd("/etc/passwd") is
      #cmd("nobody") as well, but its session keeps the user ID as its name. The
      program cannot change any of it: #cmd("ufs_setuser") and
      #cmd("ufs_setids") fail with the return code 84 (#cmd("UFSD_RC_PERM")).],
    [Authorized], [#cmd("nobody"), and no user ID, until the program calls
      #cmd("ufs_setuser") or #cmd("ufs_setids"). UFSD does not read the ACEE of
      such a program: the ACEE is one slot of the address space that every task
      of a server may swap. #cmd("ufs_setuser") names a user ID, which UFSD maps
      through the files, and #cmd("ufs_setids") gives the numbers.],
  )
]

A server that acts for many users, FTPD for one, calls #cmd("ufs_setuser") for
each user it serves, and so it has to be authorized. A program that works for the
user who runs it needs no authority and no call: it is that user. The user ID of the ACEE is in upper
case, as RAKF builds it, and the comparison with #cmd("OWNER()") is exact. A
mount with #cmd("OWNER(IBMUSER)") lets a program that is not authorized write
exactly when it runs under #cmd("IBMUSER").

UFSD reads the files at the start and at #cmd("F UFSD,REFRESH") (@ug-ops-refresh),
never for a request. A session that is open when the files change keeps the
identity it was given. The next session gets the new one.

#note[The user ID of the session is what the #cmd("OWNER()") of a mount is
compared with (@ug-config-access). The uid, the gid and the other groups are
what the permission bits of a file are held against (@ug-config-perm).]

=== The Files <ug-config-idfiles>

#idx("/etc/passwd")
#idx("/etc/group")
The files have the format of Unix. This is the pair that the program of
@ug-config-idedit writes, first #cmd("/etc/passwd"):

#screen(```
root:x:0:0:root:/:
nobody:x:65534:65534:nobody:/:
IBMUSER:x:1000:100:IBMUSER:/u/ibmuser:
MVSCE01:x:1001:100:MVSCE01:/u/mvsce01:
```)

and then #cmd("/etc/group"):

#screen(```
root:x:0:root
nobody:x:65534:
users:x:100:IBMUSER,MVSCE01
staff:x:50:IBMUSER
```)

#cmd("/etc/passwd") has one line for each user:
#cmd("name:x:uid:gid:comment:home:shell"). UFSD uses the name, the uid and the
gid, and ignores the second field and everything after the fourth.
#cmd("/etc/group") has one line for each group: #cmd("name:x:gid:member,member"). UFSD uses
the gid and the members. It does not keep the name of a group, so a group is its
gid. A user is a member of the groups whose line names the user, and the group
of the user's gid is not counted again. A session gets at most 16 of them, in
the order of the file.

#deflist(width: 1.5in,
  [Names], [A user name has 1 to 8 characters and no blank. UFSD turns it to
    upper case, so #cmd("ibmuser") in the file is #cmd("IBMUSER") in the ACEE. If a
    name stands in two lines, the first one counts. A member that has no line in
    #cmd("/etc/passwd") is left out, without a message.],
  [Numbers], [Digits only, at most 4 294 967 294.],
  [Lines], [A line of at most 255 characters. A blank line, and a line whose
    first character other than a blank or a tab is #cmd("#"), is skipped. A
    line ends at X'15', X'25' or X'0A', and blanks and X'0D' before the end are
    dropped. The characters are those of the compiler that built the program
    that wrote the file (EBCDIC), not ASCII.],
  [Limits], [1,024 users, 256 groups, 4,094 memberships. What is past a limit
    is skipped with #cmd("UFSD178W").],
)

UFSD looks for the files as a client does with the paths #cmd("/etc/passwd") and
#cmd("/etc/group"): in the root file system, or in a file system that is mounted
at #cmd("/etc"). A file system mounted there takes the place of the directory
#cmd("/etc") of the root, and the files are #cmd("passwd") and #cmd("group") at the
top of that file system. Something that is not a regular file is no file.

The table that UFSD builds takes what the files hold: 24 bytes, 16 for a user,
4 for a group and 4 for a membership. At the limits that is 33,808 bytes. The
start says what it read with #cmd("UFSD176I"). This is the line of the root
that is formatted in @ug-config-idsetup (three users, three groups and two
memberships):

#screen(```
UFSD176I IDENTITY: 3 USERS 3 GROUPS 2 MEMBERS 92 BYTES
```)

#tab(caption: [The messages about the files])[
  #table(columns: (2.2in, 1fr),
    [Message], [What it says],
    [#cmd("UFSD176I IDENTITY: n USERS n GROUPS n MEMBERS n BYTES")], [What UFSD kept, and the storage the table takes. 0 bytes: there is no table.],
    [#cmd("UFSD176I IDENTITY REFRESHED")], [The answer to #cmd("REFRESH"), after the line above.],
    [#cmd("UFSD177W /ETC/file NOT FOUND")], [There is no such file, or it is not a regular file. Without #cmd("passwd") every program that is not authorized is #cmd("nobody"). Without #cmd("group") no program gets a further group.],
    [#cmd("UFSD177W /ETC/file CANNOT BE READ")], [UFSD could not read the file, or a directory on the way to it. In the second case it does not know whether the file is there. At the start the file counts as empty. At a #cmd("REFRESH") the table that was there stays.],
    [#cmd("UFSD185W IDENTITY NOT REFRESHED, THE TABLE IN USE IS KEPT")], [A #cmd("REFRESH") could not read one of the two files. Rights that you took away in the files stay in force until a #cmd("REFRESH") succeeds.],
    [#cmd("UFSD178W /ETC/file LINE n: text")], [UFSD skipped the line. The text is #cmd("LINE TOO LONG"), #cmd("TOO FEW FIELDS") (fewer than four fields in #cmd("passwd"), fewer than three in #cmd("group")), #cmd("BAD NAME"), #cmd("BAD NUMBER"), #cmd("TABLE FULL") or #cmd("TOO MANY MEMBERSHIPS").],
    [#cmd("UFSD179E IDENTITY: NO STORAGE FOR n BYTES")], [UFSD could not get the storage. At the start it ends with the return code 8. At a #cmd("REFRESH") the table that was there stays.],
  )
]

=== Setting Up the Users <ug-config-idsetup>

#idx("UFSFMT", "OWNER")
#idx("/etc", "mount")
*A new root has the files.* #cmd("UFSFMT") writes #cmd("/etc/passwd") and
#cmd("/etc/group") on every disk of format 2 that it formats. They hold #cmd("root")
and #cmd("nobody") and, when the job has #cmd("OWNER") or #cmd("GROUP"), the user and the
group of those statements, with the numbers of #cmd("UID") and #cmd("GID"). The root of the
test system was formatted like this:

#screen(```
   FORCE
   OWNER    IBMUSER
   GROUP    USERS
   UID      1000
   GID      100
```)

#screen(raw(read("../ex/ug-config/id-fmt-root.txt")))

#cmd("UFSFMT72I") says what it wrote. A program that runs under #cmd("IBMUSER") is
now uid 1000 and gid 100 (@ug-libufs-who). Give #cmd("UID") and #cmd("GID"), or the
owner gets the numbers 0 and 0, and with them the uid of #cmd("root").

=== Changing the Users on a Running Server <ug-config-idedit>

#idx("/etc/passwd", "changing")
A client cannot write to the root once UFSD is up. To change the users of a
running server, keep the files on a small disk of their own, mounted at
#cmd("/etc"). Setting up that disk takes two starts of UFSD. After that, a
change needs no stop: a program writes the files, and #cmd("F UFSD,REFRESH")
puts them in use.

You need a user ID that has a line in #cmd("/etc/passwd") of the root.
#cmd("UFSFMT") writes that line when the job that formats the root has
#cmd("OWNER") (@ug-config-idsetup). The example uses #cmd("IBMUSER"), with uid
1000 and gid 100. A program of a user ID without a line is #cmd("nobody") and
cannot write the new disk.

#idx("return code", "72")
Do not mount an empty disk at #cmd("/etc") at once. The disk hides the
#cmd("/etc") of the root, UFSD finds no files, every program is
#cmd("nobody"), and #cmd("nobody") cannot create them: #cmd("ufs_fopen") fails
with the return code 72. The disk is therefore mounted at another place first,
here #cmd("/etcnew"), while the files of the root still say who you are.

*Format the disk.* The smallest size is enough (@ug-disks-space-f2). Allocate
and format it like any other disk (@ug-disks-alloc and @ug-disks-format).
Take #cmd("UID") and #cmd("GID") from your line, so that the root directory of
the new disk is yours:

#screen(```
   OWNER    IBMUSER
   GROUP    USERS
   UID      1000
   GID      100
```)

*Mount it beside #cmd("/etc").* Add the mount to the member
(@ug-config-points), and start UFSD again:

#screen(```
MOUNT    DSN(IBMUSER.UFSETC)     PATH(/etcnew)       MODE(RW) OWNER(IBMUSER)
```)

UFSD creates #cmd("/etcnew") in the root. The counts of #cmd("UFSD176I") are
still those of the files of the root:

#screen(raw(read("../ex/ug-config/id-start-etcnew.txt")))

*Write the files.* UFSD has no editor, so a program writes them. The one below
writes #cmd("passwd") and #cmd("group") into the directory that its parameter
names, or into #cmd("/etc") without a parameter. It is not authorized, and it
runs under #cmd("IBMUSER"): that is the #cmd("OWNER()") of the mount, and its
uid owns the root directory of the disk, so UFSD lets it write.

#code(read("../ex/ug-libufs/ufsetc.c"), numbers: true)

Build and run it like the first program (@ug-libufs-build and @ug-libufs-run).
The #cmd("EXEC") statement of this run is
#cmd("EXEC PGM=UFSETC,PARM='/etcnew'"):

#screen(raw(read("../ex/ug-config/id-etc-run.txt")))

*Move the disk to #cmd("/etc").* In the member, change #cmd("PATH(/etcnew)")
to #cmd("PATH(/etc)"), and start UFSD again. The statement belongs in the
member: the operator command #cmd("MOUNT") would mount at #cmd("/ETC"),
because the console folds the command to upper case (@ug-ops-mount), and
#cmd("/ETC") is not #cmd("/etc").

#screen(```
MOUNT    DSN(IBMUSER.UFSETC)     PATH(/etc)          MODE(RW) OWNER(IBMUSER)
```)

#screen(raw(read("../ex/ug-config/id-start-etc.txt")))

UFSD now reads the files of the new disk. #cmd("/etcnew") stays in the root as
an empty directory. The disk also has a directory #cmd("etc") of its own, with
the files that #cmd("UFSFMT") wrote. It shows as #cmd("/etc/etc"), and UFSD
does not read it.

*Change the users.* From here on UFSD keeps running. Change the text in the
program, build it again and run it without a parameter. For this run a line for
#cmd("MVSCE02") was added to #cmd("passwd"), and #cmd("MVSCE02") to the group
#cmd("users"):

#screen(```
MVSCE02:x:1002:100:MVSCE02:/u/mvsce02:
users:x:100:IBMUSER,MVSCE01,MVSCE02
```)

#screen(raw(read("../ex/ug-config/id-run-change.txt")))

Then tell UFSD to read the files again (@ug-ops-refresh):

#screen(raw(read("../ex/ug-config/id-refresh.txt")))

Every later change goes the same way. A program of #cmd("IBMUSER") is uid 1000
and gid 100 and in the group 50 (@ug-libufs-who).

*Keep your own line.* The two files belong to uid 1000 and are
#cmd("rw-r--r--"). If a change gives your user ID another uid, or
drops its line, #cmd("REFRESH") takes the files all the same, and the next run
of the program fails:

#screen(raw(read("../ex/ug-config/id-run-locked.txt")))

Then change the path in the member back to #cmd("/etcnew") and start UFSD
again. The files of the root say who you are, so the program, run with
#cmd("PARM='/etcnew'"), can write correct files. After that, move the disk to
#cmd("/etc") again.

*A line that cannot be used* is named by UFSD. The files of the first run, with
a line of #cmd("passwd") that has too few fields, one with a name of more than
eight characters, and a line of #cmd("group") with a gid that is not a number,
give:

#screen(raw(read("../ex/ug-config/id-refresh-bad.txt")))

UFSD kept everything else of the files, and the table is the one of the lines
that were right.

=== What the Identity Relies On <ug-config-idtrust>

#idx("security")
#idx("SVC 244", "RAKF")
"Only an authorized program says for whom it acts" holds only where a program
cannot authorize itself. A program can authorize itself with
#cmd("clib_apf_setup"), which uses the SVC 244 of RAKF (@ug-libufs-auth).

- UFSD needs SVC 244 to be secured by RAKF: the FACILITY profile
  #cmd("SVC244"), which is the default on MVS/CE. For a user who has no READ access
  to it the call fails with the return code 4 and the program stays unauthorized.
  On MVS/CE the profile gives READ to the groups #cmd("ADMIN"), #cmd("STARTED") and
  #cmd("STCGROUP"). A user with READ access can authorize a program and then call
  #cmd("ufs_setuser") for any user ID, uid 0 included. For UFSD that user is root.
- Where SVC 244 is not secured, any program can authorize itself and so say that
  it is anybody.
- The user ID of an ACEE is as trustworthy as the ACEE that RAKF builds. UFSD
  adds no check of its own. Whether SVC 244 is secured on TK5 was not examined
  for this book: look at it before you rely on the identity there.
- Whoever can write #cmd("/etc/passwd") decides who is root. The mode bits protect
  the files now (@ug-config-perm): they are #cmd("rw-r--r--") and belong to the
  user that formatted the disk, so that user, and root, may change them, and nobody
  else. Keep #cmd("/etc") on the root, which clients cannot write, or on a file
  system mounted with #cmd("OWNER()"), as in the task above. The owner of
  the files should be the user that keeps them, and no more.
- A line #cmd("root") with the uid 0 in #cmd("/etc/passwd") gives the uid 0 to a
  user #cmd("ROOT") of MVS, if there ever is one.

== The Rules of the Parser <ug-config-rules>

#idx("parser")
UFSD reads the member line by line. These rules are not obvious, and each
has caught somebody.

#deflist(width: 1.6in,
  [Upper case], [The words #cmd("ROOT") and #cmd("MOUNT") and the keywords are
    recognised in upper case only. #cmd("mount dsn(x.y) path(/z)") is an
    unrecognised statement. The values (data set names, paths) keep the case
    you write.],
  [A blank after the word], [The word #cmd("ROOT") or #cmd("MOUNT") must be
    followed by a blank. #cmd("MOUNT") at the end of a line is an
    unrecognised statement.],
  [Keyword and value], [A keyword must be directly followed by an opening
    parenthesis, and it must be preceded by a blank or the start of the line.
    The value runs up to the first closing parenthesis. A blank inside the
    parentheses becomes part of the value.],
  [One line], [A statement is one line of at most 511 characters.],
  [Comments], [A line whose first non-blank characters are #cmd("/*") starts a
    block comment. It ends in the first line that has #cmd("*/"), which may
    be the same one. UFSD skips all of that line: text after the #cmd("*/")
    is lost. A line whose first non-blank character is #cmd("#") is a comment
    line. A #cmd("#") anywhere else is data, because the characters
    #cmd("@"), #cmd("#") and #cmd("$") are valid in data set names. There is
    no trailing comment.],
  [Lengths], [A data set name is cut after 44 characters, a path after 127
    and an owner after 8. UFSD does not warn.],
  [The mode], [The mode is read/write only if the value begins with the
    letters #cmd("RW"). Anything else, such as #cmd("rw"), #cmd("R/W") or a
    mistyped #cmd("MODE(WR)"), is read only, without a message. Check the
    mode with #cmd("MOUNT LIST") after the start (@ug-ops-mount).],
  [Unknown statements], [A line that is neither a comment nor a #cmd("ROOT")
    or #cmd("MOUNT") statement gets #cmd("UFSD104W") with its first 40
    characters, and UFSD goes on.],
  [The block size], [The statement #cmd("ROOT") accepts #cmd("BLKSIZE(n)"),
    with a suffix #cmd("K") or #cmd("M"). UFSD ignores the value in release
    2.0.0. The block size of a file system is the one with which it was
    formatted.],
  [The block buffers], [Release 2.0.0 and later. The statement #cmd("ROOT")
    accepts #cmd("BLKBUF(n)"), the number of block buffers for the file
    systems of format 2 (@ug-config-blkbuf).],
  [The group buffers], [Release 2.0.0 and later. The statement #cmd("ROOT")
    accepts #cmd("CGBUF(n)"), the number of group buffers for the file
    systems of format 2 (section "Setting the Number of Group Buffers" below).],
)

== Setting the Number of Block Buffers <ug-config-blkbuf>

#idx("BLKBUF")
#idx("block buffer")
This section applies to release 2.0.0 and later, and only to file systems
that are mounted read/write. A file system that is mounted read only does not
use block buffers. If you mount none read/write, you can leave #cmd("BLKBUF")
out: UFSD takes no storage for the buffers.

A file system of format 2 keeps its data in blocks of 4096 bytes, and a change
to part of a block means that the block is read, changed and written again.
UFSD keeps the blocks that it used last in storage, so that it need not read
them again. The number of these blocks is the number of block buffers. One set
of buffers serves all mounted file systems. It does not grow with the number of
sessions or of open files.

The statement #cmd("ROOT") sets the number:

#screen(```
ROOT     DSN(UFSD.ROOT) BLKBUF(16)
```)

The default is 8. The number can be 1 to 64. Choose it by the number of files
that clients write at the same time: when UFSD appends to several files in
turn, each file needs one buffer, or UFSD reads a block again at almost every
append. The storage is one allocation of the started task, taken when the first
file system of format 2 is mounted read/write and given back when the last one
is unmounted. With 8 buffers it is 36,864 bytes, with 64 buffers 266,240 bytes
(section "The Block Buffer" in the _UFSD Reference_).

If you write a number above 64, UFSD says #cmd("UFSD162W PARMLIB: BLKBUF(n) ABOVE 64, USING 64"), uses 64 and goes on. A change of the member takes effect at the next
start.

#idx("UFSD183W")
The storage comes out of the region of the step (@ug-config-proc). If a
read/write mount cannot get the storage for the block buffers or for the group
buffers, UFSD mounts that file system read only and does not change it. It says
#cmd("UFSD183W dsn: NOT ENOUGH STORAGE FOR THE DISK BUFFERS") and
#cmd("UFSD164I"). The disk needs no new format. Ask for a larger
#cmd("REGION"), or write smaller numbers for #cmd("BLKBUF") and #cmd("CGBUF"),
and start UFSD again.

A request takes its work buffers from the same region while it runs. When one
cannot be had, the request fails, and the disk is not marked clean at its
unmount or at the stop (#cmd("UFSD182W"), @ug-recover-f2-io).

When UFSD unmounts a file system or stops, it writes what the buffers hold for
that file system before it marks the disk clean. If a write of this close
fails, the console shows #cmd("UFSD130W"), the disk is not marked clean, and
UFSD tries once more to write what the buffers still hold, the group blocks
first (@ug-config-cgbuf). If a block of the block buffers cannot be written
then either, the console shows
#cmd("UFSD163W BLOCK BUFFER WRITEBACK FAILED FOR DSN=dsn"). The same message
comes when the group blocks cannot be written: UFSD then writes none of the
blocks that the block buffers hold for the file system. The unmount or the stop
goes on, and the changes that were not written are lost. Check the file system
before you use it again (@ug-recover).

== Setting the Number of Group Buffers <ug-config-cgbuf>

#idx("CGBUF")
#idx("group cache")
#idx("group buffer")
This section applies to release 2.0.0 and later, and only to file systems
that are mounted read/write. A file system that is mounted read only does not
use group buffers. If you mount none read/write, you can leave #cmd("CGBUF")
out: UFSD takes no storage for the buffers.

A file system of format 2 is divided into cylinder groups. Each group has a
block of its own with the tables of the free inodes and of the free blocks of
the group. When UFSD allocates a block or an inode, it reads the block of the
group, changes it and writes it again. UFSD keeps the group blocks that it used
last in storage, in group buffers, so that it need not read them again. One set
of group buffers serves all mounted file systems. It does not grow with the
number of file systems, of sessions or of open files, and no group buffer is
reserved for a file system. One group buffer is enough for every file system
to work. With more buffers UFSD reads group blocks from disk less often.

The statement #cmd("ROOT") sets the number:

#screen(```
ROOT     DSN(UFSD.ROOT) BLKBUF(16) CGBUF(16)
```)

The default is 8. The number can be 1 to 64. The storage is one allocation of
the started task, taken when the first file system of format 2 is mounted
read/write and given back when the last one is unmounted. It holds the group
buffers and one
more buffer for indirect blocks. With 8 group buffers it is 40,960 bytes, with
1 buffer 12,288 bytes and with 64 buffers 270,336 bytes (section "The Group
Cache" in the _UFSD Reference_). The storage for the block buffers comes in
addition (@ug-config-blkbuf). Without the storage for the group buffers, a
file system is mounted read only with #cmd("UFSD183W"), as described there.

If you write a number above 64, UFSD says #cmd("UFSD164W PARMLIB: CGBUF(n) ABOVE 64, USING 64"), uses 64 and goes on. A change of the member takes effect at the next
start.

When UFSD unmounts a file system or stops, it writes the group blocks that the
buffers hold for that file system before it marks the disk clean. If a write of
this close fails, the console shows #cmd("UFSD130W"), the disk is not marked
clean, and UFSD tries once more to write what the buffers still hold. If a
group block cannot be written then either, or one was dropped unwritten
earlier, the console shows
#cmd("UFSD165W GROUP CACHE WRITEBACK FAILED FOR DSN=dsn"). #cmd("UFSD163W")
comes before it, because the block buffers of the file system are not written
then (@ug-config-blkbuf). The unmount or the
stop goes on, and the changes that were not written are lost. Check the file
system before you use it again (@ug-recover).

== When the Member Cannot Be Used <ug-config-failure>

#idx("startup failure")
Some faults in the member make the start fail, and some are only reported.

#tab(caption: [Faults in the configuration])[
  #table(columns: (2.3in, 1fr),
    [What happened], [What UFSD does],
    [The member cannot be opened (#cmd("UFSD100W")).], [The start fails. The text
      says #cmd("USING DEFAULTS"), but there are none. UFSD says
      #cmd("UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN"), and the
      step ends with RC 8.],
    [The member cannot be read to the end (#cmd("UFSD106E")): an input/output
      error, a spanned record, a block that is longer than the block size (in
      a concatenation that of the first data set) or a damaged data set.],
    [The same: #cmd("UFSD061E") and RC 8. A member that is read in part is not
      used.],
    [There is no #cmd("ROOT") with a #cmd("DSN()") (#cmd("UFSD105W")).], [The
      same: #cmd("UFSD061E") and RC 8.],
    [The root cannot be mounted.], [#cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN") and RC 8. The message before it says why: a
      data set that does not exist (#cmd("UFSD120E")), no storage to read the last
      block (#cmd("UFSD188E")), a disk of
      format 1 (#cmd("UFSD041E"), @ug-config-f1), a data set that is not a
      file system (#cmd("UFSD044E")), or a superblock that UFSD does not accept
      (#cmd("UFSD124E"), @ug-disks-f2-ds).],
    [The data set of the root is shorter than its file system (release 2.0.0 and
      later).], [UFSD says #cmd("UFSD063E") and #cmd("UFSD187W") and starts.
      Restore the data set soon (@ug-ops-mount).],
    [A child cannot be mounted.], [#cmd("UFSD123W CANNOT MOUNT DSN=... ON ...") and the
      same messages as for the root, #cmd("UFSD041E") for a disk of format 1
      among them. UFSD starts without that file system.],
    [A statement is wrong (#cmd("UFSD101W") to #cmd("UFSD104W")).], [UFSD skips
      the statement and goes on.],
    [The #cmd("SVC") statement has no #cmd("NUMBER()") (#cmd("UFSD174E")), or
      a number that is not from 200 to 255 (#cmd("UFSD172E")).], [The member
      is read to the end. Then UFSD says #cmd("UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN")
      and the step ends with RC 8.],
    [The SVC number is not free (#cmd("UFSD168E")).], [The start fails after
      the file systems are mounted. UFSD stops as for any end of the start and
      the step ends with RC 8 (@ug-config-svc).],
    [#cmd("BLKBUF") is above 64 (#cmd("UFSD162W")).], [Release 2.0.0 and later.
      UFSD uses 64 block buffers and goes on.],
    [#cmd("CGBUF") is above 64 (#cmd("UFSD164W")).], [Release 2.0.0 and later.
      UFSD uses 64 group buffers and goes on.],
  )
]

The start of a server that comes up with a file system missing is the
worst case, because it looks healthy. After every change of the member, read
the lines #cmd("UFSD060I") and #cmd("UFSD040I") of the start (@ug-ops-start),
and check the table with #cmd("/F UFSD,MOUNT LIST").

== A Disk of Format 1 <ug-config-f1>

#idx("format 1", "refused")
#idx("UFSD041E")
#idx("UFSD123W")
UFSD 2.0.0 mounts disks of format 2 only. A data set of format 1 is what the
releases before 2.0.0 wrote, and what #cmd("UFSFMT") writes when it is told
#cmd("FORMAT 1"). UFSD opens the data set and reads it only far enough to tell
what it is. It finds the boot block of format 1, says #cmd("UFSD041E") with the
generated DD name of the data set, releases the data set and goes on. It never
writes to the data set.

*As the root,* the refusal ends the start. #cmd("UFSD061E") follows, the server
shuts down by itself without #cmd("UFSD001I"), and the step ends with the return
code 8:

#screen(raw(read("../ex/ug-config/root-f1.txt")))

*As a #cmd("MOUNT") statement of the member,* only that mount fails. UFSD says
#cmd("UFSD041E") and then #cmd("UFSD123W"), reads on, and the server comes up
with the other file systems. The example is the member

#screen(```
ROOT     DSN(UFSD.ROOT)
MOUNT    DSN(IBMUSER.DOC.F1)     PATH(/f1)    MODE(RW)
MOUNT    DSN(IBMUSER.DOC.HOME)   PATH(/f2)    MODE(RW)
```)

where the second statement names a disk of format 1 and the third one a disk of
format 2:

#screen(raw(read("../ex/ug-config/member-f1.txt")))

The mount point #cmd("/f1") was made in the root before the mount was tried,
and it stays there (@ug-config-points).

*As the console command #cmd("MOUNT"),* the refusal is #cmd("UFSD041E") and
nothing else. Nothing is mounted, and the server goes on. The example gives the
same data set twice, with #cmd("MODE=RO") and with #cmd("MODE=RW"). The DD names
differ because the number counts up with each try:

#screen(raw(read("../ex/ug-ops/mount-f1.txt")))

The message names #cmd("UFSMIGR"), the program that converts a disk of format 1
to format 2 on MVS (@ug-disks-migr). The section "Converting a Disk of Format 1"
(@ug-disks-convert) also describes the way over a host with #cmd("ufsd-utils"). The
upgrade to release 2.0.0 is in @ug-install-format2.

== Examples <ug-config-examples>

A root and nothing else:

#screen(```
ROOT     DSN(UFSD.ROOT)
```)

A web server with content and a scratch area:

#screen(```
ROOT     DSN(UFSD.ROOT)
MOUNT    DSN(HTTPD.WEBROOT.UFS)  PATH(/www)          MODE(RO)
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)
```)

Several users, each with a home that only the user can change:

#screen(```
ROOT     DSN(UFSD.ROOT)
MOUNT    DSN(HTTPD.WEBROOT.UFS)  PATH(/www)          MODE(RO)
MOUNT    DSN(IBMUSER.UFSHOME)    PATH(/u/ibmuser)    MODE(RW) OWNER(IBMUSER)
MOUNT    DSN(MVSCE01.UFSHOME)    PATH(/u/mvsce01)    MODE(RW) OWNER(MVSCE01)
MOUNT    DSN(MVSCE02.UFSHOME)    PATH(/u/mvsce02)    MODE(RW) OWNER(MVSCE02)
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)
```)

A file system you do not need now can stay in the member as a comment line:

#screen(```
# MOUNT    DSN(UFSD.ARCHIVE)      PATH(/archive)     MODE(RO)
```)

A change of the member takes effect at the next start. A mount made with the
operator command lasts until UFSD stops (@ug-ops-mount).
