#import "../bookmaster/bookmaster.typ": *

= Messages <apx-messages>

#idx("messages", "list")
This appendix lists every message that UFSD, its cleanup program UFSDCLNP, the
format utility UFSFMT, the consistency check UFSFSCK and the conversion program
UFSMIGR can issue, in the order of the numbers. Each text is
the one in the code of release 2.0.0. The messages #cmd("UFSD162W"),
#cmd("UFSD163W"), #cmd("UFSD164W"), #cmd("UFSD164I"), #cmd("UFSD165W"),
#cmd("UFSD166E"), #cmd("UFSD107E"), #cmd("UFSD167I") to #cmd("UFSD175W")
(the SVC), #cmd("UFSD176I") to #cmd("UFSD179E") (the identity of a session),
#cmd("UFSD180E") (the lock table), #cmd("UFSD181W") and #cmd("UFSD182W") (the
clean mark) and #cmd("UFSD183W") (the disk buffers) are
new in release 2.0.0.
In the same release the texts of
#cmd("UFSD026E"), #cmd("UFSD027E"), #cmd("UFSD035I"),
#cmd("UFSD036I"), #cmd("UFSD097W"), #cmd("UFSD144I") and #cmd("UFSD146I")
changed, and #cmd("UFSD093E") is gone, because the SSI router
#cmd("UFSDSSIR") of the earlier releases was replaced by the SVC routine.
The message #cmd("UFSD041E") is new in release 2.0.0, which mounts no disk of
format 1. So is #cmd("UFSD185W"), which says that a #cmd("REFRESH") kept the old table.
The message #cmd("UFSD184E"), which refuses a second mount of a data set, and
the messages #cmd("UFSD186E") to #cmd("UFSD188E"), for the read of the last
block of a file system at the mount, are not new: release 1.5.4 issues them,
too. The messages of the free lists and of the scans of earlier
releases (#cmd("UFSD062E"), #cmd("UFSD070I"), #cmd("UFSD073I"),
#cmd("UFSD074I"), #cmd("UFSD075E"), #cmd("UFSD076I"), #cmd("UFSD158I"),
#cmd("UFSD159W"), #cmd("UFSD160I") and #cmd("UFSD161W")) are gone with them.

A message of UFSD or UFSDCLNP has the form #cmd("UFSDnnnx"), a message of the
format utility #cmd("UFSFMTnnx"), a message of the consistency check
#cmd("UFSFSCnnnx"), a message of the conversion program #cmd("UFSMIGnnnx"). The letter at the end is the severity:
#cmd("I") information, #cmd("W") warning, #cmd("E") error. Some numbers are used with more than one letter (#cmd("UFSD045E") and
#cmd("UFSD045I") are different messages, and so are #cmd("UFSD164W") and
#cmd("UFSD164I")), so look for the whole id.

In the texts, #cmd("n") stands for a number, #cmd("xxxx") for a number in
hexadecimal, #cmd("dsn") for a data set name, #cmd("ddname") for a DD name,
#cmd("path") for a path, #cmd("owner") and #cmd("group") for a name, and
#cmd("text") for text that varies.

== UFSD and UFSDCLNP <apx-messages-ufsd>

All messages of UFSD and UFSDCLNP are plain WTO messages to the console. UFSD
sets no routing code and no descriptor code. The texts are in upper case except
where a text shows a value as it is. A line is never longer than about 124
characters. UFSDCLNP has no prefix of its own; its messages are the numbers 140
to 157, shared with the reclaim of the start. An id can have more than one
text; each text has its own line. A number that UFSD uses for the success and
for the failure of one thing (for example #cmd("UFSD046E") and
#cmd("UFSD046I")) has one line for each id.

Not every message of the E kind ends the start. Where the start ends, the
table says "return code 8"; an E message about one file system, for instance
the failed mount of a file system other than the root, lets the start go on.


=== Start and Stop (000 to 009) <apx-messages-start>

#tab(caption: [Messages 000 to 009])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD000I UFSD version (commit) STARTING")], [The first message of every start. It carries the version and the commit of the build, in upper case.],
    [#cmd("UFSD001I UFSD version READY -- n DISKS, nK CSA, n SESSIONS, n FILES")], [The start is complete and UFSD serves clients. The numbers are the file systems mounted, the common storage taken in kilobytes, the session slots and the file slots.],
    [#cmd("UFSD002E UFSD NOT STARTING -- RECLAIM REFUSED")], [The start found the anchor of an earlier run that it must not free. The message before it says why: the server is running (UFSD155W), it is still stopping (UFSD189W), or the address space could not be checked (UFSD156W). Return code 8. After UFSD189W, start UFSD again when the stop has said UFSD099I. After UFSD156W, if no UFSD is running, run UFSDCLNP: see "The Cleanup Program UFSDCLNP" in the _UFSD User's Guide_.],
    [#cmd("UFSD003E PREDECESSOR RECLAIM FAILED -- NOT STARTING")], [The start could not free the storage of an earlier run, because it could not enter supervisor state (UFSD143E before it). Return code 8.],
    [#cmd("UFSD004I ORPHANED PREDECESSOR RECLAIMED -- CSA RECOVERED")], [The start found and freed the common storage of an earlier run that ended without freeing it. The messages UFSD144I to UFSD148I come before it. The start goes on.],
    [#cmd("UFSD005I text")], [The second line of the banner: the version of the LIBC/370 that UFSD was linked with, in upper case.],
    [#cmd("UFSD006W BUILT FROM A MODIFIED WORKING TREE")], [Issued only by a build made from a changed source tree. A release does not issue it.],
    [#cmd("UFSD007I AUTHORIZED BY LIBRARY (MODULE KEY 0)")], [UFSD was already authorised when it started, because its library is on the APF list. The load module is fetched in key 0.],
    [#cmd("UFSD007I AUTHORIZED BY SVC (MODULE KEY 8)")], [UFSD was not authorised at entry and became authorised through the SVC of RAKF. The load module is in key 8.],
  )
]


=== Operator Commands and Early Start Errors (010 to 027) <apx-messages-cmd>

The answers to the MODIFY command are described with the commands in @ref-cmd.

#tab(caption: [Messages 010 to 027])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD010I STATUS: status")], [First line of the answer to STATS. The status is ACTIVE or INACTIVE.],
    [#cmd("UFSD011I CSA FREE REQS:  free/total")], [STATS: the free request blocks and the total.],
    [#cmd("UFSD012I CSA FREE BUFS:  free/total")], [STATS: the free data buffers and the total.],
    [#cmd("UFSD013I TRACE ENTRIES:  n")], [STATS: the size of the trace table.],
    [#cmd("UFSD014I REQUESTS SERVED: n")], [STATS: the requests handled since the start.],
    [#cmd("UFSD015I ERRORS:          n")], [STATS: the hard errors since the start. A refused write or a missing file does not count.],
    [#cmd("UFSD017I POSTS SAVED:     n")], [STATS: how often a request was put on a queue that was not empty, so that the server did not have to be posted. Printed before UFSD016I.],
    [#cmd("UFSD016I IN FLIGHT:       n")], [STATS: the requests in the SVC routine at this moment (in the router in releases before 2.0.0).],
    [#cmd("UFSD018I MOUNT path DSN=dsn RW(owner) FREEBLK=free/total FREEINODE=free/total")], [STATS: the line of a read/write file system that has an owner.],
    [#cmd("UFSD018I MOUNT path DSN=dsn mode FREEBLK=free/total FREEINODE=free/total")], [STATS: the line of any other file system. The mode is RO or RW. The path is padded to 12 characters, the data set name to 20.],
    [#cmd("UFSD020I COMMANDS: STATS, SESSIONS, MOUNT, UNMOUNT, TRACE, REBUILD, REFRESH, HELP, SHUTDOWN")], [The list of commands (REFRESH from release 2.0.0). It follows UFSD021E UNKNOWN COMMAND, and it is the first line of the answer to HELP.],
    [#cmd("UFSD020I   MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]")], [HELP: the syntax of MOUNT.],
    [#cmd("UFSD020I   MOUNT LIST")], [HELP: the syntax of MOUNT LIST.],
    [#cmd("UFSD020I   UNMOUNT PATH=/path")], [HELP: the syntax of UNMOUNT.],
    [#cmd("UFSD020I   TRACE ON|OFF|DUMP")], [HELP: the syntax of TRACE.],
    [#cmd("UFSD020I   SESSIONS PRUNE  -- RELEASE STALE SESSIONS (ADDRESS SPACE OR JOB ENDED)")], [HELP: the syntax of SESSIONS PRUNE.],
    [#cmd("UFSD020I   REBUILD  -- NO FREE LIST TO REBUILD, EACH DISK IS REPORTED AS SKIPPED")], [HELP: the syntax of REBUILD. REBUILD scans nothing in release 2.0.0 (#cmd("UFSD072I")).],
    [#cmd("UFSD020I   REFRESH  -- READ /ETC/PASSWD, /ETC/GROUP")], [Release 2.0.0 and later. HELP: the syntax of REFRESH.],
    [#cmd("UFSD021E UNKNOWN COMMAND: text")], [UFSD does not know the command. The text is the command as UFSD read it: folded to upper case, cut at 63 characters, without trailing blanks. A MOUNT, UNMOUNT or TRACE without an operand ends here, too. The command list UFSD020I follows.],
    [#cmd("UFSD021E SESSIONS: SYNTAX: SESSIONS  OR  SESSIONS PRUNE")], [SESSIONS was given an operand other than PRUNE.],
    [#cmd("UFSD021E MOUNT: SYNTAX: MOUNT DSN=dsn,PATH=/path  OR  MOUNT LIST")], [MOUNT without an operand. A bare MOUNT from the console ends in UFSD021E UNKNOWN COMMAND instead, so this message is not seen in practice.],
    [#cmd("UFSD021E MOUNT: PATH= NOT FOUND")], [MOUNT has DSN= but no PATH=. Nothing is mounted.],
    [#cmd("UFSD021E MOUNT: DSN= NOT FOUND")], [MOUNT has an operand that is not LIST and has no DSN=. Nothing is mounted.],
    [#cmd("UFSD021E UNMOUNT: SYNTAX: UNMOUNT PATH=/path")], [UNMOUNT without an operand. Not seen in practice, for the same reason as the MOUNT form.],
    [#cmd("UFSD021E UNMOUNT: PATH IS EMPTY")], [UNMOUNT PATH= with no path after the equal sign.],
    [#cmd("UFSD021E TRACE: SYNTAX: TRACE ON|OFF|DUMP")], [TRACE was given an operand other than ON, OFF or DUMP.],
    [#cmd("UFSD025E CANNOT INSTALL SSCT, RC=n")], [The subsystem entry UFS2 could not be registered (UFS1 in releases before 2.0.0). The code is the return code of the registration. Return code 8. The storage already taken is freed.],
    [#cmd("UFSD026E CANNOT ENTER SUPERVISOR FOR SVC LOAD")], [Release 2.0.0 and later. UFSD could not enter supervisor state to load the SVC routine. Return code 8. (Releases before 2.0.0: "FOR SSI LOAD", the router.)],
    [#cmd("UFSD027E CANNOT LOAD UFSDSVC INTO CSA, RC=n")], [Release 2.0.0 and later. The SVC routine #cmd("UFSDSVC") could not be loaded into the common storage. Return code 8. (Releases before 2.0.0: the router module UFSDSSIR.)],
  )
]


=== Resources Taken and Freed (030 to 049) <apx-messages-init>

#tab(caption: [Messages 030 to 049])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD030I CSA ALLOCATED: ANCHOR=address")], [The anchor in the common storage was allocated. The address is the one that a dump shows.],
    [#cmd("UFSD031I   REQUEST POOL: n BLOCKS, nK")], [The size of the pool of request blocks.],
    [#cmd("UFSD032I   BUFFER POOL:  n BLOCKS, nK")], [The size of the pool of data buffers.],
    [#cmd("UFSD033I   TRACE BUFFER: n ENTRIES, nK")], [The size of the trace table.],
    [#cmd("UFSD034I SSCT REGISTERED, SUBSYSTEM NAME=name")], [The subsystem entry is registered. The name is UFS2 (UFS1 in releases before 2.0.0).],
    [#cmd("UFSD035I SVC ROUTINE LOADED AT address, n BYTES")], [Release 2.0.0 and later. The SVC routine UFSDSVC is in the common storage at this address, and has this length. The SVC itself is taken later, at the end of the start (UFSD167I). Releases before 2.0.0: "SSI ROUTER LOADED AT address", the router UFSDSSIR.],
    [#cmd("UFSD036I SVC ROUTINE UNLOADED")], [Release 2.0.0 and later. A stop freed the SVC routine. Releases before 2.0.0: "SSI ROUTER UNLOADED".],
    [#cmd("UFSD038E CANNOT ENTER SUPERVISOR STATE FOR CSA INIT")], [UFSD could not enter supervisor state to allocate the common storage. Return code 8.],
    [#cmd("UFSD039E CANNOT ALLOCATE CSA POOLS")], [The request pool, the buffer pool or the trace table could not be allocated in the common storage. Return code 8. Look at the free common storage of the system.],
    [#cmd("UFSD040I n FILESYSTEM(S) MOUNTED")], [All mount statements were tried. The count includes the root. At the start, the messages of the identity files (UFSD177W, UFSD178W, UFSD176I) and UFSD167I follow it, and then UFSD001I.],
    [#cmd("UFSD041E ddname: FORMAT 1 DISK, CONVERT IT WITH UFSMIGR")], [Release 2.0.0 and later. Block 0 of the data set is the boot block of format 1 (the halfwords 0002 and FFFD), so the data set is a disk of format 1, which UFSD 2.0.0 does not mount. The data set is read to find this out and is never written. The message comes in three places. For the root, #cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN") follows, UFSD ends by itself (#cmd("UFSD099I"), no #cmd("UFSD001I")) with return code 8, and the data set is released. For a #cmd("MOUNT") statement of the member, #cmd("UFSD123W") follows and the start goes on with the next statement. For the console command #cmd("MOUNT"), nothing follows: the disk is not mounted, #cmd("MOUNT LIST") does not show it, and the server goes on. The DD name is the one that UFSD allocated for the data set. The message names UFSMIGR, the program that converts a disk of format 1 to format 2 (@ref-migr). Action: do not name the data set in the configuration until it is a disk of format 2.],
    [#cmd("UFSD042E CANNOT ALLOCATE DISK HANDLE FOR ddname")], [There is no storage for the control block of the file system. The mount fails.],
    [#cmd("UFSD042E CANNOT ALLOCATE DCB FOR ddname")], [There is no storage for the data control block. The mount fails.],
    [#cmd("UFSD043E CANNOT OPEN ddname")], [The data set could not be opened with BDAM. The mount fails. The DD name is the one that UFSD allocated for the data set. With RAKF, an #cmd("IEC150I 913-38") before this message says that the user under which UFSD runs may not update the data set. See the section "Access to the Disks" of the _UFSD User's Guide_.],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx CHECK=xxxx, NO UFS1 MAGIC: BYTES 9564-9567=xxxxxxxx)")], [Release 2.0.0 and later. Block 0 of the data set is not the boot block of format 1, and the data set has no superblock of format 2 either (the magic number of UFS1, hex 00011954, at byte 9564). The data set was not formatted with UFSFMT, or it is not the one you meant. The mount fails. TYPE and CHECK are the first two halfwords of block 0 (a boot block of format 1, 0002 and FFFD, is not this message but #cmd("UFSD041E")). The last value is the word of the data set at bytes 9564 to 9567, where a superblock of format 2 has its magic number. All values are in hex.],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx CHECK=xxxx, BYTES 9564-9567 UNREADABLE)")], [Release 2.0.0 and later. As above, but the data set is too short for the word at byte 9564. The mount fails.],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (BOOT BLOCK UNREADABLE)")], [Release 2.0.0 and later. Block 0 of the data set could not be read. The mount fails.],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx)")], [Releases before 2.0.0. Block 0 of the data set is not the boot block of a UFS file system. The mount fails. The value is the type found in block 0. These releases know only format 1, so they refuse a data set of format 2 with this message (or with #cmd("UFSD062E") and #cmd("UFSD124E"), if its first word happens to be 0002 FFFD). Nothing is written to the data set. A mount that fails gives #cmd("UFSD123W") and UFSD goes on with its other disks. A root that fails gives #cmd("UFSD061E"), and UFSD ends with return code 8.],
    [#cmd("UFSD045E CANNOT ALLOCATE SESSION TABLE")], [No storage for the session table. Return code 8.],
    [#cmd("UFSD045I SESSION TABLE: n SLOTS")], [The session table is ready. UFSD 2.0.0 has 64 slots.],
    [#cmd("UFSD046E CANNOT ENTER SUPERVISOR STATE FOR SESSION INIT")], [Supervisor state could not be entered for the session table. Return code 8.],
    [#cmd("UFSD046I SESSION TABLE FREED")], [A stop freed the session table.],
    [#cmd("UFSD047E CANNOT ALLOCATE GLOBAL FILE TABLE")], [No storage for the table of open files. Return code 8.],
    [#cmd("UFSD047I GLOBAL FILE TABLE: n SLOTS")], [The table of open files is ready. UFSD 2.0.0 has 256 slots.],
    [#cmd("UFSD048E CANNOT ENTER SUPERVISOR STATE FOR GFT INIT")], [Supervisor state could not be entered for the table of open files. Return code 8.],
    [#cmd("UFSD048I GLOBAL FILE TABLE FREED")], [A stop freed the table of open files.],
    [#cmd("UFSD049E ddname: NO STORAGE FOR BOOT BLOCK (n BYTES)")], [There was no storage to read block 0 of the file system. The mount fails.],
  )
]


=== Sessions (050 to 059) <apx-messages-sess>

#tab(caption: [Messages 050 to 059])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD050I ACTIVE SESSIONS: 0")], [The answer to SESSIONS when UFSD has no session table. Nothing follows.],
    [#cmd("UFSD050I ACTIVE SESSIONS: n")], [The answer to SESSIONS. One UFSD051I follows for each active session.],
    [#cmd("UFSD051I   #n TOKEN=token ASID=asid OWNER=owner GROUP=group FDS=open/max")], [One session. The owner and the group are the names the client gave, or (none). FDS is the number of open files and the most the session may have (64).],
    [#cmd("UFSD052I CLEANUP: SESSION #n TOKEN=token ASID=asid (owner) RELEASED")], [UFSD released a session whose owner is gone: its address space no longer exists, or its job or step no longer runs in it. SESSIONS PRUNE does this, and so does the open of a session from the same address space under another JES job id, which releases the sessions of the earlier job, without SESSIONS PRUNE and without UFSD053I. From release 2.0.0 UFSD also does it when a lock of ufs_flock conflicts, and every 5 seconds while a call waits for a lock.],
    [#cmd("UFSD053I SESSIONS PRUNE: n STALE SESSION(S) RELEASED")], [The total of SESSIONS PRUNE.],
  )
]


=== Mounts and Rebuild (060 to 079) <apx-messages-mount>

#tab(caption: [Messages 060 to 079])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD060I MOUNTED dsn ON path (mode, OWNER=owner)")], [A file system is mounted. The mode is ROOT for the root, otherwise RW or RO. The owner is shown if the mount has one. A disk that UFSD mounts read only although the mount asked for read/write is RO, and #cmd("UFSD164I") comes before this message.],
    [#cmd("UFSD060I MOUNTED dsn ON path (mode)")], [The same, for a mount without an owner.],
    [#cmd("UFSD061E MOUNT: DISK TABLE FULL (n SLOTS)")], [The table of mounted file systems has 64 slots, the root included (16 in releases before 2.0.0). The mount fails, and a UFSD123W follows when the statement was in the configuration.],
    [#cmd("UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN")], [The configuration could not be read, or has no ROOT statement. The reason is in the message before it: UFSD100W, UFSD105W, UFSD106E, UFSD107E, UFSD172E or UFSD174E. UFSD ends with return code 8.],
    [#cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN")], [The root data set could not be mounted. The message before it says why (UFSD041E, UFSD043E, UFSD044E, UFSD049E, UFSD120E, UFSD124E, UFSD188E). UFSD ends with return code 8.],
    [#cmd("UFSD063E I/O ERROR ON DSN=dsn BLOCK=n (READ)")], [A block could not be read. UFSD gives this message once for each mounted file system, however many errors follow. The one exception: after UFSD187W the next block that cannot be read or written is reported again. The block number is the sector. Release 2.0.0 and later: a file system that is mounted read/write and had such an error is not marked clean (#cmd("UFSD182W")). This does not hold for the read of the last block at the mount (#cmd("UFSD187W")): that error alone does not keep the mark off. A root disk that is too short and was clean before is marked clean again at the stop, with #cmd("UFSD131I"), when nothing else fails.],
    [#cmd("UFSD063E I/O ERROR ON DSN=dsn BLOCK=n (WRITE)")], [A block could not be written. Once for each mounted file system, as the read form.],
    [#cmd("UFSD064I UNMOUNTING dsn FROM path")], [The answer to UNMOUNT, before the superblock is written back. Only UNMOUNT issues it. A stop writes the file systems back with UFSD130W, UFSD131I or UFSD182W.],
    [#cmd("UFSD065E MOUNT: PATH MUST BE ABSOLUTE")], [The path of a mount does not begin with a slash. The mount fails.],
    [#cmd("UFSD067E MOUNT: path ALREADY MOUNTED")], [Another file system is mounted at this path. The mount fails.],
    [#cmd("UFSD068I n FILESYSTEM(S) MOUNTED:")], [The first line of the answer to MOUNT LIST.],
    [#cmd("UFSD069I   path  DSN=dsn  mode OWNER=owner")], [MOUNT LIST: one line for each file system. The path is padded to 12 characters (it reads (none) when empty), the data set name to 44. The mode is RW or RO. OWNER= appears only if the mount has one. Release 2.0.0 and later: the line ends with FORMAT=2, because every file system that UFSD mounts is of format 2.],
    [#cmd("UFSD070E CANNOT ALLOCATE UFS HANDLE")], [There was no storage for the control block of a new session. The session is not opened and the client gets an error.],
    [#cmd("UFSD071W REBUILD: NO DISKS MOUNTED")], [REBUILD found no mounted file system. Nothing else follows.],
    [#cmd("UFSD072I REBUILD: SKIPPING ddname (READ-ONLY)")], [REBUILD skips a file system that is mounted read only (#cmd("MODE(RO)"), or #cmd("UFSD164I")). The root gets this line only after #cmd("UFSD164I"). Without it, the root gets the FORMAT 2 line below, although #cmd("MOUNT LIST") shows it as RO.],
    [#cmd("UFSD072I REBUILD: SKIPPING ddname (FORMAT 2)")], [Release 2.0.0 and later. REBUILD scans nothing: a file system of format 2 has no free list and no cache of free blocks or inodes to rebuild, and nothing on the disk is changed. Every file system that is not mounted read only gets this line, the root included. The message is no sign of a fault. A file system that is mounted read only gets the line with READ-ONLY. Check a disk with UFSFSCK (@ref-fsck).],
  )
]


=== Trace, Failure at Start and Stop (080 to 099) <apx-messages-trace>

#tab(caption: [Messages 080 to 099])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD080I TRACE DUMP: n ENTRies")], [The first line of TRACE DUMP. The ending is written in lower case: ENTRy for one entry, ENTRies for any other number. One UFSD081I follows for each entry.],
    [#cmd("UFSD080W TRACE DUMP: TRACE BUFFER NOT AVAILABLE")], [TRACE DUMP found no trace table.],
    [#cmd("UFSD081I   n: T=time F=function RC=result SESS=session")], [One trace entry, oldest first. The number is a sequence number; the time stamp, the function code, the result and the session token are in hexadecimal.],
    [#cmd("UFSD083I TRACE ENABLED")], [The answer to TRACE ON.],
    [#cmd("UFSD083I TRACE DISABLED")], [The answer to TRACE OFF.],
    [#cmd("UFSD090E UNABLE TO INITIALIZE CONSOLE INTERFACE")], [UFSD could not get the console communication area. Return code 8. This message and UFSD091E can come before UFSD000I.],
    [#cmd("UFSD091E CANNOT ENTER SUPERVISOR STATE FOR SSCT INIT")], [Supervisor state could not be entered to register the subsystem. Return code 8.],
    [#cmd("UFSD091E APF SETUP FAILED RC=n (STEPLIB NOT APF AUTHORIZED?)")], [UFSD could not become authorised. The library in the STEPLIB is not on the APF list, and the SVC of RAKF is not there. Return code 8. See the chapter "Installing UFSD" of the _UFSD User's Guide_.],
    [#cmd("UFSD092E CANNOT ALLOCATE CSA ANCHOR")], [The anchor could not be allocated in the common storage. Return code 8.],
    [#cmd("UFSD094E CANNOT ALLOCATE SSCT")], [No storage for the subsystem communication table entry. Return code 8.],
    [#cmd("UFSD095I SSCT DEREGISTERED")], [A stop removed the subsystem entry.],
    [#cmd("UFSD096E RECOVERY: STC BLOCK NOT FOUND -- NOTHING QUIESCED, CSA RETAINED")], [After an abend, the recovery routine did not find the control block of the server. Nothing was shut down and the storage is kept. The next start frees it.],
    [#cmd("UFSD096I CSA FREED")], [A stop freed the common storage.],
    [#cmd("UFSD097E CANNOT ENTER SUPERVISOR STATE -- CSA RETAINED, RECLAIMED AT NEXT START")], [A stop could not enter supervisor state. The storage is kept and the anchor stays flagged active. The next start reclaims it if the address space of the server is gone, and refuses only with UFSD155W or UFSD156W. After UFSD156W, UFSDCLNP frees it.],
    [#cmd("UFSD097W ABEND SHUTDOWN -- SVC n GIVEN BACK, CSA RETAINED, RECLAIMED AT NEXT START")], [Release 2.0.0 and later. The last message after an abend. The storage is kept on purpose and the next start frees it. The SVC slot is back in the table.],
    [#cmd("UFSD097W ABEND SHUTDOWN -- SVC n NOT GIVEN BACK, CSA RETAINED, RECLAIMED AT NEXT START")], [Release 2.0.0 and later. As above, but the slot is not back: the entry no longer names the routine of UFSD, so UFSD left it alone. The next start gives the slot back (UFSD144I) or says UFSD175W.],
    [#cmd("UFSD097W ABEND SHUTDOWN -- CSA RETAINED, RECLAIMED AT NEXT START")], [The last message after an abend. The storage is kept on purpose and the next start frees it. In release 2.0.0 and later this form means that UFSD had not taken its SVC yet.],
    [#cmd("UFSD098E UFSD ABEND INTERCEPTED -- EMERGENCY SHUTDOWN")], [The first message after an abend. UFSD writes back what it can and stops. It does not mark a file system of format 2 clean (release 2.0.0 and later).],
    [#cmd("UFSD098I UFSD SHUTTING DOWN")], [A stop begins (P UFSD or SHUTDOWN). It is not issued after an abend.],
    [#cmd("UFSD098W n CLIENT(S) STILL IN FLIGHT -- CSA RETAINED, RECLAIMED AT NEXT START")], [Clients were still in the SVC routine when the time of about 10 seconds ran out, or an answer that was on its way to a client that had been cancelled, detached or abended had still not arrived. From release 2.0.0 the message also comes without that wait, when a client is still in the SVC routine 0.2 seconds after the stop has given the SVC back (UFSD169I). The storage is kept and the next start frees it. UFSD099I follows.],
    [#cmd("UFSD099I UFSD SHUTDOWN COMPLETE")], [The stop is over. It is not issued after an abend or after UFSD097E.],
  )
]


=== The Configuration Member (100 to 106, 162 and 164) <apx-messages-cfg>

These messages come from the reading of the member that the DD statement #cmd("UFSDPRM") names. A statement that is refused is skipped and the rest of the member is read. A read error and a missing ROOT end the start.

#tab(caption: [Messages 100 to 106, 162 and 164])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD100W CANNOT OPEN DD:UFSDPRM -- USING DEFAULTS")], [The DD statement #cmd("UFSDPRM") is missing or the member cannot be opened. Despite the text, UFSD does not use defaults: UFSD061E follows and the step ends with return code 8.],
    [#cmd("UFSD101W PARMLIB: TOO MANY MOUNT STATEMENTS (MAX n)")], [The member has more than 63 MOUNT statements (more than 16 in releases before 2.0.0). The ones after the limit are ignored.],
    [#cmd("UFSD102W PARMLIB: MOUNT MISSING DSN()")], [A MOUNT statement has no DSN(). It is skipped.],
    [#cmd("UFSD103W PARMLIB: MOUNT MISSING PATH()")], [A MOUNT statement has no PATH(). It is skipped.],
    [#cmd("UFSD104W PARMLIB: UNRECOGNIZED STATEMENT: text")], [The line begins with something other than ROOT, MOUNT or SVC in upper case. The first 40 characters are shown. The line is ignored.],
    [#cmd("UFSD105W PARMLIB: ROOT STATEMENT MISSING")], [The member has no ROOT statement with a DSN(). UFSD061E follows and the step ends with return code 8.],
    [#cmd("UFSD106E PARMLIB: READ ERROR -- CONFIGURATION INCOMPLETE")], [The member could not be read to the end: an input/output error, or, with release 2.0.0 and later, a spanned record (a VS or VBS data set that splits a record into segments), a block that is longer than the block size (in a concatenation that of the first data set), or a block or record length that does not agree with what was read (a damaged data set). UFSD does not mount a truncated list: UFSD061E follows and the step ends with return code 8. Action: check the data sets of the DD statement UFSDPRM (@ref-cfg-member).],
    [#cmd("UFSD107E PARMLIB: NO STORAGE FOR THE MOUNT STATEMENTS")], [Release 2.0.0 and later. UFSD could not get the storage for the table of MOUNT statements. UFSD061E follows and the step ends with return code 8.],
    [#cmd("UFSD162W PARMLIB: BLKBUF(n) ABOVE 64, USING 64")], [Release 2.0.0 and later. The ROOT statement has #cmd("BLKBUF(n)") with n above 64. UFSD uses 64 block buffers and goes on. Write a value from 1 to 64, or none for the default of 8 (@ref-cfg-blkbuf).],
    [#cmd("UFSD164W PARMLIB: CGBUF(n) ABOVE 64, USING 64")], [Release 2.0.0 and later. The ROOT statement has #cmd("CGBUF(n)") with n above 64. UFSD uses 64 group buffers and goes on. Write a value from 1 to 64, or none for the default of 8 (@ref-cfg-cgbuf).],
  )
]


=== Mount and Unmount Problems (120 to 133, 163 to 165 and 181 to 188) <apx-messages-mnterr>

#tab(caption: [Messages 120 to 133, 163 to 165 and 181 to 188])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD120E DYNALLOC FAILED FOR DSN=dsn (S99ERR=xxxx: text)")], [The data set could not be allocated. The code is the error code of the dynamic allocation in hexadecimal, and the text explains it. A data set that does not exist or is not cataloged gives this message. The mount fails.],
    [#cmd("UFSD120E DYNALLOC FAILED FOR DSN=dsn (S99ERR=xxxx)")], [The same, when there is no text for the code.],
    [#cmd("UFSD120E DYNALLOC FAILED FOR DSN=dsn (TEXT UNIT BUILD ERROR)")], [The request for the allocation could not be built, for example because the data set name is empty. The mount fails.],
    [#cmd("UFSD122W CANNOT CREATE MOUNT POINT path (RC=n)")], [UFSD could not create the directory of a mount point on the file system above, for example because it has no free inode. The mount is tried all the same. #cmd("RC=52") is an input/output error. It comes also when a directory on the way to the mount point cannot be read, and then UFSD creates nothing below that directory.],
    [#cmd("UFSD123W CANNOT MOUNT DSN=dsn ON path")], [A mount statement of the member failed. The message before it says why. The start goes on without it.],
    [#cmd("UFSD124E SUPERBLOCK READ/VALIDATION FAILED FOR DSN=dsn")], [The superblock could not be read, or UFSD does not accept it, also when the cylinder groups are not laid out as it says (the checks are in the chapter "Limits and Disk Format"). The data set is released and the mount fails. Nothing is written to the data set. The message alone does not mean that the disk is damaged. Action: do not format the disk before you have ruled out these causes. When #cmd("Out of memory, bytes needed=n") comes before the message, there was no storage: give UFSD a larger #cmd("REGION") (see "The Procedure" in the _UFSD User's Guide_), then stop UFSD and start it again. When #cmd("UFSD063E") comes before it, a block could not be read: check the data set, its volume and the device. When the data set does not have the block size of the disk, or one below 4096 or not a power of two, allocate it anew and load the image again. A sound image from another system can have more than 240 cylinder groups, more than 16 777 216 blocks or inodes of the old form: make it again within these limits. When none of these is the cause, check the disk with #cmd("UFSFSCK") and #cmd("CHECK") (@ref-fsck). A disk that UFSFMT formatted is damaged when #cmd("UFSFSCK") refuses its superblock too (#cmd("UFSFSC150E") with a text about the superblock, the fragments or the geometry): restore it from a copy, or format it again, which destroys what is on it.],
    [#cmd("UFSD125W dsn ROOT OWNER=owner, MOUNTED OWNER=owner")], [The owner stored in the root directory of the disk is not the one that OWNER() of the mount names. The mount goes on, and OWNER() of the mount decides who may write. The message appears only when both are names or both are numbers. A number is not compared with a name, so a disk of format 2, which stores a number (0 unless #cmd("UID") was given to UFSFMT), gets this message only when OWNER() is a different number.],
    [#cmd("UFSD126W MOUNT POINT path NOT FOUND ON PARENT DISK")], [UFSD did not find the mount point on the file system above. The file system is mounted all the same; what is lost is the link in listings of the parent directory.],
    [#cmd("UFSD126W MOUNT POINT path CANNOT BE READ ON PARENT DISK")], [UFSD could not read a directory on the way to the mount point on the file system above, so it does not know whether the mount point is there. The file system is mounted all the same\; what is lost is the link in listings of the parent directory. Action: check the data set of the file system above and its volume, then unmount that file system (for the root, stop UFSD) and check it with #cmd("UFSFSCK") (@ref-fsck).],
    [#cmd("UFSD130W SUPERBLOCK WRITEBACK FAILED FOR DSN=dsn")], [A write, or a read that a write needs, failed while UFSD closed a read/write file system, at a stop, at an unmount or on the abend path. Release 2.0.0 and later: the text names the superblock, but the failed write can also be that of a group block, of the group summaries, of a block that the block buffer held or of the clean mark. A group block that was dropped unwritten earlier counts as a failed write (@ref-cfg-cgbuf). UFSD does not mark the file system clean. Treat it as damaged and check it with #cmd("UFSFSCK") (@ref-fsck) before you use it again.],
    [#cmd("UFSD131I SUPERBLOCK WRITTEN FOR DSN=dsn")], [The superblock was written back, at a stop, at an unmount or on the abend path. Release 2.0.0 and later: at a stop and at an unmount the message says that every write of the close went through and that nothing failed since the mount (otherwise #cmd("UFSD182W") comes in its place), and a disk that was clean at the mount is marked clean again. The read of the last block at the mount does not count (#cmd("UFSD187W")). On the abend path the message does not say that a file system of format 2 is clean. The disk keeps the mark not clean, and when a request was in progress at the abend, what it had only in the caches is not written.],
    [#cmd("UFSD132E UNMOUNT: CANNOT UNMOUNT ROOT FILESYSTEM")], [UNMOUNT named the root.],
    [#cmd("UFSD133E UNMOUNT: NO FILESYSTEM MOUNTED ON path")], [UNMOUNT named a path with nothing mounted on it.],
    [#cmd("UFSD163W BLOCK BUFFER WRITEBACK FAILED FOR DSN=dsn")], [Release 2.0.0 and later. At a stop, an unmount or on the abend path, UFSD did not write all that the block buffer still held for the file system. Either a block could not be written, or the group blocks of the file system could not be written, or one of them had been dropped unwritten earlier (@ref-cfg-cgbuf). In the last two cases UFSD writes none of the blocks, because an inode in them could name blocks that the disk still has as free. The message then comes even if the buffer held no change. The buffer is released all the same, and the changes that were not written are lost. The message comes after #cmd("UFSD130W"). On the abend path with a request in progress it follows #cmd("UFSD131I"). Treat the file system as damaged and check it before you use it again.],
    [#cmd("UFSD164I dsn: FORMAT 2 DISK MOUNTED READ-ONLY")], [Release 2.0.0 and later. The data set holds a file system of format 2, and the mount asked for read/write (#cmd("MODE(RW)") in the member or #cmd("MODE=RW") in the command), but UFSD cannot write it. UFSD mounts it read only. #cmd("UFSD060I") follows with the mode #cmd("RO"). The data set stays allocated with #cmd("DISP=OLD"). The cause is one of these: the block size is not 4096\; the groups have cluster maps (#cmd("fs_contigsumsize") above 0)\; values of the superblock that must agree do not (@ref-lim-format2)\; the storage for the buffers is not there, and #cmd("UFSD183W") comes before this message\; an I/O error keeps UFSD from taking the clean mark off the disk, and #cmd("UFSD181W") comes before this message (@ref-lim-format2-write). The message is not issued for a mount that asked for read only, nor for a file system of format 2 that was mounted read/write. Action: after #cmd("UFSD183W") or #cmd("UFSD181W"), do not format the disk, since its format is not the cause\; see the message that came before. Without either of them: when the block size is not 4096 or the disk has cluster maps, and it should be written, format it with UFSFMT at block size 4096, or take the maps out of the image. Otherwise values of the superblock do not agree, which on a disk that UFSFMT formatted means damage: copy the files that you need off it and check their content, since a read can also give wrong data or an error there, check the disk with #cmd("UFSFSCK") (@ref-fsck), and restore it from a copy or format it again.],
    [#cmd("UFSD165W GROUP CACHE WRITEBACK FAILED FOR DSN=dsn")], [Release 2.0.0 and later. At a stop, an unmount or on the abend path, a group block that the group cache still held for the file system could not be written, or an earlier group block of the file system had been dropped unwritten (@ref-cfg-cgbuf). The cache is released all the same, and the changes that were not written are lost. The message comes after #cmd("UFSD130W"), and after #cmd("UFSD163W") if there is one. On the abend path with a request in progress it follows #cmd("UFSD131I"). Treat the file system as damaged and check it before you use it again.],
    [#cmd("UFSD181W dsn: CANNOT REMOVE THE CLEAN MARK, WRITE ERROR")], [Release 2.0.0 and later. The mount asked for read/write of a file system of format 2, and UFSD could not write the mark "not clean" into the superblock. It mounts the file system read only and does not write to it again. #cmd("UFSD063E") comes before this message and names the block, #cmd("UFSD164I") and #cmd("UFSD060I") follow. The disk can still say clean. Action: check the data set and its volume, unmount the file system (for the root, stop UFSD), check it with #cmd("UFSFSCK") (@ref-fsck) and mount it again. The disk needs no new format. #note[*A defect* (ufsd\#391): the text says #cmd("WRITE ERROR") also when the mark could not be written because a block could not be read.]],
    [#cmd("UFSD182W dsn: NOT MARKED CLEAN AFTER AN I/O OR STORAGE ERROR, RUN UFSFSCK")], [Release 2.0.0 and later. At an unmount or a stop, in the place of #cmd("UFSD131I"). UFSD wrote what it held, but did not mark the file system clean, because since the mount a read or a write of its data set failed, or a request got no storage for a work buffer, or the unmount or the stop could not free a removed file that was still open (a read or write error, or a damaged block pointer). A change can be only half on the disk. This holds also when the request only read, or had written nothing, and for the root, although #cmd("MOUNT LIST") shows it as RO. A file system that is mounted read only does not get the message, and the abend path does not issue it. After a failed read or write or a shortage of storage, the cause shows earlier on the console: #cmd("UFSD063E"), or #cmd("Out of memory, bytes needed=n") with a traceback from the C library. A damaged block pointer in a removed file gives no message of its own. The disks share the block buffers, so a request can also fail because a block of another disk cannot be written\; both disks are then not marked clean, and #cmd("UFSD063E") names only the other one. Action: remove the cause (for storage, a larger #cmd("REGION") or smaller numbers for #cmd("BLKBUF") and #cmd("CGBUF")), then check the file system with #cmd("UFSFSCK") (@ref-fsck) before it is mounted again. #cmd("REGION"), #cmd("BLKBUF") and #cmd("CGBUF") are read at the start, so after a change of one of them stop UFSD, check the file system and start UFSD again: a new mount alone does not use the change.],
    [#cmd("UFSD183W dsn: NOT ENOUGH STORAGE FOR THE DISK BUFFERS")], [Release 2.0.0 and later. The mount asked for read/write of a file system of format 2, and UFSD could not get the storage for the group cache or for the block buffers. It mounts the file system read only and does not change it. #cmd("UFSD164I") and #cmd("UFSD060I") follow. This applies to the root and to every other file system, at the start and at #cmd("F UFSD,MOUNT"). The disk is not damaged and needs no new format. Action: give the step a larger #cmd("REGION") (see "The Procedure" in the _UFSD User's Guide_), or write smaller numbers for #cmd("BLKBUF") and #cmd("CGBUF") on the #cmd("ROOT") statement (@ref-cfg-blkbuf, @ref-cfg-cgbuf), then stop UFSD and start it again. All three are read at the start, so a new mount alone does not use a change of them.],
    [#cmd("UFSD184E MOUNT: dsn ALREADY MOUNTED ON path")], [The data set #cmd("dsn") is mounted at #cmd("path") already, and that mount or the one asked for is read/write. Each mount keeps a superblock of its own, so the two would overwrite each other's data. The new mount fails; the mount that is there goes on. A catalog alias of the data set is recognised as the same data set; when an alias asks for read/write on a read-only mount, the data set is allocated with #cmd("DISP=OLD") before the refusal and stays so until that mount is unmounted or UFSD stops, and other jobs wait for it. For a #cmd("MOUNT") statement of the member #cmd("UFSD123W") follows, and UFSD starts without that mount. Two read-only mounts of one data set are allowed. The root counts as read/write, although #cmd("MOUNT LIST") shows it as #cmd("RO"), unless #cmd("UFSD164I") was issued for it. Action: use the mount at #cmd("path"). To have the data set at another path or with another mode, unmount it first, or change the member and start UFSD again (the root cannot be unmounted).],
    [#cmd("UFSD185W IDENTITY NOT REFRESHED, THE TABLE IN USE IS KEPT")], [Release 2.0.0 and later. #cmd("F UFSD,REFRESH") could not read #cmd("/etc/passwd") or #cmd("/etc/group"), and #cmd("UFSD177W") with #cmd("CANNOT BE READ") names the file. The table that was in use stays, and no #cmd("UFSD176I") message follows. What was changed in the files is not in effect: rights that were taken away stay in force until a #cmd("REFRESH") succeeds. A file that does not exist is no read error. Action: remove the cause and give #cmd("REFRESH") again.],
    [#cmd("UFSD186E MOUNT: dsn NOT MOUNTED, LAST BLOCK n CANNOT BE READ")], [The mount asked for read/write, and UFSD could not read block #cmd("n"), the last block of the file system that the superblock names. Usually the data set is shorter than the file system\; a last block that cannot be read for another reason gives the same message. #cmd("UFSD063E") comes before it. The disk is not mounted, and it is not mounted read only instead. UFSD has written nothing to the data set. For a #cmd("MOUNT") statement of the member #cmd("UFSD123W") follows, and UFSD starts without that mount. The root does not get this message (#cmd("UFSD187W")). Action: check the data set and its volume. To copy files off the disk, mount it with #cmd("MODE(RO)") in the member or #cmd("MODE=RO") in the command. Then restore the data set from a copy. When the data set was made too small for the disk that was copied or loaded into it, allocate one that holds the whole file system and copy or load the disk again (@ref-lim-format2).],
    [#cmd("UFSD187W MOUNT: dsn LAST BLOCK n CANNOT BE READ")], [The finding of UFSD186E, for a mount that asked for read only, or for the root in any case. The file system is mounted, and UFSD starts. #cmd("UFSD063E") comes before it. A request that needs a block that cannot be read ends with the return code 52 (IO). A listing can show a file with the size 0 when its inode cannot be read. A read only mount does not write to the data set. The root is different: UFSD writes to it at the start as to every root, although clients can only read it. The clean mark, or #cmd("UFSD131I") at the stop, does not say that the root disk is complete: the failed read at the mount alone does not keep the mark off. Action: copy off what you need, then restore the data set from a copy, or format it again, which destroys what is on it. Do this soon for the root.],
    [#cmd("UFSD188E MOUNT: dsn NOT MOUNTED, NO STORAGE FOR A BLOCK BUFFER")], [UFSD could not get the storage for the one block with which it reads the last block of the file system. The disk is not mounted, whatever the mode, and nothing is written to it. The message says nothing about the state of the disk, so do not format it. For a #cmd("MOUNT") statement of the member #cmd("UFSD123W") follows. For the root #cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN") follows, and UFSD ends with return code 8. Action: give the step a larger #cmd("REGION") (see "The Procedure" in the _UFSD User's Guide_), then start UFSD again (stop it first if it runs).],
    [#cmd("UFSD189W RECLAIM: UFSD IS STOPPING -- WAIT FOR UFSD099I")], [Release 2.0.0 and later. A start or UFSDCLNP found a server that is still stopping. Nothing is freed. A start then gives UFSD002E, UFSDCLNP gives UFSD157W. Enter the command again after UFSD099I. A stop that was cancelled or abended does not give this message.],
  )
]


=== Cleanup, Reclaim, Requests and Identity (140 to 157 and 166 to 180) <apx-messages-clnp>

The messages 143 to 148 and 152 to 156 come from the reclaim routine. They appear at a start that finds the storage of an earlier run, and in UFSDCLNP. The messages 150 and 151 belong to the request handling.

#tab(caption: [Messages 140 to 157 and 166 to 180])[
  #table(columns: (2.9in, 1fr),
    [Message], [Meaning and action],
    [#cmd("UFSD140I UFSDCLNP STARTING")], [UFSDCLNP begins.],
    [#cmd("UFSD141E UFSDCLNP: APF SETUP FAILED RC=n")], [UFSDCLNP could not become authorised. Return code 8.],
    [#cmd("UFSD142I UFSDCLNP: SUBSYSTEM name NOT REGISTERED")], [There is no subsystem of that name, so there is nothing to free. Return code 0.],
    [#cmd("UFSD143E RECLAIM: CANNOT ENTER SUPERVISOR STATE")], [The reclaim could not enter supervisor state and frees nothing more. At a start UFSD003E follows. UFSDCLNP ends with return code 8.],
    [#cmd("UFSD144I RECLAIM: SVC n GIVEN BACK")], [Release 2.0.0 and later. The server that is reclaimed still held the SVC slot, and the reclaim put the old entry back. Releases before 2.0.0: "SSVT FUNCTION POINTER CLEARED", the subsystem no longer takes requests.],
    [#cmd("UFSD145I RECLAIM: SSCT DEREGISTERED")], [The subsystem entry is removed.],
    [#cmd("UFSD146I RECLAIM: SVC ROUTINE MODULE FREED")], [Release 2.0.0 and later. The SVC routine is freed from the common storage. Releases before 2.0.0: "SSI ROUTER MODULE FREED".],
    [#cmd("UFSD147I RECLAIM: CSA POOLS FREED")], [The request pool, the buffer pool and the trace table are freed.],
    [#cmd("UFSD148I RECLAIM: ANCHOR FREED")], [The anchor is freed.],
    [#cmd("UFSD149I UFSDCLNP COMPLETE")], [UFSDCLNP freed the storage. Return code 0.],
    [#cmd("UFSD150E CORRUPT REQUEST BLOCK (EYE CATCHER MISMATCH)")], [A request block in the common storage has the wrong eye catcher. UFSD posts the waiting client, increments the error counter of STATS, and does not return the block to the pool.],
    [#cmd("UFSD151E INVALID FUNCTION CODE xxxx")], [A request has a function code that UFSD does not know. The request is refused with an error and the error counter of STATS is incremented. The code is in hexadecimal.],
    [#cmd("UFSD152W RECLAIM: n CLIENT(S) STILL IN FLIGHT AFTER DRAIN -- ASSUMING LEAKED, FREEING")], [The reclaim waited about 12 seconds for clients to leave the SVC routine and then freed the storage anyway. The message can come before UFSD144I, or, from release 2.0.0, after it, when a client is still in the routine 0.2 seconds after the SVC was given back.],
    [#cmd("UFSD153W RECLAIM: ANCHOR EYE MISMATCH AT address")], [The anchor has the wrong eye catcher. It is not freed. The subsystem entry is removed.],
    [#cmd("UFSD154I RECLAIM: NO ANCHOR (SSCTSUSE=NULL)")], [The subsystem entry points to no anchor. The entry is removed.],
    [#cmd("UFSD155W RECLAIM: UFSD IS ACTIVE IN ASCB address -- NOT RECLAIMED (VERIFY WITH D A,L)")], [The server's address space exists. Nothing is freed. A start then gives UFSD002E, UFSDCLNP gives UFSD157W.],
    [#cmd("UFSD156W RECLAIM: ANCHOR FLAGGED ACTIVE AND THE SERVER ASCB CANNOT BE CHECKED -- NOT RECLAIMED")], [The anchor is flagged active or stopping, but the address space of the server cannot be checked: the anchor names none, or the system tables cannot be read. A start does not reclaim and gives UFSD002E. UFSDCLNP reclaims in this case.],
    [#cmd("UFSD157W UFSDCLNP: CLEANUP SUPPRESSED -- UFSD MUST HAVE ENDED (/P UFSD, UFSD099I)")], [UFSDCLNP found a server that is running (UFSD155W before it) or still stopping (UFSD189W) and freed nothing. Return code 8.],
    [#cmd("UFSD166E A CYLINDER GROUP WAS STILL HELD AT THE END OF A REQUEST (FUNC=xxxx)")], [Release 2.0.0 and later. A request on a file system of format 2 ended while the group cache still held a group block for it. A request takes one group at a time and gives it back before it ends, so this is a fault of UFSD. UFSD gives the group back and marks it as changed, so that it is written. The request ends with its own result, and the server goes on. The code xxxx is the function of the request in hexadecimal. Action: report the message with the function code and what the client was doing.],
    [#cmd("UFSD167I SVC n TAKEN, ENTRY WAS xxxxxxxx xxxxxxxx, ROUTINE AT address")], [Release 2.0.0 and later. Issued at the end of the start, after the file systems are mounted. UFSD took the SVC slot n and pointed it at its routine. The two words are the entry that the slot held before (the address of the system's routine for an invalid SVC and its flags). A stop puts them back (UFSD169I).],
    [#cmd("UFSD168E SVC n NOT FREE (EP xxxxxxxx LOCK xx, UNUSED EP xxxxxxxx) -- NOT STARTING")], [Release 2.0.0 and later. The slot does not hold the entry of an unused slot (the entry point shown as UNUSED EP) or asks for a lock, so something else uses the number. UFSD does not touch it. The step ends with return code 8. Action: name a free number with SVC NUMBER() in the member (@ref-cfg-svc).],
    [#cmd("UFSD169I SVC n GIVEN BACK, ENTRY READS xxxxxxxx xxxxxxxx")], [Release 2.0.0 and later. A stop put the entry back and read it again. The words are the ones that UFSD167I showed.],
    [#cmd("UFSD170W SVC n NOT GIVEN BACK (NO KEY 0), CSA RETAINED")], [Release 2.0.0 and later. A stop could not enter key 0 to put the entry back. UFSD keeps the common storage, and the next start reclaims it. The slot is still taken, so the reclaim gives it back (UFSD144I) or leaves it alone (UFSD175W).],
    [#cmd("UFSD170W SVC n NOT GIVEN BACK, ENTRY READS xxxxxxxx xxxxxxxx, CSA RETAINED")], [Release 2.0.0 and later. The entry does not read as UFSD found it: it no longer named the routine of UFSD and was left alone, or it was changed after UFSD had put it back. The words are what it holds. UFSD keeps the common storage, and the next start reclaims it. If UFSD left the entry alone, that start also says UFSD175W.],
    [#cmd("UFSD171I n CALLER(S) WAITING FOR AN ANSWER WERE TOLD UFSD IS STOPPING")], [Release 2.0.0 and later. At a stop, n clients were waiting for an answer. They leave at once and their call returns UFSD_RC_CORRUPT. The reclaim of a start or of UFSDCLNP says "IS GONE" instead of "IS STOPPING".],
    [#cmd("UFSD172E SVC n IS NOT IN 200-255 -- NOT STARTING")], [Release 2.0.0 and later. The number of the SVC statement is not from 200 to 255. At the reading of the member the value is shown as it was written. The step ends with return code 8, after UFSD061E.],
    [#cmd("UFSD173E CANNOT ENTER SUPERVISOR STATE FOR THE SVC TABLE")], [Release 2.0.0 and later. UFSD could not enter key 0 to look at or take the SVC slot. The start ends with return code 8.],
    [#cmd("UFSD174E PARMLIB: SVC MISSING NUMBER()")], [Release 2.0.0 and later. An SVC statement has no NUMBER(). The member is read to the end, then UFSD061E follows and the step ends with return code 8.],
    [#cmd("UFSD175W RECLAIM: SVC n NOT GIVEN BACK (THE ENTRY IS NOT THE ROUTINE OF THIS ANCHOR)")], [Release 2.0.0 and later. The server that is reclaimed held an SVC slot, but the entry no longer names its routine. The reclaim leaves the entry alone.],
    [#cmd("UFSD176I IDENTITY: n USERS n GROUPS n MEMBERS n BYTES")], [Release 2.0.0 and later. UFSD read #cmd("/etc/passwd") and #cmd("/etc/group") (at the start, after #cmd("UFSD040I"), and on a #cmd("REFRESH") that takes the new table into use) and kept this many users, groups and memberships. The last number is the storage of the table, 0 when there is none (@ref-cfg-identity).],
    [#cmd("UFSD176I IDENTITY REFRESHED")], [Release 2.0.0 and later. The answer to #cmd("F UFSD,REFRESH"), after the line above: the new table is in use. It is not given after #cmd("UFSD179E") or #cmd("UFSD185W"), or when UFSD had no storage for the buffer that it reads the files with (@ref-cmd-refresh).],
    [#cmd("UFSD177W /ETC/PASSWD NOT FOUND")], [Release 2.0.0 and later. There is no file #cmd("/etc/passwd") (in the root, or in the file system at #cmd("/etc")), or it is not a regular file. Every program that is not authorized is #cmd("nobody"). The same for #cmd("/ETC/GROUP"): nobody has a further group.],
    [#cmd("UFSD177W /ETC/PASSWD CANNOT BE READ")], [Release 2.0.0 and later. UFSD could not read the file: an inode, a block of the file or a directory on the way to it could not be read, UFSD had no storage to read a directory, or the block size of the file system is above 8192. When the directory could not be read, UFSD does not know whether the file is there. At the start the file counts as empty. At #cmd("REFRESH") the table that was in use stays, and #cmd("UFSD185W") follows. The same for #cmd("/ETC/GROUP").],
    [#cmd("UFSD178W /ETC/PASSWD LINE n: reason")], [Release 2.0.0 and later. UFSD skipped line n (counted from 1, every line counted) of the file, which names the file as #cmd("/ETC/PASSWD") or #cmd("/ETC/GROUP"). The reason is one of #cmd("LINE TOO LONG") (over 255 characters), #cmd("TOO FEW FIELDS") (under four in #cmd("passwd"), under three in #cmd("group")), #cmd("BAD NAME") (a user name that is empty, longer than 8 characters or has a blank, and for #cmd("group") a name that is empty), #cmd("BAD NUMBER") (the uid, the gid, or the gid of a group is not digits only, or is above 4294967294), #cmd("TABLE FULL") (the 1,025th user or the 257th group) and #cmd("TOO MANY MEMBERSHIPS") (the 4,095th; the rest of the line is skipped). Every other line is kept.],
    [#cmd("UFSD179E IDENTITY: NO STORAGE FOR n BYTES")], [Release 2.0.0 and later. UFSD could not get the storage of n bytes for the table of the files. At the start UFSD ends with return code 8. At #cmd("REFRESH") the table that was in use stays, and #cmd("IDENTITY REFRESHED") is not given.],
    [#cmd("UFSD180E CANNOT ALLOCATE LOCK TABLE")], [Release 2.0.0 and later. There is no storage for the table of the file locks (the #cmd("FLOCK") request), a table of about 216 bytes that UFSD takes from the region of the step. The start ends with return code 8. UFSD frees what it had taken so far (the session table, the file table, the SVC routine, the subsystem entry and the common storage). The SVC is not taken yet at this point, so no slot is held, and no #cmd("UFSD001I") and no #cmd("UFSD099I") follow. Action: give the step a larger #cmd("REGION") (see "The Procedure" in the _UFSD User's Guide_) and start again.],
  )
]


== UFSFMT <apx-messages-fmt>

The format utility writes to two places. The report and the progress messages
go to #cmd("SYSPRINT") in mixed case, and the option #cmd("QUIET") suppresses
them. Warnings and errors go to #cmd("SYSTERM") in upper case, and
#cmd("QUIET") never suppresses them. Three information messages, #cmd("UFSFMT06I"),
#cmd("UFSFMT07I") and #cmd("UFSFMT08I"), describe a file system that was found, and
they go to #cmd("SYSTERM"), too; the first two are in mixed case. The messages
marked as VERBOSE are issued only with that keyword.

The return code of the utility is 0 when the data set was formatted, 4 after
#cmd("HELP"), and 8 after any error.

Release 2.0.0 and later writes format 2 unless #cmd("FORMAT 1") is given. Some
messages therefore have two texts, one for each format, and a few are new:
#cmd("UFSFMT18I"), #cmd("UFSFMT87I"), #cmd("UFSFMT88I"), #cmd("UFSFMT89I"),
#cmd("UFSFMT92I") and #cmd("UFSFMT100E") to #cmd("UFSFMT106E"). Where a text
below has no note, it is the same in both formats. A long message of
#cmd("SYSTERM") is cut at the width of the record and continues on the next
line.


=== Control Statements (UFSFMT01 to UFSFMT19) <apx-messages-fmt-parm>

These messages report on the statements in SYSIN. The errors go to SYSTERM. After an error in a statement, UFSFMT reads the rest, reports every error it finds, and ends with UFSFMT15E and return code 8 without touching the data set.

#tab(caption: [Messages UFSFMT01 to UFSFMT19])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFMT01E BLKSIZE VALUE \"text\" IS NOT NUMERIC")], [#cmd("SYSTERM")], [The value of BLKSIZE has a character that is not a digit.],
    [#cmd("UFSFMT01E BLKSIZE n MUST BE A POWER OF TWO FROM 512 TO 8192")], [#cmd("SYSTERM")], [The block size is not 512, 1024, 2048, 4096 or 8192.],
    [#cmd("UFSFMT01E BLKSIZE n: FORMAT 2 TAKES 4096 OR 8192")], [#cmd("SYSTERM")], [Release 2.0.0 and later. Format 2 was asked for, by default or by #cmd("FORMAT 2"), and the block size is another one. Give 4096 or 8192, or #cmd("FORMAT 1"). The data set is not touched.],
    [#cmd("UFSFMT02E INODES VALUE \"text\" IS NOT NUMERIC")], [#cmd("SYSTERM")], [The value of INODES is not a number (digits with at most one decimal point).],
    [#cmd("UFSFMT02E INODES n.n MUST BE 1.0 TO 50.0")], [#cmd("SYSTERM")], [The percentage is out of range.],
    [#cmd("UFSFMT03E DDNAME \"text\" IS NOT A VALID DD NAME")], [#cmd("SYSTERM")], [The value of DDNAME is not a DD name.],
    [#cmd("UFSFMT04E OWNER \"text\" IS NOT A VALID NAME")], [#cmd("SYSTERM")], [The value of OWNER is not a valid name: 1 to 8 characters, letters, digits, #cmd("@"), #cmd("#") and #cmd("$"), the first not a digit. UFSFMT writes it in upper case.],
    [#cmd("UFSFMT04E GROUP \"text\" IS NOT A VALID NAME")], [#cmd("SYSTERM")], [The value of GROUP is not a valid name, by the rule of OWNER.],
    [#cmd("UFSFMT05E DATASET ALREADY CONTAINS A UFS370 FILESYSTEM OF FORMAT n")], [#cmd("SYSTERM")], [The data set holds a file system of format 1 (the boot block in block 0) or of format 2 (the magic number of UFS1 at byte 9564), and FORCE was not given. UFSFMT06I, UFSFMT07I and UFSFMT08I follow. Return code 8, nothing was written. Releases before 2.0.0 end the text after FILESYSTEM and know format 1 only.],
    [#cmd("UFSFMT05W OVERWRITING AN EXISTING UFS370 FILESYSTEM OF FORMAT n (FORCE SPECIFIED)")], [#cmd("SYSTERM")], [The same situation with FORCE. UFSFMT goes on and overwrites the file system with the format that was asked for. UFSFMT06I and UFSFMT07I follow. Releases before 2.0.0 have no OF FORMAT n.],
    [#cmd("UFSFMT06I   Volume size . . . n blocks (n.nn MB), block size n")], [#cmd("SYSTERM")], [The size of the file system that was found, in blocks of the data set. Issued with UFSFMT05E or UFSFMT05W, in mixed case, and on SYSTERM although it is an information.],
    [#cmd("UFSFMT07I   Created . . . . . yyyy-mm-dd hh:mm:ss")], [#cmd("SYSTERM")], [When the file system that was found was created. As UFSFMT06I. Not issued if the boot block has no creation time, and not issued for a file system of format 2.],
    [#cmd("UFSFMT08I SPECIFY FORCE TO OVERWRITE")], [#cmd("SYSTERM")], [Last line of the refusal that begins with UFSFMT05E.],
    [#cmd("UFSFMT09W PARM= IS NOT SUPPORTED -- CONTROL STATEMENTS ARE READ FROM SYSIN")], [#cmd("SYSTERM")], [The EXEC statement has a PARM. It is ignored.],
    [#cmd("UFSFMT10I UFSFMT version -- UFS370 disk format utility")], [#cmd("SYSPRINT")], [The banner. It is issued after SYSIN was read, also when HELP was given or SYSIN had errors. QUIET suppresses it. The version is written as built, not in upper case.],
    [#cmd("UFSFMT11E UNKNOWN KEYWORD \"text\"")], [#cmd("SYSTERM")], [A word in SYSIN is not a keyword and no keyword is waiting for its value.],
    [#cmd("UFSFMT12E KEYWORD \"text\" SPECIFIED MORE THAN ONCE")], [#cmd("SYSTERM")], [A keyword appears twice. The value that follows a repeated keyword is skipped.],
    [#cmd("UFSFMT13E KEYWORD AT END OF SYSIN HAS NO VALUE")], [#cmd("SYSTERM")], [The last word of SYSIN is a keyword that takes a value (BLKSIZE, INODES, DDNAME, OWNER, GROUP, FORMAT, UID, GID, FRAGSIZE or GROUPSIZE) without its value.],
    [#cmd("UFSFMT15E PARAMETER ERRORS -- DATASET NOT FORMATTED")], [#cmd("SYSTERM")], [One or more of the messages 01 to 04, 11, 12, 13, 17 or 100 to 105 were issued. Return code 8. Nothing was written.],
    [#cmd("UFSFMT16I FORMAT=1 DDNAME=name BLKSIZE=n INODES=n.n OWNER=name GROUP=name[ FORCE]")], [#cmd("SYSPRINT")], [With VERBOSE, format 1: the parameters in effect. OWNER and GROUP read (none) when not given. Releases before 2.0.0 have no FORMAT=1.],
    [#cmd("UFSFMT16I FORMAT=2 DDNAME=name BLKSIZE=n FRAGSIZE=n GROUPSIZE=n INODES=n.nnnn UID=n GID=n[ FORCE]")], [#cmd("SYSPRINT")], [With VERBOSE, format 2: the parameters in effect. INODES is the percentage of the space for inodes, 1.5625 when not given.],
    [#cmd("UFSFMT17E SYSIN READ ERROR -- CONTROL STATEMENTS ARE INCOMPLETE")], [#cmd("SYSTERM")], [An input/output error while reading SYSIN. Return code 8.],
    [#cmd("UFSFMT18I Format 2 (4.4BSD UFS1): block size n, fragment size n, group size n MB")], [#cmd("SYSPRINT")], [Release 2.0.0 and later. Issued after the statements were accepted: format 2 will be written, with these values. QUIET suppresses it.],
    [#cmd("UFSFMT18I Format 1 (V7), as FORMAT 1 asked; UFSD 2.0.0 does not mount it, UFSMIGR converts it to format 2")], [#cmd("SYSPRINT")], [Release 2.0.0 and later. Format 1 will be written because #cmd("FORMAT 1") was given. UFSD 2.0.0 refuses a disk of format 1 (#cmd("UFSD041E")). QUIET suppresses the message.],
    [#cmd("UFSFMT19I PARAMETERS ACCEPTED")], [#cmd("SYSPRINT")], [With VERBOSE: the statements were accepted.],
  )
]


=== Initializing the Data Set (UFSFMT20 to UFSFMT39) <apx-messages-fmt-fill>

UFSFMT first writes zero blocks into the primary extent until the extent is full. The size of the file system is the number of blocks that this wrote.

#tab(caption: [Messages UFSFMT20 to UFSFMT39])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFMT20I INITIALIZING DD name")], [#cmd("SYSPRINT")], [With VERBOSE: the fill begins.],
    [#cmd("UFSFMT21E CANNOT ALLOCATE BSAM DCB FOR DD name")], [#cmd("SYSTERM")], [No storage for the data control block. Return code 8.],
    [#cmd("UFSFMT22E CANNOT OPEN DD name FOR READ")], [#cmd("SYSTERM")], [The data set cannot be opened for reading. Return code 8.],
    [#cmd("UFSFMT22E CANNOT OPEN DD name FOR OUTPUT")], [#cmd("SYSTERM")], [The data set cannot be opened for output. Return code 8.],
    [#cmd("UFSFMT23E CANNOT ALLOCATE n BYTE BUFFER")], [#cmd("SYSTERM")], [No storage for the block of zeros. Return code 8.],
    [#cmd("UFSFMT24E DD name DID NOT REACH END OF EXTENT AFTER n BLOCKS")], [#cmd("SYSTERM")], [UFSFMT wrote 1048576 blocks and the extent did not end. The count is a safeguard, not a limit of the file system; an extent of that size or larger is refused. Return code 8.],
    [#cmd("UFSFMT24E NO BLOCKS COULD BE WRITTEN TO DD name")], [#cmd("SYSTERM")], [The first write already met the end of the extent. Return code 8.],
    [#cmd("UFSFMT25E DD name IS ALLOCATED DISP=SHR -- DISP=OLD IS REQUIRED")], [#cmd("SYSTERM")], [The DD statement has DISP=SHR. Nothing was written. Return code 8.],
    [#cmd("UFSFMT26I Initialized n blocks (n.nn MB)")], [#cmd("SYSPRINT")], [The fill is over. The count is the size of the file system. QUIET suppresses it.],
    [#cmd("UFSFMT27E DATASET TOO SMALL: n BLOCKS OF n BYTES CANNOT HOLD A FILESYSTEM")], [#cmd("SYSTERM")], [Format 1: the extent holds fewer than 8 blocks, or too few for the boot block, the superblock, two inode blocks and a root directory. Return code 8. The extent has been zeroed.],
    [#cmd("UFSFMT27E DATASET TOO SMALL: n BLOCKS OF n BYTES CANNOT HOLD A FILESYSTEM (FORMAT 2 NEEDS AT LEAST ONE MEGABYTE CYLINDER AND ITS TABLES)")], [#cmd("SYSTERM")], [Release 2.0.0 and later, format 2: the extent does not hold one cylinder of 1 MB and its tables, which is at the least 256 blocks of 4096 bytes. Return code 8. The extent has been zeroed.],
    [#cmd("UFSFMT28E DD name WRITE FAILED AFTER n BLOCKS, ABEND xxx")], [#cmd("SYSTERM")], [A write failed with an abend other than B37, D37 or E37 (those mean the end of the extent and end the fill). The code is the system completion code. Return code 8.],
    [#cmd("UFSFMT39I INITIALIZE ENDED WITH RC=n")], [#cmd("SYSPRINT")], [With VERBOSE: the return code of the fill.],
  )
]


=== Writing the File System (UFSFMT40 to UFSFMT79) <apx-messages-fmt-write>

#tab(caption: [Messages UFSFMT40 to UFSFMT79])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFMT40I FORMATTING DD name AS A FILESYSTEM")], [#cmd("SYSPRINT")], [With VERBOSE, format 1: the second phase begins.],
    [#cmd("UFSFMT40I FORMATTING DD name AS A FORMAT 2 FILESYSTEM: n GROUPS OF n FRAGMENTS, n INODES EACH")], [#cmd("SYSPRINT")], [With VERBOSE, format 2: the second phase begins. The numbers are the groups, the fragments in a group and the inodes in a group.],
    [#cmd("UFSFMT41E CANNOT ALLOCATE BDAM DCB FOR DD name")], [#cmd("SYSTERM")], [No storage for the data control block. Return code 8.],
    [#cmd("UFSFMT42E CANNOT OPEN DD name FOR UPDATE")], [#cmd("SYSTERM")], [The data set cannot be opened for BDAM update. Return code 8.],
    [#cmd("UFSFMT43E CANNOT ALLOCATE n BYTE BUFFER")], [#cmd("SYSTERM")], [No storage for a block buffer. Return code 8.],
    [#cmd("UFSFMT43E CANNOT ALLOCATE THE BUFFERS OF FORMAT 2")], [#cmd("SYSTERM")], [Release 2.0.0 and later. No storage for the buffers that the write of format 2 takes (two blocks, a superblock and the summary area). Return code 8.],
    [#cmd("UFSFMT44E WRITE OF BOOT BLOCK FAILED")], [#cmd("SYSTERM")], [Return code 8. Block 0 was not written, so the data set is not a file system and a new run needs no FORCE.],
    [#cmd("UFSFMT45E WRITE OF INODE BLOCK n FAILED")], [#cmd("SYSTERM")], [An inode block could not be written. The number is the sector. Return code 8.],
    [#cmd("UFSFMT46E WRITE OF FREE CHAIN BLOCK n FAILED")], [#cmd("SYSTERM")], [A block of the chain of free blocks could not be written. Return code 8.],
    [#cmd("UFSFMT47W FREE BLOCK CHAIN COVERS n BLOCKS, EXPECTED n")], [#cmd("SYSTERM")], [The free list does not cover as many blocks as the geometry says. The format goes on. Report it.],
    [#cmd("UFSFMT48E GEOMETRY REJECTED (RC=n)")], [#cmd("SYSTERM")], [UFSFMT could not work out a layout for these values. Return code 8.],
    [#cmd("UFSFMT49E WRITE OF SUPERBLOCK FAILED")], [#cmd("SYSTERM")], [Return code 8.],
    [#cmd("UFSFMT51I Formatted n index blocks, n inode slots")], [#cmd("SYSPRINT")], [The inode list is written.],
    [#cmd("UFSFMT52I Formatted n data blocks")], [#cmd("SYSPRINT")], [The free data blocks are written.],
    [#cmd("UFSFMT59I FORMAT ENDED WITH RC=n")], [#cmd("SYSPRINT")], [With VERBOSE: the return code of this phase.],
    [#cmd("UFSFMT60I CREATING ROOT DIRECTORY")], [#cmd("SYSPRINT")], [With VERBOSE: the root directory begins.],
    [#cmd("UFSFMT61E READ OF INODE BLOCK n FAILED")], [#cmd("SYSTERM")], [The first inode block could not be read back. Return code 8.],
    [#cmd("UFSFMT62E WRITE OF ROOT INODE FAILED")], [#cmd("SYSTERM")], [Return code 8.],
    [#cmd("UFSFMT63E WRITE OF ROOT DIRECTORY BLOCK n FAILED")], [#cmd("SYSTERM")], [Return code 8.],
    [#cmd("UFSFMT65I ROOT INODE n, DATA BLOCK n")], [#cmd("SYSPRINT")], [With VERBOSE, format 1: where the root directory is.],
    [#cmd("UFSFMT65I ROOT INODE n, DATA FRAGMENT n")], [#cmd("SYSPRINT")], [With VERBOSE, format 2: where the root directory is. The number is the fragment, counted from the start of the file system.],
    [#cmd("UFSFMT71I Root directory created, owner=name, group=name, mode=0755")], [#cmd("SYSPRINT")], [Format 1: the root directory exists. The owner and the group read (none) when not given.],
    [#cmd("UFSFMT71I Root directory created, uid=n, gid=n, mode=0755")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2: the root directory exists, with the numbers of UID and GID.],
    [#cmd("UFSFMT72I /etc/passwd and /etc/group written: root and nobody")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2: the directory #cmd("/etc") and its two files are written (@ref-fmt-etc). With an OWNER, the message goes on with a comma and the name of the owner: #cmd("root and nobody, IBMUSER").],
    [#cmd("UFSFMT79I ROOT DIRECTORY ENDED WITH RC=n")], [#cmd("SYSPRINT")], [With VERBOSE: the return code of this phase.],
  )
]


=== Format 2 (UFSFMT100 to UFSFMT106) <apx-messages-fmt-f2>

Release 2.0.0 and later. These messages report on the statements of format 2 and
on its layout. They go to SYSTERM, and each ends the scan with UFSFMT15E and return code 8. The data set is not touched. The one exception is the third text of #cmd("UFSFMT105E"), the number of groups, which can come after the fill when the data set cannot be read to learn its size; its row says what that means.

#tab(caption: [Messages UFSFMT100 to UFSFMT106])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFMT100E FORMAT VALUE \"text\" MUST BE 1 OR 2")], [#cmd("SYSTERM")], [The value of FORMAT is not 1 or 2.],
    [#cmd("UFSFMT101E UID VALUE \"text\" MUST BE A NUMBER FROM 0 TO 4294967294")], [#cmd("SYSTERM")], [The value of UID is not digits only, or is out of range. 4294967295 is refused.],
    [#cmd("UFSFMT101E GID VALUE \"text\" MUST BE A NUMBER FROM 0 TO 4294967294")], [#cmd("SYSTERM")], [The same for GID.],
    [#cmd("UFSFMT102E FRAGSIZE VALUE \"text\" IS NOT A NUMBER OF BYTES")], [#cmd("SYSTERM")], [The value of FRAGSIZE is not digits only, or is 0.],
    [#cmd("UFSFMT102E FRAGSIZE n MUST BE A POWER OF TWO FROM 512, NOT LARGER THAN BLKSIZE n AND AT MOST 8 FRAGMENTS TO A BLOCK")], [#cmd("SYSTERM")], [The fragment size does not fit the block size. At the block size 4096 it is 512, 1024, 2048 or 4096.],
    [#cmd("UFSFMT103E GROUPSIZE VALUE \"text\" IS NOT A NUMBER OF MEGABYTES")], [#cmd("SYSTERM")], [The value of GROUPSIZE is not digits only, or is 0.],
    [#cmd("UFSFMT103E GROUPSIZE n MUST BE FROM 1 TO 64")], [#cmd("SYSTERM")], [The group size is out of range.],
    [#cmd("UFSFMT104E statement IS A STATEMENT OF FORMAT 2; FORMAT 1 WAS ASKED FOR")], [#cmd("SYSTERM")], [UID, GID, FRAGSIZE or GROUPSIZE was given with FORMAT 1. Take it away, or give FORMAT 2. One message for each such statement.],
    [#cmd("UFSFMT105E GROUPSIZE n WITH FRAGSIZE n AND ONE INODE FOR EACH n BYTES NEEDS A GROUP BLOCK OF n BYTES, MORE THAN THE BLOCK OF n -- GIVE A SMALLER GROUPSIZE, A LARGER FRAGSIZE OR FEWER INODES")], [#cmd("SYSTERM")], [The group block (its tables grow with the group size, the number of inodes and the number of fragments) would not fit in one block. Change what the message says.],
    [#cmd("UFSFMT105E GROUPSIZE n GIVES n GROUPS ON n BLOCKS OF n BYTES, MORE THAN THE 240 THAT UFSD MOUNTS -- GIVE A GROUPSIZE OF AT LEAST n")], [#cmd("SYSTERM")], [The data set would have more than 240 groups, and UFSD refuses such a disk at the mount (#cmd("UFSD124E")). The numbers are the group size, the groups it gives, the blocks of the data set, the block size and the least group size in MB that gives 240 groups. Give that group size, or a larger one. The message is issued before the fill, after a read of the data set that tells its size: nothing is written, a file system that was on the data set is still there, the run ends with return code 8, and there is no #cmd("UFSFMT15E"). A data set that cannot be read this way (it has no block size, or a read ends in an error other than a block that is not there) is refused after the fill (#cmd("UFSFMT26I")) instead, and is zeroed then. If the block size of the data set is not #cmd("BLKSIZE"), the blocks in the message are an estimate: the data set was measured in its own blocks and converted by size. A group size above 64 is refused by #cmd("UFSFMT103E"), and one that makes the group block too large gets the first text of #cmd("UFSFMT105E"). Then change #cmd("FRAGSIZE") or #cmd("INODES") too, or allocate a smaller data set.],
    [#cmd("UFSFMT105E ONE INODE FOR EACH n BYTES (INODES n.nnnn) GIVES A GROUP OF n MB MORE THAN 32767 INODES, OR AN INODE TABLE THAT LEAVES NO ROOM FOR DATA -- GIVE FEWER INODES OR A SMALLER GROUPSIZE")], [#cmd("SYSTERM")], [A group would hold more than 32767 inodes, or the table of inodes would leave no room for data. The same message is issued when one inode would have to serve fewer bytes than a fragment holds.],
    [#cmd("UFSFMT106E READ OF BLOCK n FAILED")], [#cmd("SYSTERM")], [While writing format 2, a block of the data set could not be read (a part of a block is merged into what the block holds). The number is the block, counted from 0. Return code 8. The superblock is written last, so the data set is not a file system.],
    [#cmd("UFSFMT106E WRITE OF BLOCK n FAILED")], [#cmd("SYSTERM")], [A block of the data set could not be written. The same.],
  )
]


=== The Report (UFSFMT80 to UFSFMT99) <apx-messages-fmt-report>

The report is written to SYSPRINT after a successful format, in mixed case. QUIET suppresses the whole report.

#tab(caption: [Messages UFSFMT80 to UFSFMT99])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFMT80I Format summary")], [#cmd("SYSPRINT")], [The heading.],
    [#cmd("UFSFMT81I   Dataset . . . . . dsn")], [#cmd("SYSPRINT")], [The data set name from the DD statement. If there is none, the DD name.],
    [#cmd("UFSFMT82I   Block size  . . . n")], [#cmd("SYSPRINT")], [The block size.],
    [#cmd("UFSFMT83I   Total blocks  . . n (n.nn MB)")], [#cmd("SYSPRINT")], [The size of the file system. On format 2 it is a whole number of cylinders of 1 MB and can be less than the data set (UFSFMT92I).],
    [#cmd("UFSFMT84I   Inode blocks  . . n (n slots, n free)")], [#cmd("SYSPRINT")], [Format 1: the inode blocks, the inodes, and the inodes still free.],
    [#cmd("UFSFMT84I   Inodes  . . . . . n (n free)")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2: the inodes of all groups, and the inodes still free (three fewer than the inodes: 0, 1 and the root).],
    [#cmd("UFSFMT85I   Data blocks . . . n (n free)")], [#cmd("SYSPRINT")], [Format 1: the data blocks and the ones still free. The root directory takes one.],
    [#cmd("UFSFMT85I   Data blocks . . . n (n free blocks and n free fragments)")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2: the data blocks, the whole blocks that are free, and the free fragments in the blocks that are not wholly free.],
    [#cmd("UFSFMT86I   Root owner  . . . owner/group")], [#cmd("SYSPRINT")], [Format 1: the owner and the group of the root directory; each reads (none) when not given.],
    [#cmd("UFSFMT86I   Root owner  . . . uid n, gid n")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2: the numbers of the owner and the group of the root directory.],
    [#cmd("UFSFMT87I   Format  . . . . . 1 (V7)")], [#cmd("SYSPRINT")], [Release 2.0.0 and later: the format that was written. The second line of the summary, after the data set.],
    [#cmd("UFSFMT87I   Format  . . . . . 2 (4.4BSD UFS1)")], [#cmd("SYSPRINT")], [The same, for format 2.],
    [#cmd("UFSFMT88I   Fragment size . . n")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2 only: the size of a fragment in bytes.],
    [#cmd("UFSFMT89I   Groups  . . . . . n (n MB each, n inodes each)")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2 only: the number of cylinder groups, the size that GROUPSIZE gave (the last group takes what is left), and the inodes in each group.],
    [#cmd("UFSFMT90I Add to your UFSD parmlib member:")], [#cmd("SYSPRINT")], [Introduces the next line.],
    [#cmd("UFSFMT91I   MOUNT    DSN(dsn) PATH(/your/mount/point) MODE(RW)[ OWNER(owner)]")], [#cmd("SYSPRINT")], [Format 1: a MOUNT statement for the configuration member. Replace the path. OWNER() is there only when the disk was formatted with an OWNER.],
    [#cmd("UFSFMT91I   MOUNT    DSN(dsn) PATH(/your/mount/point) MODE(RO)")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2: the statement asks for read only, whatever the disk is for. Write MODE(RW) for a disk that is to be written. It has no OWNER().],
    [#cmd("UFSFMT92I   Not used  . . . . n blocks at the end of the dataset, less than one 1 MB cylinder")], [#cmd("SYSPRINT")], [Release 2.0.0 and later, format 2 only. The data set has blocks at the end that the file system does not use. Only issued when there are some. The text says that they are fewer than a cylinder. That is so unless the last cylinder group was left out because it could not hold its tables (@ref-fmt-geometry-f2): then its cylinders are counted here too.],
    [#cmd("UFSFMT99I UFSFMT ENDING WITH RC=0")], [#cmd("SYSPRINT")], [With VERBOSE: the last message of a successful run.],
  )
]

== UFSFSCK <apx-messages-fsck>

The consistency check writes to two places. The report and the findings go to
#cmd("SYSPRINT"), and the option #cmd("QUIET") suppresses the informational
ones. The errors of the statements and of the job go to #cmd("SYSTERM"), and
#cmd("QUIET") never suppresses them. All messages are new in release 2.0.0. The
numbers 009 to 099 are those of the job step, 100 and up are those of the checker.
The return code of the utility is 0, 4, 8 or 12 (@ref-fsck-rc). A message has the
form #cmd("UFSFSCnnnx"), and a finding is always a warning (#cmd("W")).

A finding ends with its verdict: #cmd(" - REPAIRED"), #cmd(" - NOT REPAIRED") or,
for a run of #cmd("CHECK"), #cmd(" - NOT REPAIRED (CHECK)"). The tables show the
text without it. In a text, #cmd("n") stands for a number and #cmd("o") for a
mode in octal.

=== The Job Step (UFSFSC009 to UFSFSC099) <apx-messages-fsck-step>

#tab(caption: [Messages UFSFSC009 to UFSFSC099])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFSC009W PARM= IS NOT SUPPORTED -- CONTROL STATEMENTS ARE READ FROM SYSIN")], [#cmd("SYSTERM")], [The #cmd("EXEC") statement has a #cmd("PARM"). It is ignored. Put the statements into #cmd("SYSIN").],
    [#cmd("UFSFSC010I UFSFSCK version -- UFSD format 2 check and repair")], [#cmd("SYSPRINT")], [The banner. It is issued after #cmd("SYSIN") was read, also for #cmd("HELP") and for statement errors. #cmd("QUIET") suppresses it.],
    [#cmd("UFSFSC011E UNKNOWN KEYWORD \"text\"")], [#cmd("SYSTERM")], [A word in #cmd("SYSIN") is not a keyword and no keyword is waiting for its value.],
    [#cmd("UFSFSC012E KEYWORD \"text\" SPECIFIED MORE THAN ONCE")], [#cmd("SYSTERM")], [A keyword appears twice. The text is the word as it was written. The value of a repeated #cmd("WORK") or #cmd("DDNAME") is skipped.],
    [#cmd("UFSFSC013E KEYWORD AT END OF SYSIN HAS NO VALUE")], [#cmd("SYSTERM")], [The last word of #cmd("SYSIN") is #cmd("WORK") or #cmd("DDNAME") without its value.],
    [#cmd("UFSFSC015E STATEMENT ERRORS -- DISK NOT CHECKED")], [#cmd("SYSTERM")], [One or more of #cmd("UFSFSC011E") to #cmd("UFSFSC013E"), #cmd("UFSFSC017E"), #cmd("UFSFSC023E") to #cmd("UFSFSC025E") were issued. Return code 12. Nothing was read from the disk.],
    [#cmd("UFSFSC016I CHECK DDNAME=ddname WORK=nK")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): what is run, #cmd("CHECK") or #cmd("REPAIR"), the DD name, and the work area in kilobytes.],
    [#cmd("UFSFSC017E SYSIN READ ERROR -- CONTROL STATEMENTS ARE INCOMPLETE")], [#cmd("SYSTERM")], [An input/output error while reading #cmd("SYSIN"). Return code 12.],
    [#cmd("UFSFSC020E BLOCK SIZE OF DD ddname IS n, NOT 4096 OR 8192")], [#cmd("SYSTERM")], [The block size of the data set is not one of a disk of format 2 that UFSD writes. Return code 12. Check the allocation of the data set (_UFSD User's Guide_, "Allocating the Data Set").],
    [#cmd("UFSFSC021E CANNOT ALLOCATE BDAM DCB FOR DD ddname")], [#cmd("SYSTERM")], [The program could not make the data control block for the DD. Return code 12.],
    [#cmd("UFSFSC022E CANNOT OPEN DD ddname FOR UPDATE")], [#cmd("SYSTERM")], [The DD is missing or the data set cannot be opened. Return code 12. Check the DD statement and the data set.],
    [#cmd("UFSFSC023E CHECK AND REPAIR ARE EXCLUSIVE")], [#cmd("SYSTERM")], [Both keywords were given. Give one.],
    [#cmd("UFSFSC024E WORK VALUE \"text\" MUST BE 4 TO 1024 (KILOBYTES)")], [#cmd("SYSTERM")], [The value of #cmd("WORK") is not a number from 4 to 1024. The work area has a minimum of 4 kilobytes. Return code 12.],
    [#cmd("UFSFSC025E DDNAME \"text\" IS NOT A DD NAME")], [#cmd("SYSTERM")], [The value of #cmd("DDNAME") is not a DD name.],
    [#cmd("UFSFSC090I n RECORDS READ, n WRITTEN; STORAGE ASKED FOR n BYTES, OF WHICH n THE WORK AREA")], [#cmd("SYSPRINT")], [The last line of the report: the records read and written, the storage the program took, and the work area in it. #cmd("QUIET") suppresses it.],
    [#cmd("UFSFSC099I UFSFSCK ENDING WITH RC=n")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): the return code.],
  )
]

=== The Report and the Errors of the Checker (UFSFSC100 to UFSFSC190) <apx-messages-fsck-report>

#tab(caption: [Messages UFSFSC100 to UFSFSC190])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFSC100I CHECK: FORMAT 2, n GROUPS, n INODES, BLOCK n, FRAGMENT n, SUPERBLOCK CLEAN")], [#cmd("SYSPRINT")], [What is checked. The first word is #cmd("REPAIR") for a run of #cmd("REPAIR"), and #cmd("CHECK") for #cmd("CHECK") and for a #cmd("REPAIR") that fell back to #cmd("CHECK") (#cmd("UFSFSC151W")). The text ends with #cmd("SUPERBLOCK NOT CLEAN") when the mark says so.],
    [#cmd("UFSFSC101I THE SUPERBLOCK IS MARKED NOT CLEAN (THE DISK WAS NOT UNMOUNTED)")], [#cmd("SYSPRINT")], [The run did not change the mark, and it says not clean. Issued by a run that does not repair. It is no finding. Run #cmd("REPAIR") to set it. #note[*A defect* (ufsd\#403): the text says that the disk was not unmounted also after an unmount or a stop that said #cmd("UFSD182W").]],
    [#cmd("UFSFSC102I SUPERBLOCK MARKED CLEAN")], [#cmd("SYSPRINT")], [A run of #cmd("REPAIR") found nothing left and set the mark to clean.],
    [#cmd("UFSFSC102I SUPERBLOCK MARKED NOT CLEAN")], [#cmd("SYSPRINT")], [A run of #cmd("REPAIR") left findings and set the mark to not clean, because it was clean.],
    [#cmd("UFSFSC110I LINKS: INODES n TO n")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): a pass over the directories begins, for these inodes (the first and the last).],
    [#cmd("UFSFSC111I INODES: GROUP n")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): the pass over the inodes has reached this group. Issued for group 0 and every sixteenth group after it.],
    [#cmd("UFSFSC112I BLOCKS: GROUPS n TO n")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): a pass over the block pointers begins, for these groups.],
    [#cmd("UFSFSC150E CANNOT READ RECORD n")], [both], [The record that holds the superblock cannot be read. Return code 12.],
    [#cmd("UFSFSC150E CANNOT READ RECORD n, THE LAST ONE OF THE FILE SYSTEM")], [both], [The last record that the file system uses cannot be read. The job step reads it before the passes begin. The usual cause is a data set that is shorter than the file system, for example an image in a data set that was allocated too small (@ref-fsck-limits). Nothing is written. Return code 12.],
    [#cmd("UFSFSC150E THE DATA SET HOLDS NO FORMAT 2 FILE SYSTEM (NO SUPERBLOCK)")], [both], [The data set has no superblock of format 2 at byte 8192: the magic number or the inode format is not that of UFS1. It is no disk of format 2 (it can be one of format 1, which #cmd("REBUILD") serves), or it is not a file system. Return code 12.],
    [#cmd("UFSFSC150E BLOCK SIZE OF THE FILE SYSTEM IS n, OF THE DATA SET n")], [both], [The superblock says another block size than the allocation. Return code 12.],
    [#cmd("UFSFSC150E FRAGMENT SIZE n IS NOT SUPPORTED")], [both], [The fragment size is not a power of two from 512 up to the block size with at most 8 fragments to a block. Return code 12.],
    [#cmd("UFSFSC150E THE FRAGMENT FIELDS OF THE SUPERBLOCK ARE INCONSISTENT")], [both], [Fragments to a block, indirect pointers to a block, inodes to a block, or the shifts of the superblock do not follow from the sizes. Return code 12.],
    [#cmd("UFSFSC150E THE GEOMETRY OF THE FILE SYSTEM IS NOT ONE UFSFSCK READS")], [both], [The superblock does not describe a file system that the program reads (@ref-fsck-limits): a number is out of range (groups, inodes or fragments of a group, cylinders, the summary area, the size), the parts of a cylinder group are out of order, overlap or leave their group, or the summary area lies in the tables of a group. Nothing is written. Return code 12.],
    [#cmd("UFSFSC150E THE FILE SYSTEM HAS n RECORDS, MORE THAN 16777216 CANNOT BE ADDRESSED")], [both], [The superblock says that the file system has more blocks than a block number of BDAM, 3 bytes, can name (@ref-fsck-limits). At a block size of 4096 the limit is 64 GB. When the data set is not that large, the superblock is damaged: restore the data set from a copy. Nothing is written. Return code 12.],
    [#cmd("UFSFSC150E BLOCK SIZE n OR WORK AREA n BYTES OUT OF RANGE")], [both], [The work area is below 4096 or above 1,048,576 bytes, or the block size is not 4096 or 8192. The job step checks both before it calls the checker (#cmd("UFSFSC024E"), #cmd("UFSFSC020E")), so only a program that calls the checker with other values gets this message. Return code 12.],
    [#cmd("UFSFSC150E THE DATA SET HAS n RECORDS, THE FILE SYSTEM USES n")], [both], [The data set is shorter than the file system. Issued only when the program that calls the checker knows the number of records of the data set. The job step #cmd("UFSFSCK") does not: for a data set that is too short it ends with #cmd("UFSFSC150E CANNOT READ RECORD n, THE LAST ONE OF THE FILE SYSTEM"). Return code 12.],
    [#cmd("UFSFSC150E NO STORAGE FOR n BYTES")], [both], [The region is too small for the program and its work area. Ask for a larger #cmd("REGION") or a smaller #cmd("WORK"). Return code 12.],
    [#cmd("UFSFSC150E NO STORAGE FOR THE SUMMARIES OF n GROUPS")], [both], [The same, for the 16 bytes for each group. Return code 12.],
    [#cmd("UFSFSC150E A GROUP OF n FRAGMENTS NEEDS A WORK AREA OF n BYTES, NOT n")], [both], [The work area cannot hold the fragment map of one group. Give #cmd("WORK") the number of kilobytes that the message asks for, rounded up. Return code 12.],
    [#cmd("UFSFSC150E READ OR WRITE OF RECORD n FAILED")], [both], [A block could not be read or written. The record is the one that failed (a record of the data set). A run of #cmd("REPAIR") may have written part of its repair before. Return code 12.],
    [#cmd("UFSFSC150E THE WORK AREA IS TOO SMALL")], [both], [The work area cannot hold a window of the disk. Give #cmd("WORK") a larger area. Return code 12.],
    [#cmd("UFSFSC151W THE DISK HAS CLUSTER MAPS OR OTHER TABLES THAN UFSD WRITES: CHECK ONLY")], [#cmd("SYSPRINT")], [#cmd("REPAIR") was given, and the disk is one that the program does not rewrite: cluster maps, a shifted cylinder group, other tables than UFSD writes, or superblock values that do not agree with each other (@ref-fsck-limits). The text does not name the last cause. The run is a #cmd("CHECK"). It is no finding. On a disk that UFSFMT wrote, the message means that the superblock is damaged: restore the data set from a copy.],
    [#cmd("UFSFSC190I n FINDING(S), n REPAIRED, n LEFT; n PASS(ES) OVER THE DIRECTORIES, n OVER THE BLOCKS")], [#cmd("SYSPRINT")], [The total of the run: findings, of them repaired, of them left, and the passes. It ends the report, before #cmd("UFSFSC090I"). It is not printed when the run ends with return code 12.],
  )
]

=== The Findings (UFSFSC200 to UFSFSC241) <apx-messages-fsck-find>

Every finding is a line of #cmd("SYSPRINT") and counts in #cmd("UFSFSC190I").
The text of the table comes before the verdict. An inode is named by its number
(the inode 2 is the root directory). A group is named by its number from 0. A
fragment is named by its number on the disk. The _UFSD User's Guide_ has the
examples of a report.

#tab(caption: [Messages UFSFSC200 to UFSFSC241])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSFSC200W GROUP n: GROUP BLOCK BAD MAGIC")], [#cmd("SYSPRINT")], [The group block does not carry the magic number of a group block. A repair rebuilds the header (the text then ends with #cmd(", REBUILT") before the verdict) when the layout allows it; otherwise the verdict is #cmd("NOT REPAIRED") and the group is not checked further.],
    [#cmd("UFSFSC200W GROUP n: GROUP BLOCK WRONG GROUP NUMBER")], [#cmd("SYSPRINT")], [The number in the block is not the number of the group. As above.],
    [#cmd("UFSFSC200W GROUP n: GROUP BLOCK WRONG NUMBER OF INODES")], [#cmd("SYSPRINT")], [The number of inodes in the block is not that of the superblock. As above.],
    [#cmd("UFSFSC200W GROUP n: GROUP BLOCK WRONG NUMBER OF FRAGMENTS")], [#cmd("SYSPRINT")], [The number of fragments in the block is not what the group has. As above.],
    [#cmd("UFSFSC200W GROUP n: GROUP BLOCK TABLES OUTSIDE THE GROUP BLOCK")], [#cmd("SYSPRINT")], [The offsets of the maps and tables in the block point outside it. As above.],
    [#cmd("UFSFSC200W GROUP n: GROUP BLOCK TABLES OVERLAP")], [#cmd("SYSPRINT")], [Two of the maps and tables of the block share bytes. As above.],
    [#cmd("UFSFSC201W GROUP n: n INODE(S) IN USE ARE MARKED FREE, THE FIRST IS n")], [#cmd("SYSPRINT")], [The inode map of the group says free for inodes that have a mode. A repair sets the map from the inodes.],
    [#cmd("UFSFSC202W GROUP n: n FREE INODE(S) ARE MARKED IN USE, THE FIRST IS n")], [#cmd("SYSPRINT")], [The inode map says used for inodes without a mode. A repair sets the map from the inodes.],
    [#cmd("UFSFSC203W GROUP n: n FRAGMENT(S) IN USE ARE MARKED FREE, THE FIRST IS n")], [#cmd("SYSPRINT")], [A fragment that an inode owns is free in the fragment map of its group. The dangerous kind: UFSD could give it to a second file. A repair sets the map from the inodes.],
    [#cmd("UFSFSC204W GROUP n: n FREE FRAGMENT(S) ARE MARKED IN USE, THE FIRST IS n")], [#cmd("SYSPRINT")], [A fragment that no inode owns is marked in use. A repair frees it. If the text ends with #cmd(" (KEPT: A POINTER CANNOT BE FOLLOWED)"), the verdict is #cmd("NOT REPAIRED"): an inode has a pointer that the program cannot follow (#cmd("UFSFSC212W")) or a type it does not know (#cmd("UFSFSC210W")), and may own the fragment.],
    [#cmd("UFSFSC205W GROUP n: DIRECTORIES n SHOULD BE n, FREE INODES n SHOULD BE n")], [#cmd("SYSPRINT")], [The counts of the group block disagree with the inodes. A repair sets them.],
    [#cmd("UFSFSC205W GROUP n: FREE BLOCKS n SHOULD BE n")], [#cmd("SYSPRINT")], [The count of free blocks of the group disagrees with the fragment map that the inodes give. A repair sets the count and the map.],
    [#cmd("UFSFSC205W GROUP n: FREE FRAGMENTS n SHOULD BE n")], [#cmd("SYSPRINT")], [The same, for the free fragments that are not part of a free block.],
    [#cmd("UFSFSC205W GROUP n: RUNS OF n FRAGMENTS n SHOULD BE n")], [#cmd("SYSPRINT")], [The number of runs of that length of free fragments disagrees. A repair sets it.],
    [#cmd("UFSFSC205W GROUP n: FREE BLOCKS OF CYLINDER n: n SHOULD BE n")], [#cmd("SYSPRINT")], [The table of the free blocks of a cylinder disagrees. Checked only for a superblock without the flag that 4.4BSD sets (@ref-fsck-passes). A repair sets it.],
    [#cmd("UFSFSC205W GROUP n: BLOCKS OF CYLINDER n: n SHOULD BE n")], [#cmd("SYSPRINT")], [The same, for the table of the free blocks by position.],
    [#cmd("UFSFSC210W INODE n: UNKNOWN FILE TYPE, MODE o")], [#cmd("SYSPRINT")], [The type in the mode of the inode is none of the seven that exist. Not repaired. The program keeps the blocks of the inode.],
    [#cmd("UFSFSC211W INODE n: NOT IN USE, BUT NOT EMPTY (MODE o); CLEARED")], [#cmd("SYSPRINT")], [An inode that has no file type holds a mode, a size or a pointer. A repair clears it, all but its generation number. The word #cmd("CLEARED") is part of the text also in a #cmd("CHECK") run.],
    [#cmd("UFSFSC212W INODE n: n BLOCK POINTER(S) POINT OUTSIDE THE DATA AREA, THE FIRST AT FRAGMENT n")], [#cmd("SYSPRINT")], [A pointer names fragments that are not inside one block of one group, or that lie in the tables of the group. Not repaired. The program does not follow the pointer. A call that would write through such a pointer, or release the block that it names, ends with 8 (@ref-lim-badptr).],
    [#cmd("UFSFSC213W INODE n: BLOCK COUNT n SHOULD BE n")], [#cmd("SYSPRINT")], [The count of 512-byte units of the inode (#cmd("di_blocks")) disagrees with the blocks it points to. A repair sets it, unless the inode also has a pointer outside the data area.],
    [#cmd("UFSFSC214W INODE n: SIZE n ENDS BEFORE THE LAST BLOCK, NUMBER n")], [#cmd("SYSPRINT")], [The size of the file is smaller than the last block it owns, or is 0 for a file that has blocks. Not repaired: #cmd("REPAIR") ends with return code 8, and so do later runs while the file stays as it is. The finding is harmless when it is left from UFSD ending while the file grew (an abend, a cancel or a failure of the system): the block past the size belongs to the file and is marked as used, and #cmd("NUMBER") is 12 or more. This holds for that case only. With another cause the size can be damaged, and the file then holds data that the size does not reach. The disk stays marked not clean, and UFSD still mounts it. Read the other lines of the report all the same: a new finding ends with the same return code. To get rid of the harmless finding, repair a copy of the disk with #cmd("fsck_ffs -y") on a host (_UFSD User's Guide_, "Checking a Disk on a Host with fsck_ffs").],
    [#cmd("UFSFSC215W INODE n: DIRECTORY SIZE n IS NOT A MULTIPLE OF 512")], [#cmd("SYSPRINT")], [A directory has whole chunks of 512 bytes. Not repaired.],
    [#cmd("UFSFSC220W FRAGMENT n IS CLAIMED MORE THAN ONCE (OR LIES IN THE SUMMARY AREA)")], [#cmd("SYSPRINT")], [Two pointers name the same fragment, or a pointer names a fragment of the summary area of the disk. #cmd("UFSFSC221I") follows and names the inodes. At most 32 fragments are named in a window of the disk. Not repaired.],
    [#cmd("UFSFSC220W AND n MORE FRAGMENT(S) IN THIS PART OF THE DISK")], [#cmd("SYSPRINT")], [More than 32 fragments are claimed twice in the window. This line counts as a finding.],
    [#cmd("UFSFSC221I FRAGMENT n IS CLAIMED BY INODE n")], [#cmd("SYSPRINT")], [An owner of a fragment of #cmd("UFSFSC220W"). One line for each inode that points to it. It is no finding.],
    [#cmd("UFSFSC230W INODE n: LINK COUNT n SHOULD BE n")], [#cmd("SYSPRINT")], [The link count of the inode is not the number of references in the directories (the entries #cmd(".") and #cmd("..") count). A repair sets it.],
    [#cmd("UFSFSC231W INODE n: A DIRECTORY NO DIRECTORY NAMES; DIRECTORIES ARE NOT RECONNECTED")], [#cmd("SYSPRINT")], [A directory with no name. Not repaired.],
    [#cmd("UFSFSC231W INODE n: NO DIRECTORY NAMES IT, LINK COUNT n, SIZE n; INODE FREED")], [#cmd("SYSPRINT")], [A lost file with link count 0 or no data. A repair clears the inode.],
    [#cmd("UFSFSC231W INODE n: NO DIRECTORY NAMES IT, MODE o, SIZE n; WOULD GO TO /lost+found")], [#cmd("SYSPRINT")], [A lost file. #cmd("CHECK") found #cmd("/lost+found").],
    [#cmd("UFSFSC231W INODE n: NO DIRECTORY NAMES IT, MODE o, SIZE n; NO /lost+found")], [#cmd("SYSPRINT")], [A lost file. #cmd("CHECK") found no #cmd("/lost+found"). Make one before the repair (@ref-fsck-lf).],
    [#cmd("UFSFSC231W INODE n: NO DIRECTORY NAMES IT, MODE o, SIZE n; NOW /lost+found/#n")], [#cmd("SYSPRINT")], [A repair named the lost file in #cmd("/lost+found") and set its link count to 1.],
    [#cmd("UFSFSC231W INODE n: NO DIRECTORY NAMES IT, MODE o, SIZE n; /lost+found HAS NO ROOM")], [#cmd("SYSPRINT")], [A repair found the directory, and it has no room for the entry. Not repaired. Remove names you do not need from it, and run the repair again.],
    [#cmd("UFSFSC231W INODE n: NO DIRECTORY NAMES IT, MODE o, SIZE n; THERE IS NO /lost+found")], [#cmd("SYSPRINT")], [A repair found no directory #cmd("/lost+found"). Not repaired. Make one (@ref-fsck-lf).],
    [#cmd("UFSFSC232W INODE n: AN ENTRY NAMES INODE n, WHICH IS NOT ON THE DISK")], [#cmd("SYSPRINT")], [A directory entry has an inode number at or above the number of inodes of the disk. The first inode named is the directory. Not repaired.],
    [#cmd("UFSFSC232W INODE n IS FREE AND n ENTRY(IES) NAME IT")], [#cmd("SYSPRINT")], [Directories hold entries for an inode that has no type. Not repaired.],
    [#cmd("UFSFSC233W INODE n: DIRECTORY BLOCK n, CHUNK AT BYTE n UNREADABLE FROM OFFSET n")], [#cmd("SYSPRINT")], [An entry of the chunk is not sound: it has a length that is below the least, not a multiple of 4, or beyond the end of the chunk, or the name does not fit. The rest of the chunk is not read. Not repaired.],
    [#cmd("UFSFSC240W GROUP n: SUMMARY n/n/n/n SHOULD BE n/n/n/n (DIRS/FREE BLKS/INODES/FRAGS)")], [#cmd("SYSPRINT")], [The summary of the group in the summary area of the disk disagrees with the counts the passes found: directories, free blocks, free inodes, free fragments. A repair sets it, unless a file claims a part of the summary area (#cmd("UFSFSC220W")). Then no summary of a group is written, and the verdict is #cmd("NOT REPAIRED").],
    [#cmd("UFSFSC241W SUPERBLOCK TOTALS n/n/n/n SHOULD BE n/n/n/n (DIRS/FREE BLKS/INODES/FRAGS)")], [#cmd("SYSPRINT")], [The totals of the superblock disagree with the sum of the groups. A repair sets them.],
  )
]

== UFSMIGR <apx-messages-migr>

The conversion program writes to two places. The report and every message go to
#cmd("SYSPRINT"). An error (an #cmd("E") message) and #cmd("UFSMIG009W") are written to
#cmd("SYSTERM") as well, and #cmd("QUIET") never suppresses them
(@ref-migr-streams). All messages are new in release 2.0.0. The numbers 009 to 099
are those of the job step, 100 and up are those of the conversion itself. The
return code of the utility is 0, 4, 8 or 12 (@ref-migr-rc). A message has the form
#cmd("UFSMIGnnnx"). In the texts, #cmd("n") stands for a number, #cmd("xxxx") for a number in
hexadecimal, #cmd("ddname") for a DD name, #cmd("path") for a path of the disk
that the message names, and #cmd("name") for an owner or a group name. The return
code that follows is in the text of the meaning.

=== The Job Step (UFSMIG009 to UFSMIG099) <apx-messages-migr-step>

#tab(caption: [Messages UFSMIG009 to UFSMIG099])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSMIG009W PARM= IS NOT SUPPORTED -- CONTROL STATEMENTS ARE READ FROM SYSIN")], [both], [The #cmd("EXEC") statement has a #cmd("PARM"). It is ignored. Put the statements into #cmd("SYSIN").],
    [#cmd("UFSMIG010I UFSMIGR version -- UFSD format 1 to format 2")], [#cmd("SYSPRINT")], [The banner. It is issued after #cmd("SYSIN") was read, also for #cmd("HELP") and for statement errors. #cmd("QUIET") suppresses it, also with #cmd("HELP").],
    [#cmd("UFSMIG011E UNKNOWN KEYWORD \"text\"")], [both], [A word in #cmd("SYSIN") is not a keyword. The text is the word in upper case.],
    [#cmd("UFSMIG012E KEYWORD \"text\" SPECIFIED MORE THAN ONCE")], [both], [A keyword appears twice. The text is the word in upper case.],
    [#cmd("UFSMIG015E STATEMENT ERRORS -- NOTHING DONE")], [both], [One or more of #cmd("UFSMIG011E"), #cmd("UFSMIG012E") or #cmd("UFSMIG017E") were issued. Return code 8. Nothing was read from either disk.],
    [#cmd("UFSMIG017E SYSIN READ ERROR -- CONTROL STATEMENTS ARE INCOMPLETE")], [both], [An input/output error while reading #cmd("SYSIN"). Return code 8, with #cmd("UFSMIG015E").],
    [#cmd("UFSMIG020E CANNOT ALLOCATE BDAM DCB FOR DD ddname")], [both], [The program could not make the data control block for #cmd("SOURCE") or #cmd("TARGET"). Return code 8.],
    [#cmd("UFSMIG021E CANNOT OPEN DD ddname FOR INPUT")], [both], [The DD is missing or the data set cannot be opened. Return code 8. Check the DD statement and the data set. The text ends with #cmd("FOR UPDATE") when the target cannot be opened again for the copy (return code 12, and the target was only read), and #cmd("UFSMIG026E ... FOR WRITING") is the same case for the mount (see below).],
    [#cmd("UFSMIG022E SOURCE IS NOT A DISK OF FORMAT 1 (A FORMAT 2 DISK NEEDS NO CONVERSION)")], [both], [Block 0 of the data set is not the boot block of format 1 (the halfwords 0002 and FFFD). It can be a disk of format 2, which is mounted as it is, or a data set that holds no disk. Return code 8.],
    [#cmd("UFSMIG023E THE SUPERBLOCK OF SOURCE FAILS THE CHECKS OF A MOUNT, OR THE BLOCK SIZE n IS NOT THE ONE IT WAS FORMATTED WITH")], [both], [The boot block is the one of format 1, but the superblock is not one that UFSD 1.x mounts, or the block size of the data set is not the block size of the disk. Return code 8. Check the allocation of the data set (_UFSD User's Guide_, "Allocating the Data Set").],
    [#cmd("UFSMIG023E NO STORAGE FOR THE READER OF SOURCE")], [both], [The region is too small. Return code 12. Ask for a larger #cmd("REGION").],
    [#cmd("UFSMIG023E A RECORD OF SOURCE CANNOT BE READ")], [both], [A read of block 0 or 1 failed. Return code 12.],
    [#cmd("UFSMIG024E BLOCK SIZE OF DD TARGET IS n, NOT 4096")], [both], [The target is not a data set with the block size 4096. Return code 8. Allocate it as @ref-migr-jcl says and format it again.],
    [#cmd("UFSMIG025E TARGET IS A DISK OF FORMAT 1; FORMAT IT WITH UFSFMT (FORMAT 2)")], [both], [The target holds a disk of format 1, which UFSMIGR does not write. Return code 8.],
    [#cmd("UFSMIG025E TARGET IS NOT A DISK OF FORMAT 2 (FIRST HALFWORDS xxxxxxxx, BYTES 9564-9567 xxxxxxxx)")], [both], [The target holds neither format. The numbers are what the program found: the first two halfwords, and the word where the magic number of format 2 should be. A data set that was never formatted shows zeros. Return code 8. Format it with #cmd("UFSFMT").],
    [#cmd("UFSMIG026E THE SUPERBLOCK OF TARGET CANNOT BE READ OR IS NOT ONE UFSD CAN USE")], [both], [The target is a disk of format 2, but its superblock fails the checks of a mount. Return code 8. Format it again.],
    [#cmd("UFSMIG026E TARGET CANNOT BE MOUNTED FOR WRITING (CLUSTER MAPS, OR NOT ENOUGH STORAGE)")], [both], [The copy could not mount the target read/write: the disk has cluster maps, which UFSD does not write, or the region is too small. Return code 12, before anything was copied. #note[*A defect* (ufsd\#379): the message also comes when the mark "not clean" cannot be written into the target because of an I/O error, and does not name this cause. #cmd("UFSD063E") comes before it then.]],
    [#cmd("UFSMIG027E LINE n OF DD ddname IS NOT AN ENTRY")], [both], [A line of #cmd("PASSWD") or #cmd("GROUP") has too few fields, an empty name, or an id that is not a number (@ref-migr-names). The program reads every line, reports each, and then ends with return code 8.],
    [#cmd("UFSMIG028E NO STORAGE FOR DD ddname")], [both], [A table of ids of #cmd("PASSWD") or #cmd("GROUP") holds no more names (65,536) or the region is too small. Return code 12. The target's own #cmd("/etc/passwd") and #cmd("/etc/group") give #cmd("UFSMIG110E NO STORAGE FOR THE NAMES").],
    [#cmd("UFSMIG028E DD ddname CANNOT BE READ")], [both], [An input/output error while reading #cmd("PASSWD") or #cmd("GROUP"). Return code 12.],
    [#cmd("UFSMIG028E NO STORAGE")], [both], [The program could not take the storage for the names, the target or the walk. Return code 12. Ask for a larger #cmd("REGION").],
    [#cmd("UFSMIG090I n RECORDS OF SOURCE READ")], [#cmd("SYSPRINT")], [The last line of the report: the number of records that the program read from the source. #cmd("QUIET") suppresses it.],
    [#cmd("UFSMIG099I UFSMIGR ENDING WITH RC=n")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): the return code.],
  )
]

=== The Plan (UFSMIG100 to UFSMIG140) <apx-messages-migr-plan>

These messages come before anything is written, in the order of the stages
(@ref-migr-order). The messages #cmd("UFSMIG110E") and #cmd("UFSMIG111E") can also
come in the copy.

#tab(caption: [Messages UFSMIG100 to UFSMIG140])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSMIG100E THE ROOT DIRECTORY OF THE TARGET CANNOT BE READ")], [both], [The target is a disk of format 2, but the check that it is empty (@ref-migr-target) cannot read it: its root directory or its #cmd("/etc"), the entries of one of the two, or the inode of #cmd("passwd") or #cmd("group") in #cmd("/etc"). Return code 12. The target was only read.],
    [#cmd("UFSMIG101E THE TARGET HOLDS path")], [both], [An object of the root directory of the target, or of its #cmd("/etc"), that #cmd("UFSFMT") does not write. At most ten are listed (@ref-migr-target).],
    [#cmd("UFSMIG102E THE TARGET IS NOT EMPTY (n OBJECTS BESIDES THE /etc OF UFSFMT), NOTHING WAS WRITTEN; FORMAT IT AGAIN")], [both], [The count of the objects, those of #cmd("UFSMIG101E") and those that were not listed. Return code 8. Format the target again with #cmd("FORCE").],
    [#cmd("UFSMIG103W LINE n OF /etc/passwd ON THE TARGET IS NOT AN ENTRY AND IS SKIPPED")], [#cmd("SYSPRINT")], [A line of #cmd("/etc/passwd") or #cmd("/etc/group") of the target, as the text says, is no entry. It is left out, and the run goes on.],
    [#cmd("UFSMIG104W /etc/passwd OF THE TARGET CANNOT BE READ")], [#cmd("SYSPRINT")], [The file is longer than 1 MB, or a block of it cannot be read, or the program has no storage for it. It comes also when #cmd("/etc") was read in the check for an empty target and cannot be read again to look the file up. Its lines are not used, and the run goes on. A #cmd("/etc") that cannot be read already in that check ends the run with #cmd("UFSMIG100E") instead. The text names #cmd("/etc/group") for the other file.],
    [#cmd("UFSMIG110E NO STORAGE FOR THE TABLES, OR MORE THAN 4096 OWNER AND GROUP NAMES")], [both], [The region is too small for the tables of the walk, or the source has more than 4,096 different owner and group names (a name that is both an owner and a group counts twice). Return code 12.],
    [#cmd("UFSMIG110E NO STORAGE FOR THE NAMES")], [both], [The region is too small for the lines of the target's #cmd("/etc/passwd") and #cmd("/etc/group"). Return code 12.],
    [#cmd("UFSMIG111E path: DIRECTORIES ARE NESTED MORE THAN 127 DEEP")], [both], [The path is too deep: 127 levels below the root convert, the 128th is refused. The path in the message is cut after 255 characters. Return code 12.],
    [#cmd("UFSMIG111E path: DIRECTORY INODE n HAS ANOTHER NAME ALREADY")], [both], [A directory of the source is reached by two paths, which a disk of format 1 does not have. The disk is damaged. Return code 12.],
    [#cmd("UFSMIG111E path: INODE n: text")], [both], [The inode of the entry cannot be read. Return code 12. The text is one of the reasons below.],
    [#cmd("UFSMIG111E path: text")], [both], [The directory cannot be read to its end, or, in the copy, a file cannot be read (the path is that of the file). Return code 12. The reasons are: #cmd("A RECORD OF THE SOURCE CANNOT BE READ"), #cmd("NO STORAGE"), #cmd("AN INODE NUMBER IS OUTSIDE THE INODE LIST"), #cmd("A BLOCK POINTER IS OUTSIDE THE VOLUME"), #cmd("A DIRECTORY ENTRY HAS NO VALID NAME"), #cmd("UNEXPECTED ERROR"). In the copy, #cmd("UFSMIG152E") follows.],
    [#cmd("UFSMIG111E path: THE ENTRY NAMES INODE n, WHICH IS FREE")], [both], [A directory entry names an inode whose mode is zero. Return code 12. The disk is damaged.],
    [#cmd("UFSMIG111E THE ROOT OF THE SOURCE CANNOT BE READ: text")], [both], [The inode of the root cannot be read. Return code 12.],
    [#cmd("UFSMIG111E THE ROOT OF THE SOURCE IS NOT A DIRECTORY")], [both], [Return code 12. The disk is damaged.],
    [#cmd("UFSMIG112E path OF THE SOURCE COLLIDES WITH THE FILE UFSFMT WROTE")], [both], [The source has a file #cmd("/etc/passwd") or #cmd("/etc/group") (@ref-migr-etc). It is counted, and #cmd("UFSMIG114E") ends the run.],
    [#cmd("UFSMIG112E /etc OF THE SOURCE IS NOT A DIRECTORY, THE TARGET HAS ONE")], [both], [The source has an object #cmd("/etc") that is a file or a link. As above.],
    [#cmd("UFSMIG113W path (TYPE xxxx) IS NOT A DIRECTORY, A FILE OR A SYMBOLIC LINK AND IS NOT CONVERTED")], [#cmd("SYSPRINT")], [A device, a pipe or a socket. #cmd("xxxx") is its mode as the inode holds it. The return code of the run is 4.],
    [#cmd("UFSMIG113W path: THE SYMBOLIC LINK HAS NO USABLE TARGET AND IS NOT CONVERTED")], [#cmd("SYSPRINT")], [The link has no target, one of 256 bytes or more, or one with a zero byte. The return code of the run is 4.],
    [#cmd("UFSMIG114E THE SOURCE HOLDS n OBJECTS THAT COLLIDE WITH THE TARGET, NOTHING WAS WRITTEN")], [both], [The count of the objects of #cmd("UFSMIG112E"). Return code 8.],
    [#cmd("UFSMIG115I SOURCE: n DIRECTORIES, n FILES (n KB), n SYMBOLIC LINKS, n FURTHER NAMES OF FILES")], [#cmd("SYSPRINT")], [What the source holds: the directories (the root, and the #cmd("/etc") that the target has, are not counted), the regular files with the size of their data in KB, the symbolic links, and the names that hard-linked files have besides the first. #cmd("QUIET") suppresses it.],
    [#cmd("UFSMIG116W n TIMES AFTER JANUARY 2038 BECOME 2038-01-19 03:14:07 UTC")], [#cmd("SYSPRINT")], [The number of times that format 2 cannot hold and that were cut (@ref-migr-times): an object with all three times after 2038 counts 3. The return code of the run is 4.],
    [#cmd("UFSMIG120E NO UID FOR OWNER name")], [both], [No line of #cmd("PASSWD") or of the target's #cmd("/etc/passwd") has this name. Each name is listed once, in the order of the names.],
    [#cmd("UFSMIG121E NO GID FOR GROUP name")], [both], [Neither the group lines, nor the user lines, have this name.],
    [#cmd("UFSMIG122E n NAMES HAVE NO ENTRY IN PASSWD OR GROUP, NOTHING WAS WRITTEN; ADD THEM, OR GIVE NOBODY")], [both], [The number of the names of #cmd("UFSMIG120E") and #cmd("UFSMIG121E"). Return code 8.],
    [#cmd("UFSMIG123I OWNER name HAS NO ENTRY AND BECOMES 65534")], [#cmd("SYSPRINT")], [With #cmd("NOBODY"): this name gets the number 65534 (the text says #cmd("GROUP") for a group). #cmd("QUIET") suppresses it.],
    [#cmd("UFSMIG124E OWNER name HAS THE ID n, THE LARGEST UFSMIGR CAN CARRY IS 99999999")], [both], [The id is too large for the owner field of the inode (the text says #cmd("GROUP") for a group). Return code 8.],
    [#cmd("UFSMIG130E THE TARGET HAS n FREE INODES, THE SOURCE NEEDS n; FORMAT THE TARGET WITH MORE (INODES)")], [both], [The target has too few inodes. Return code 8. Format it again with a larger #cmd("INODES"), or in a larger data set.],
    [#cmd("UFSMIG131E THE TARGET HAS ROOM FOR n FRAGMENTS OF n BYTES, THE DATA OF THE SOURCE NEEDS AT LEAST n; FORMAT A LARGER TARGET")], [both], [The free fragments of the target are fewer than the least that the source needs (@ref-migr-room). A hole of a file is counted as if it were data. Return code 8.],
    [#cmd("UFSMIG140I CHECK ENDED, NOTHING WAS WRITTEN: THE CONVERSION WOULD GO THROUGH")], [#cmd("SYSPRINT")], [The last message of a run of #cmd("CHECK") that found nothing to refuse. The return code is 0, or 4 after #cmd("UFSMIG113W") or #cmd("UFSMIG116W"). #cmd("QUIET") suppresses it.],
  )
]

=== The Copy (UFSMIG150 to UFSMIG162) <apx-messages-migr-copy>

#tab(caption: [Messages UFSMIG150 to UFSMIG162])[
  #table(columns: (2.9in, 0.9in, 1fr),
    [Message], [Written to], [Meaning and action],
    [#cmd("UFSMIG150E path: text")], [both], [A write to the target failed, for the object of the path. The text is #cmd("NO SPACE LEFT ON THE TARGET"), #cmd("NO FREE INODE LEFT ON THE TARGET"), #cmd("I/O ERROR ON THE TARGET") or #cmd("ERROR ON THE TARGET"). Return code 12, with #cmd("UFSMIG152E"). The room that the plan tested is a lower bound (@ref-migr-room): format a larger target.],
    [#cmd("UFSMIG151I DIRECTORY path")], [#cmd("SYSPRINT")], [With #cmd("VERBOSE"): the copy makes this directory. #cmd("QUIET") suppresses it.],
    [#cmd("UFSMIG152E THE TARGET IS INCOMPLETE AND NOT CLEAN, FORMAT IT AGAIN")], [both], [The copy failed, or its last write to the disk failed. It is also issued when a read or a write of the target failed at any time during the copy, or a work buffer for the target could not be had, although the copy went on. Return code 12. Format the target again with #cmd("FORCE"). The source is as it was.],
    [#cmd("UFSMIG153E THE COPY DID NOT MAKE WHAT THE SOURCE HELD: n DIRECTORIES, n FILES, n SYMBOLIC LINKS, n FURTHER NAMES, EXPECTED n, n, n, n")], [both], [The counts of the copy differ from those of the plan. The target is not a disk to use. Return code 12. Format it again.],
    [#cmd("UFSMIG160I CONVERTED n DIRECTORIES, n FILES (n KB), n SYMBOLIC LINKS, n FURTHER NAMES OF FILES")], [#cmd("SYSPRINT")], [What the copy made. The counts are those of #cmd("UFSMIG115I"). #cmd("QUIET") does not suppress it.],
    [#cmd("UFSMIG161I n OWNER AND GROUP NAMES, n OF THEM MAPPED TO 65534")], [#cmd("SYSPRINT")], [The number of different names that the source used, and how many of them #cmd("NOBODY") gave 65534. #cmd("QUIET") does not suppress it.],
    [#cmd("UFSMIG162I SOURCE WAS NOT CHANGED; RUN UFSFSCK ON TARGET")], [#cmd("SYSPRINT")], [The last line of a conversion. Run #cmd("UFSFSCK") on the target (@ref-fsck). #cmd("QUIET") does not suppress it.],
  )
]
