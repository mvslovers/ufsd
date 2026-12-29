#import "../bookmaster/bookmaster.typ": *

= The Started Task and Its Utilities <ref-stc>

#idx("started task")
This chapter describes the started task UFSD (ufsd) as MVS sees it: its
modules, its procedure, how it gets its authority, the order of its console
messages at the start and at the end, and its return codes. The last section
describes the cleanup utility UFSDCLNP. The format utility UFSFMT and the
consistency check UFSFSCK have a chapter each (@ref-fmt, @ref-fsck).

== The Load Modules <ref-stc-modules>

#idx("load modules")
The install job puts six load modules into #cmd("UFSD.LINKLIB"):

#tab(caption: [The load modules of UFSD 2.0.0])[
  #table(columns: (1.1in, 0.7in, 1fr),
    [Module], [AC], [Use],
    [#cmd("UFSD")], [1], [The server. It runs as the started task #cmd("UFSD").],
    [#cmd("UFSDSVC")], [0], [The SVC routine, 2,488 bytes of assembler, loaded
      as type 3 into the common storage (CSA) with no C runtime. It is not a job
      step. UFSD loads it at the start, points an SVC at it, and frees it at the
      end. Clients reach it with that SVC. It replaces the router #cmd("UFSDSSIR")
      of the releases before 2.0.0.],
    [#cmd("UFSDCLNP")], [1], [The cleanup utility (@ref-stc-clnp).],
    [#cmd("UFSFMT")], [0], [The format utility (@ref-fmt).],
    [#cmd("UFSFSCK")], [0], [The consistency check and repair of a disk of
      format 2 (@ref-fsck). Release 2.0.0 and later.],
    [#cmd("UFSMIGR")], [0], [The conversion of a disk of format 1 into a disk of
      format 2 (@ref-migr). Release 2.0.0 and later.],
  )
]

The first three modules are reentrant. #cmd("UFSFMT"), #cmd("UFSFSCK") and
#cmd("UFSMIGR") are serially reusable only. The client library #cmd("libufs") is not a load module. It is linked into the
programs that use UFSD and is described in @ref-lib.

== The Subsystem <ref-stc-subsys>

#idx("subsystem")
#idx("UFS2")
#idx("SVC", "transport")
UFSD registers an entry of the subsystem #cmd("UFS2"). The name is compiled into
UFSD and into every client. The registration is done at the start
(#cmd("UFSD034I")) and removed at a clean end (#cmd("UFSD095I")). The entry is a
directory and nothing else: it has no vector table, and no request goes through
it. A client finds the anchor of UFSD through it, and with the anchor the number
of the SVC (@ref-cfg-svc).

A client issues that SVC. The routine #cmd("UFSDSVC") runs in the address space
and under the task of the client, in supervisor state. It checks the parameter list
of the client in the storage key of the client, copies the request into a block
of the common storage, queues it, wakes UFSD and waits there for the answer. UFSD
takes the requests off the queue one at a time and posts the client. Release
2.0.0 and later: after at most 32 requests it looks at its console, also while
requests are left on the queue, and serves those next without a wait in
between. A #cmd("MODIFY") or #cmd("STOP") command is therefore answered while
clients keep the queue filled. The
routine copies the answer back in the key of the client. It copies at most 256
bytes of parameter and at most 4096 bytes of data. A parameter list or a buffer
that the key of the client may not store to (or fetch from) is touched in that key,
so the client gets the system abend S0C4 in its own task, and UFSD does not
store anything for it. A range that reaches 16 MB or wraps is refused as
#cmd("UFSD_RC_INVALID") without a probe.

Only one UFSD can run at a time, because only one entry of the name can
be registered. A second start is refused (@ref-stc-start).

The SVC routine answers a call without bothering UFSD in these cases, and the
client's call returns the code as its result: #cmd("UFSD_RC_CORRUPT") when
there is no server or it is going away, #cmd("UFSD_RC_NOREQ") when all 32
request blocks are in use or MVS has no storage for the recovery of the call,
and #cmd("UFSD_RC_INVALID") when the eye catcher, a length or a range is wrong.

A task that is cancelled, detached or abends while its call is in the SVC
routine leaves no request block, buffer or count behind: the routine's recovery
gives them back, or hands them to the server, which does so when it has finished
with the request.

Releases before 2.0.0 reached UFSD through the subsystem interface of MVS
(#cmd("IEFSSREQ")) under the name #cmd("UFS1"), and needed an authorised caller.
A program of such a release does not find #cmd("UFS2") (section "Compiling and
Linking Again After an Upgrade" of the _UFSD User's Guide_).

== Authority <ref-stc-auth>

#idx("authorization")
#idx("APF")
UFSD and UFSDCLNP work in supervisor state and in storage of key 0, so they
must run authorised. A client of UFSD needs no authority from release 2.0.0 (the
SVC routine takes the call in supervisor state and copies in the key of the
caller). The authority of a client decides its identity (@ref-cfg-identity). The
authority that UFSD itself needs comes in two ways:

#tab(caption: [The two ways to authority])[
  #table(columns: (1.4in, 1.6in, 1fr),
    [Way], [Message], [Notes],
    [The SVC 244 of RAKF], [#cmd("UFSD007I AUTHORIZED BY SVC (MODULE KEY 8)")],
      [The module is fetched into storage of key 8, because the step was not
      authorised when MVS loaded the program. TK4- and TK5 have RAKF.],
    [The library is in the APF list], [#cmd("UFSD007I AUTHORIZED BY LIBRARY (MODULE KEY 0)")],
      [The module is fetched into storage of key 0. MVS 3.8j reads the APF
      list at the IPL only.],
  )
]

Without either, the start fails with return code 8 and this message:

#cmd("UFSD091E APF SETUP FAILED RC=n (STEPLIB NOT APF AUTHORIZED?)")

UFSDCLNP fails the same way
with #cmd("UFSD141E"). The key in the message is inferred from the way, not
measured. Release 1.5.0 was tested on the RAKF route only. Releases 1.5.1 and 1.5.2 were
tested on neither route again.

== The Procedure <ref-stc-proc>

#idx("procedure")
The sample library holds the procedure as #cmd("UFSD.SAMPLIB(UFSD)"):

#screen(```
//UFSD     PROC M=UFSDPRM0,
//            D='SYS2.PARMLIB'
//UFSD     EXEC PGM=UFSD,REGION=4M,TIME=1440
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//UFSDPRM  DD  DISP=SHR,DSN=&D(&M),FREE=CLOSE
//SYSUDUMP DD  SYSOUT=*
```)

(The comment lines of the member are left out.)

#tab(caption: [The parts of the procedure])[
  #table(columns: (1.2in, 1fr),
    [Part], [Meaning],
    [#cmd("M=")], [The member of the configuration. The default is
      #cmd("UFSDPRM0"). The statements in it are described in @ref-cfg.],
    [#cmd("D=")], [The data set of the member. The default is
      #cmd("SYS2.PARMLIB"). On a system where that data set does not exist, give
      another one, as in #cmd("S UFSD,D='SYS1.PARMLIB'"), or change the default
      in the procedure.],
    [#cmd("REGION=4M")], [The region.],
    [#cmd("TIME=1440")], [The time limit of the step. The value 1440 means that
      there is no limit.],
    [#cmd("STEPLIB")], [The library with the modules. It must be authorised as
      described above if the APF way is used.],
    [#cmd("UFSDPRM")], [The configuration member. It is closed and freed once
      UFSD has read it (#cmd("FREE=CLOSE")). A change of the member is
      therefore seen at the next start only.],
    [#cmd("SYSUDUMP")], [The dump of an abend.],
  )
]

Start and stop the task from the console:

#screen(```
S UFSD
S UFSD,M=UFSDPRM1
S UFSD,D='SYS1.PARMLIB'
F UFSD,command
P UFSD
```)

The member #cmd("UFSD") has to be in a procedure library of the system. The
install job does not copy it there.

== Reading the Console <ref-stc-console>

#idx("console")
UFSD takes the commands #cmd("MODIFY") and #cmd("STOP") through the console
interface of MVS. It accepts the start request and four queued #cmd("MODIFY")
commands at once. A command that arrives while the queue is full is rejected
by MVS itself. The commands are described in @ref-cmd.

All messages of UFSD are written with #cmd("WTO") without a routing code of
their own and have the form #cmd("UFSDnnnx"), where _x_ is I, W or E
(information, warning, error). They are at most about 124 characters long.
The numbers are not ordered by topic, so use @apx-messages to look up a
message.

== Starting <ref-stc-start>

#idx("start", "order of messages")
The messages of a start come in the order of the table. A line in brackets
appears only in some cases. The start ends with return code 8 at any of the
points where an error is listed, and the task is not usable then.

#tab(caption: [The steps of a start])[
  #table(columns: (1.6in, 1fr),
    [Messages], [Step],
    [#cmd("UFSD090E")], [The console interface could not be set up. Return code 8.],
    [#cmd("UFSD091E")], [No authority (@ref-stc-auth). Return code 8.],
    [#cmd("UFSD000I"), #cmd("UFSD005I"), [#cmd("UFSD006W")], #cmd("UFSD007I")],
      [The banner: the version and commit of the build, the version of the C
      runtime, a warning if the build came from a changed working tree, and the
      way to the authority. The recovery from an abend is active from here
      on.],
    [#cmd("UFSD155W"), #cmd("UFSD156W"), #cmd("UFSD189W"), #cmd("UFSD143E"), #cmd("UFSD171I"),
      #cmd("UFSD152W"), #cmd("UFSD144I"), #cmd("UFSD175W"), #cmd("UFSD145I") to
      #cmd("UFSD148I"), #cmd("UFSD153W"), #cmd("UFSD154I")],
      [The reclaim of an earlier run (@ref-stc-reclaim). They appear only if an
      anchor of an earlier run exists. #cmd("UFSD152W") can also come after
      #cmd("UFSD144I").],
    [#cmd("UFSD002E"), #cmd("UFSD003E")], [The reclaim found a running or a stopping
      server, an anchor that cannot be checked, or failed. Return code 8.],
    [[#cmd("UFSD004I")]], [An earlier run was reclaimed.],
    [#cmd("UFSD092E")], [The anchor in the common storage could not be allocated. Return
      code 8.],
    [#cmd("UFSD038E"), #cmd("UFSD039E")], [The common storage could not be set up. Return
      code 8.],
    [#cmd("UFSD030I") to #cmd("UFSD033I")], [The common storage: the anchor and the
      request pool, the buffer pool and the trace table.],
    [#cmd("UFSD034I")], [The subsystem entry is registered. A failure is one of
      #cmd("UFSD091E") (the second message of this number), #cmd("UFSD094E") or
      #cmd("UFSD025E"). Return code 8.],
    [#cmd("UFSD035I")], [The SVC routine is loaded. A failure is #cmd("UFSD026E") or
      #cmd("UFSD027E"). Return code 8.],
    [#cmd("UFSD045I"), #cmd("UFSD047I")], [The session table and the table of open
      files. A failure is #cmd("UFSD045E") to #cmd("UFSD048E"). Return code 8.],
    [#cmd("UFSD100W") to #cmd("UFSD107E"), #cmd("UFSD172E"), #cmd("UFSD174E"),
      #cmd("UFSD061E")], [The configuration cannot be read, has no root, has no
      storage for its statements, or has an #cmd("SVC") statement that cannot be
      used (@ref-cfg-errors). Return code 8, after the end procedure below.],
    [#cmd("UFSD060I"), #cmd("UFSD122W"), #cmd("UFSD123W"), #cmd("UFSD125W"),
      #cmd("UFSD126W")], [Each file system is mounted (@ref-cfg-mount). Nothing
      is scanned at the mount: no scan of free lists and no freeing of unlinked
      inodes (@ref-stc-unlinked). Release 2.0.0 and later:
      #cmd("UFSD164I") comes before the #cmd("UFSD060I") of a file system that
      the member asked for read/write and that UFSD cannot write. When there is
      no storage for the disk buffers, #cmd("UFSD183W") comes before it. A
      disk of
      format 1 is refused with #cmd("UFSD041E"), for the root
      followed by #cmd("UFSD061E"), for a #cmd("MOUNT") statement by
      #cmd("UFSD123W").],
    [#cmd("UFSD040I")], [The number of mounted file systems.],
    [#cmd("UFSD177W"), #cmd("UFSD178W"), #cmd("UFSD176I"), #cmd("UFSD179E")], [Release 2.0.0 and
      later. UFSD reads #cmd("/etc/passwd") and #cmd("/etc/group") after the mounts and before
      the first caller can get in (@ref-cfg-identity). #cmd("UFSD177W") for a file that is missing or cannot be read, #cmd("UFSD178W") for
      each line that it skips, and #cmd("UFSD176I") with what it kept. A failure is #cmd("UFSD179E"), no storage
      for the table. Return code 8, after the end procedure below.],
    [#cmd("UFSD167I")], [The SVC slot is taken, last of all. The text names the
      number, the entry that was in the slot, and the address of the routine. A
      slot that is not free, or a number outside 200 to 255, ends the start with
      #cmd("UFSD168E") or #cmd("UFSD172E"), and #cmd("UFSD173E") if UFSD
      cannot enter supervisor state for it (@ref-cfg-svc). Return code 8, after the
      end procedure below.],
    [#cmd("UFSD001I")], [UFSD is ready for clients. The text shows the version, the
      number of file systems, the size of the common storage, and the sizes of
      the session table and the table of open files.],
  )
]

If the mount of the root file system or the reading of the configuration
fails, for example because the root is a disk of format 1
(#cmd("UFSD041E"), #cmd("UFSD061E")), the start runs the normal end procedure of @ref-stc-stop for what it has
set up so far and then ends with return code 8. There are no clients yet,
so this is quick and leaves no common storage behind.

=== Reclaim at the Start <ref-stc-reclaim>

#idx("reclaim")
Before UFSD allocates anything, it looks for the anchor of an earlier run.
The result depends on the state of the anchor and on whether the address space
that owned it still exists. The steps and the table of decisions are in the
chapter on recovery of the _UFSD User's Guide_. In short:

- an anchor whose server is gone is freed (#cmd("UFSD145I") to
  #cmd("UFSD148I")), and #cmd("UFSD004I") follows. If the dead server still holds
  the SVC slot, #cmd("UFSD144I") comes first and says it is given back
  (#cmd("UFSD175W") says that the entry is not that of the routine of the
  anchor and was left alone). The callers that wait for an answer are told that
  UFSD is gone (#cmd("UFSD171I"));
- an anchor of a running server is not touched, and the start ends with
  #cmd("UFSD155W") and #cmd("UFSD002E")\;
- an anchor of a server that is still stopping is not touched either, and the
  start ends with #cmd("UFSD189W") and #cmd("UFSD002E")\;
- an anchor that cannot be checked is not touched by the start either
  (#cmd("UFSD156W"), #cmd("UFSD002E")). #cmd("UFSDCLNP") frees it
  (@ref-stc-clnp);
- if clients are still inside the SVC routine, the reclaim waits for them for
  about 12 seconds, then prints #cmd("UFSD152W") and goes on\;
- after #cmd("UFSD144I"), the reclaim lets 0.2 seconds pass and looks again
  before it frees anything. If a client is in the routine now, and the wait
  before did not run out, it waits in the same way, and #cmd("UFSD152W")
  follows #cmd("UFSD144I") if that wait runs out.

=== Unlinked Inodes <ref-stc-unlinked>

#idx("unlinked inodes")
Release 2.0.0 and later. A file that is open when its last name is removed
keeps its inode, with a link count of 0, until the last close (@ref-lib-remove).
Release 1.5.4 keeps such a file until its last close, too.
While the server runs, an open count in the table of open files keeps the
inode and frees it, with its blocks, at the last close or when the session ends.
An unmount of the file system and a stop of the server free such a file, too,
as its last close would. If it cannot be freed then, because a read or a write
fails or a block pointer is damaged, the file system is not marked clean
(#cmd("UFSD182W")).

If UFSD abends or is cancelled first, no one has the file open at the next
start, and nothing names the inode. UFSD does not look for such inodes at a
mount: the mount of a
file system reads no inode list, and no message tells of it. The inode stays in
use, with its blocks, until #cmd("UFSFSCK") finds it and frees it (the section
"Checking a Disk of Format 2" of the _UFSD User's Guide_ and @ref-fsck).

== Stopping <ref-stc-stop>

#idx("stop", "order of messages")
#cmd("P UFSD") and #cmd("F UFSD,SHUTDOWN") end the main loop of the task and
start the end procedure. The stop command gives no message of its own.

=== The Normal End

The order of the steps is: announce, close the door, close the file systems,
wait for the clients, give the SVC back, look for clients once more, free the
storage.

#tab(caption: [The steps of a normal end])[
  #table(columns: (1.6in, 1fr),
    [Messages], [Step],
    [#cmd("UFSD098I")], [The end procedure starts.],
    [#cmd("UFSD171I")], [The active flag in the anchor is cleared. The SVC
      routine refuses new requests (#cmd("UFSD_RC_CORRUPT")), and the clients
      that wait for an answer are told that UFSD is stopping and leave at once.
      The message comes only if there were such clients, and tells their number.],
    [#cmd("UFSD131I"), #cmd("UFSD182W") or #cmd("UFSD130W")], [Each file system that is not
      mounted with #cmd("MODE(RO)") is closed, the root included, and the data
      sets are closed. One message for each file system. For a file system of
      format 2 the close writes what UFSD still holds of the groups, the
      summaries, the superblock and the block buffers, and then, with a write of
      its own, the mark that says the disk is clean. Before the close, a removed
      file that is still open is freed. #cmd("UFSD182W") says that
      the close went through, but that since the mount a read or a write of the
      disk failed, or a request got no storage for a work buffer, or such a
      file could not be freed.
      #cmd("UFSD130W") says that a write of the close failed. After either one
      the disk is not marked clean.],
    [#cmd("UFSD163W")], [Release 2.0.0 and later, and only for a file system
      that uses block buffers. Not all that the buffers still held for a file
      system was written: a write failed, or its group blocks could not be
      written and UFSD therefore wrote none of them. One message for
      each such file system, after its #cmd("UFSD130W").],
    [#cmd("UFSD165W")], [Release 2.0.0 and later, and only for a file system
      that uses group buffers. What the group buffers still held for a file
      system could not be written. One message for each such file system,
      after its #cmd("UFSD130W"), and after its #cmd("UFSD163W") if there is
      one.],
    [#cmd("UFSD169I")], [The SVC slot is given back: the entry was written back
      and read again, and it reads as it did when UFSD took the slot. The server
      gives the slot back also when the wait for the clients ran out. If it
      cannot, #cmd("UFSD170W") says so and keeps the common storage; the next
      step is #cmd("UFSD099I"). If the wait had not run out, UFSD lets 0.2
      seconds pass after #cmd("UFSD169I") and looks at the count of clients
      again.],
    [#cmd("UFSD098W")], [Only if clients were still in the SVC routine after about
      10 seconds, or an answer on its way to a client that had been cancelled,
      detached or abended had not arrived by then, or a client was in the
      routine 0.2 seconds after #cmd("UFSD169I"). The common storage is kept,
      and the next step is #cmd("UFSD099I").],
    [#cmd("UFSD095I")], [The subsystem entry is deregistered.],
    [#cmd("UFSD036I")], [The SVC routine is unloaded.],
    [#cmd("UFSD048I")], [The table of open files is freed.],
    [#cmd("UFSD046I")], [The session table is freed.],
    [#cmd("UFSD096I")], [The pools of the common storage are freed.],
    [#cmd("UFSD099I")], [The end procedure is complete.],
  )
]

The task ends with return code 0, also after #cmd("UFSD098W").

#idx("stop", "start during a stop")
From the first step until the subsystem entry is deregistered
(#cmd("UFSD095I")), a start and #cmd("UFSDCLNP") free nothing and say
#cmd("UFSD189W") (@ref-stc-reclaim). After #cmd("UFSD095I") they find no
entry: a start goes on, and #cmd("UFSDCLNP") says #cmd("UFSD142I"). A stop that
keeps the common storage says no #cmd("UFSD095I"). There the refusal ends when
the stop is through with the storage, shortly before #cmd("UFSD099I"). In both
cases, wait for #cmd("UFSD099I").

=== The Abend Path <ref-stc-abend>

#idx("ESTAE")
UFSD has a recovery routine for abends of the task (ESTAE). It runs when the
task abends or is cancelled. In the usual case it writes these messages, in
this order (during a stop it writes none, see below):

#screen(```
UFSD098E UFSD ABEND INTERCEPTED -- EMERGENCY SHUTDOWN
UFSD131I SUPERBLOCK WRITTEN FOR DSN=dsn
UFSD097W ABEND SHUTDOWN -- SVC n GIVEN BACK, CSA RETAINED, RECLAIMED AT NEXT START
```)

The #cmd("UFSD097W") has three forms. #cmd("SVC n GIVEN BACK") says that the slot
is back in the table. #cmd("SVC n NOT GIVEN BACK") says that it is not, because
the entry no longer names the routine of UFSD and was left alone (the next
start's reclaim then gives the slot back, or says #cmd("UFSD175W")).
A message without the SVC says that UFSD had not taken the slot yet.

There is a #cmd("UFSD131I") (or #cmd("UFSD130W")) for each file
system that is written back. #cmd("UFSD182W") is not issued on this path.
#cmd("UFSD163W") and #cmd("UFSD165W") can follow a #cmd("UFSD130W") here\; no
request was in progress then. Both can also follow a
#cmd("UFSD131I"): a request was in progress, and a group block of the file
system had been dropped unwritten earlier.

*A file system of format 2* is not marked clean on this path (release 2.0.0 and
later), and #cmd("UFSD131I") does not say that it is. UFSD records in the control
block of the task whether a request of a client or an operator command is in
progress. The routine reads it. If one is, the group cache and the block buffer
of the disk are dropped without a write, and the disk holds what was written
before. If none is, everything finished is on the disk already, and the routine
writes what is still in storage. In both cases the superblock keeps the mark
#cmd("fs_clean") 0 that the mount wrote. The same holds when the routine could
not enter supervisor state (#cmd("UFSD097E") below). A stop and #cmd("UNMOUNT")
write the clean mark, when every write of the close went through and nothing
failed since the mount.

Three other cases exist:

#idx("stop", "cancelled")
- *An abend or a cancel during a stop.* The routine gives the SVC slot back,
  if the stop had not done so yet, and ends. It writes no message and frees no
  storage\; what the stop had not done stays undone. The next start or
  #cmd("UFSDCLNP") reclaims, also when the ASCB of the server belongs to
  another address space by then. After #cmd("UFSD095I") there is nothing to
  reclaim: what the stop had not freed stays in the common storage until the
  next IPL.
- *#cmd("UFSD096E").* The routine did not find the control block of the task.
  Nothing was quiesced, and the storage is kept. No other message follows.
- *#cmd("UFSD097E").* The routine could not enter supervisor state. The
  storage is kept and the active flag stays set. The next start decides by the
  liveness check: it reclaims when the server's address space is gone, and
  refuses only with #cmd("UFSD155W") or #cmd("UFSD156W"). Only after
  #cmd("UFSD156W") does #cmd("UFSDCLNP") work. After #cmd("UFSD155W") it
  refuses too. The message comes before the superblocks are
  written. The same message can also appear at a normal stop. Removed files
  that are still open are not freed on either way. This path was
  read from the source and has not been run.

Before the first message, in one window in key 0, the routine clears the active
flag, then gives the SVC slot back, then tells the callers that wait for an
answer that UFSD is gone. It takes no lock, issues no message and does not wait.
The order matters: a slot that is given back while the flag is still set lets
a client that looks at the anchor issue an SVC that is not defined, and MVS ends
that client's task with an abend. It frees no storage, because another address
space may be running inside the SVC routine or using the pools. The dump of the abend is taken after the routine. The next
start, or #cmd("UFSDCLNP"), frees what is left. The task has no #cmd("UFSD099I")
on this path.

The call of a client that is told that UFSD is gone returns
#cmd("UFSD_RC_CORRUPT"). That also holds for a client whose answer UFSD had ready
but had not yet posted, so no job stays waiting for it. A request that UFSD was
working on, or had answered, may have been carried out, in whole or in part.
When the routine did not run, or ended with #cmd("UFSD096E") or
#cmd("UFSD097E"), the clients wait until the reclaim of the next start or of
#cmd("UFSDCLNP") tells them.

During the termination of an abended task only the first and the last message
reach the console reliably. The last message is therefore the one that tells
the state of the storage.

== Return Codes <ref-stc-rc>

#idx("return codes", "UFSD")
UFSD ends with return code 0 after a normal stop. Every failure of the start
ends the step with return code 8, after a message that says what failed. The
abend of the task is a system or user completion code and not a return code.

== The Cleanup Utility UFSDCLNP <ref-stc-clnp>

#idx("UFSDCLNP")
#cmd("UFSDCLNP") runs the same reclaim as the start of UFSD (@ref-stc-reclaim)
and nothing else. It frees the common storage of an earlier run without
starting a server. It is a started task or a batch step with one DD statement:

#screen(```
//UFSDCLNP PROC
//CLEANUP  EXEC PGM=UFSDCLNP
//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
```)

The library needs the same authority as that of UFSD (@ref-stc-auth). The
program reads no input and takes no parameter. Start the procedure with
#cmd("S UFSDCLNP") or put the step into a job.

#tab(caption: [The messages and return codes of UFSDCLNP])[
  #table(columns: (1.6in, 0.7in, 1fr),
    [Message], [Code], [Meaning],
    [#cmd("UFSD140I")], [], [The program starts.],
    [#cmd("UFSD141E")], [8], [No authority.],
    [#cmd("UFSD142I")], [0], [The subsystem is not registered. There is nothing to
      free.],
    [#cmd("UFSD155W"), #cmd("UFSD157W")], [8], [The server is running. Nothing was freed.],
    [#cmd("UFSD189W"), #cmd("UFSD157W")], [8], [The server is stopping. Nothing was freed.],
    [#cmd("UFSD143E")], [8], [The program could not enter supervisor state.],
    [#cmd("UFSD171I"), #cmd("UFSD152W"), #cmd("UFSD144I"), #cmd("UFSD175W"),
      #cmd("UFSD145I") to #cmd("UFSD148I")], [], [The steps of the reclaim
      (@ref-stc-reclaim). #cmd("UFSD152W") says that a count of clients did not
      reach zero. It can also come after #cmd("UFSD144I").],
    [#cmd("UFSD153W"), #cmd("UFSD154I")], [], [An anchor that is not valid and is
      not freed (the entry of the subsystem is removed); no anchor to free.],
    [#cmd("UFSD149I")], [0], [The cleanup is complete.],
  )
]

If the anchor does not name a live address space, #cmd("UFSDCLNP") reclaims it,
including the case that the anchor carries no address space at all
(#cmd("UFSD156W")). Where #cmd("S UFSD") refuses with #cmd("UFSD156W"), #cmd("UFSDCLNP")
works. After #cmd("UFSD155W") or #cmd("UFSD189W") it refuses as well. The
table of decisions is in the _UFSD User's Guide_.
