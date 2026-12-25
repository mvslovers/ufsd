#import "../bookmaster/bookmaster.typ": *

= Removing UFSD <ug-remove>

#idx("removal")
#idx("uninstall")
This chapter takes UFSD off an MVS 3.8j system and frees its FMID, so that
it can be installed again. The main way lets SMP do the work: a dummy
function, #cmd("TUFSDEL"), deletes every release of UFSD, and the load modules
leave both libraries with it. A way that uses UCLIN alone stays as the
fallback (@ug-remove-uclin); the upgrade routes of @ug-install-upgrade use it
too. If you want to move to a newer release, you are in the wrong chapter: a
release deletes its predecessor when it is installed, and the last step below
would scratch the libraries that the new release installs into.

== What UFSD Put on the System <ug-remove-what>

#tab(caption: [What release 1.5.4 installed])[
  #table(columns: (1.6in, 1fr),
    [Item], [Name],
    [FMID], [#cmd("TUFS154")],
    [Load modules], [#cmd("UFSD"), #cmd("UFSDSSIR"), #cmd("UFSDCLNP"), #cmd("UFSFMT")],
    [Target library], [#cmd("UFSD.LINKLIB")],
    [Distribution library], [#cmd("UFSD.AUFSDLOD")],
    [Sample library], [#cmd("UFSD.SAMPLIB")],
  )
]

The data set names carry no version, so there is only one UFSD installation
on a system, whichever release put it there. Releases before 1.3.0 put the
version into the names (#cmd("UFSD.V1R2M2.LINKLIB") and so on). If you find
data sets of this kind, add the qualifier to every name below, and the FMID
is the one of that release.

The staging library #cmd("UFSD.UFSDLOAD") is not on the list, because the
accept job (#cmd("ufsd-1.5.4-accept.jcl")) scratches it in its last step. If
the accept job never ran (you installed, tried the product, and want it gone),
the library is still there, and the last step below scratches it with the
others.

*Earlier releases left their FMIDs behind.* Each upgrade deletes the release
before it (release 1.5.3 the three before it, release 1.5.4 the four before it)
and leaves its id in the inventory as a mark, in both zones:

#screen(```
TUFS153   TYPE            = FUNCTION
          DELBY           = TUFS154
```)

A system that went from 1.2.x through 1.3.0, 1.4.0, 1.5.0, 1.5.1, 1.5.2 and
1.5.3 to 1.5.4 carries one such mark for every release it has seen. Deleting the id of the current release and of its
predecessor clears only the newest of them. Both ways below therefore name
every id that UFSD has ever used (#cmd("TUFS110"), #cmd("TUFS120"),
#cmd("TUFS130"), #cmd("TUFS140"), #cmd("TUFS150"), #cmd("TUFS151"),
#cmd("TUFS152"), #cmd("TUFS153") and #cmd("TUFS154")), and you
need not know which releases the system has seen. The jobs are written for
releases up to 1.5.4. A later release adds its own id to every list in this chapter.

== Step 1: Stop the Server <ug-remove-stop>

#screen(```
P UFSD
```)

If common storage is still held afterwards, run #cmd("S UFSDCLNP") before you
go on (@ug-recover-clnp).

== Step 2: Delete the Release with the Dummy Function <ug-remove-dummy>

#idx("TUFSDEL")
#idx("dummy function")
SMP deletes a function when a later function names it in a #cmd("DELETE")
operand, and it removes the load modules of the deleted function from the
libraries on the way. The job below receives, applies and accepts such a
function. #cmd("TUFSDEL") has no elements. It deletes all UFSD ids up to 1.5.4
in one #cmd("DELETE") statement.

*#cmd("TUFSDEL") is not a release FMID.* No release of UFSD ships it, the
job brings it in by itself, and step 3 frees it again in the same flow. Do not
use it for anything else, and do not keep it on the system.

Three things in the job matter:

- The #cmd("APPLY") and the #cmd("ACCEPT") step each carry a
  #cmd("HMASMP.LINKLIB") and a #cmd("HMASMP.AUFSDLOD") statement. SMP deletes
  the modules from the libraries that these DD names point to. Without
  #cmd("HMASMP.AUFSDLOD"), the #cmd("ACCEPT") ends with return code 12 and the
  message #cmd("HMA2833 ** AUFSDLOD DDCARD MISSING"). Without
  #cmd("HMASMP.LINKLIB"), the #cmd("APPLY") still ends with return code 04 and
  prints the same #cmd("HMA2240") lines, but it deletes from the library that
  the procedure names itself (#cmd("SYS1.LINKLIB") on the systems measured),
  and #cmd("UFSD.LINKLIB") keeps its members. The member list of the last step
  is the only proof. The statements come after the #cmd("EXEC") statement and
  before #cmd("SMPCNTL"), as in the install job.
- The later steps run only on #cmd("COND=(4,LT,...)"). The #cmd("RECEIVE") ends
  with return code 04, because a function without elements raises
  #cmd("HMA3971"). With the usual #cmd("COND=(0,NE,...)") the job would stop
  right after the receive.
- The #cmd("++VER") statement is on two lines, and it has to stay so. SMP reads
  columns 1 to 72 of a card and nothing after them. With all nine ids on one
  line, the ids from the seventh on cross column 72, and nothing is removed:
  - The #cmd("RECEIVE") ends with return code 08 and these messages\: \
    #cmd("HMA2032 ** SYNTAX ERROR IN CONTROL STATEMENT AT COL 68") \
    #cmd("HMA3962 ** SYSMOD TUFSDEL HAS NO ++VER MODIFICATION CONTROL STATEMENT")
  - The #cmd("APPLY") step is then flushed.
  - The #cmd("ACCEPT") step runs all the same and ends with return code 12\: \
    #cmd("HMA4012 ** SYSMOD TUFSDEL SELECTED FOR ACCEPT NOT FOUND ON SMPPTS LIBRARY")
  A statement with six ids, as in the earlier releases of this chapter, fitted
  on the line. The messages were seen with the eight ids of release 1.5.3 on one
  line.

Submit this job:

#screen(```
//UFSDDEL  JOB (SYS),'UFSD DELETE',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//RECV    EXEC SMPREC
//SMPPTFIN DD  *
++FUNCTION(TUFSDEL) .
++VER(Z038) DELETE(TUFS110,TUFS120,TUFS130,TUFS140,TUFS150,
   TUFS151,TUFS152,TUFS153,TUFS154) .
/*
//SMPCNTL  DD  *
 RESETRC .
 RECEIVE SELECT(TUFSDEL) .
/*
//APPLY   EXEC SMPAPP,COND=(4,LT,RECV.HMASMP)
//HMASMP.LINKLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.AUFSDLOD DD  DISP=SHR,DSN=UFSD.AUFSDLOD
//SMPCNTL  DD  *
 APPLY S(TUFSDEL) DIS(WRITE) .
/*
//ACCEPT  EXEC SMPAPP,COND=(4,LT,APPLY.HMASMP)
//HMASMP.LINKLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.AUFSDLOD DD  DISP=SHR,DSN=UFSD.AUFSDLOD
//SMPCNTL  DD  *
 ACCEPT S(TUFSDEL) DIS(WRITE) .
/*
//MEMBERS EXEC PGM=IKJEFT01
//SYSTSPRT DD  SYSOUT=*
//SYSTSIN  DD  *
 LISTDS 'UFSD.LINKLIB' MEMBERS
 LISTDS 'UFSD.AUFSDLOD' MEMBERS
/*
//
```)

Read the three SMP steps one by one. The receive ends with return code 04:

#screen(raw(read("../ex/ug-remove/dummy-recv.txt")))

The apply deletes the four load modules from the target library. It also
ends with return code 04, because SMP does not find #cmd("TUFS154") in the
restore data set (#cmd("HMA2461")):

#screen(raw(read("../ex/ug-remove/dummy-apply.txt")))

The accept deletes the four copies from the distribution library and ends
with return code 00:

#screen(raw(read("../ex/ug-remove/dummy-accept.txt")))

*The result is in the last step, not in the return codes.* Both libraries
must list no member. Everything else is the proof that the job ran, not that
the work happened:

#screen(raw(read("../ex/ug-remove/members-empty.txt")))

If a step ends higher than 04, the following #cmd("APPLY") or #cmd("ACCEPT")
step does not run; the last step does, and shows what is still there. Read
the output of the failed step; do not repeat the job before you know what it
did.

*What has been measured.* The job was run on test systems with release 1.5.4\:
a fresh installation, before and after the accept job, and systems that went to
1.5.4 from 1.5.0 (before the accept job) and from 1.5.3 (after it) by the upgrade
of the installation guide. One exception to the empty libraries was seen, on a
system that had gone from 1.4.0 to 1.5.4 by the fallback and had not run the
accept job. There #cmd("UFSD.AUFSDLOD") still listed the four modules\: the
fallback had removed them from the inventory of SMP, so SMP did not delete them.
Step 5 scratches the library.
A system with more than one product in the same zones, and
a dummy function with a #cmd("++MAC") element instead of none have not been
measured. Whatever the system, the #cmd("LIST") in step 4 is
the proof.

== Step 3: Free the Ids <ug-remove-free>

#idx("UCLIN")
#idx("FMID", "removal")
The dummy function has not made the ids free. It has left #cmd("TUFSDEL")
itself in both zones, with the status #cmd("REC APP ACC"), and a mark
#cmd("DELBY = TUFSDEL") on every id it deleted that no release had deleted
before. This job removes the ten entries from the CDS (what is applied) and the ACDS (what is accepted). It
changes the two SMP data bases and no library:

#screen(```
//UFSDUCL  JOB (SYS),'UFSD UNINSTALL',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//UCLCDS  EXEC SMPAPP
//SMPCNTL  DD  *
 UCLIN CDS .
  DEL SYSMOD(TUFSDEL) .
  DEL SYSMOD(TUFS154) .
  DEL SYSMOD(TUFS153) .
  DEL SYSMOD(TUFS152) .
  DEL SYSMOD(TUFS151) .
  DEL SYSMOD(TUFS150) .
  DEL SYSMOD(TUFS140) .
  DEL SYSMOD(TUFS130) .
  DEL SYSMOD(TUFS120) .
  DEL SYSMOD(TUFS110) .
 ENDUCL .
/*
//UCLACDS EXEC SMPAPP
//SMPCNTL  DD  *
 UCLIN ACDS .
  DEL SYSMOD(TUFSDEL) .
  DEL SYSMOD(TUFS154) .
  DEL SYSMOD(TUFS153) .
  DEL SYSMOD(TUFS152) .
  DEL SYSMOD(TUFS151) .
  DEL SYSMOD(TUFS150) .
  DEL SYSMOD(TUFS140) .
  DEL SYSMOD(TUFS130) .
  DEL SYSMOD(TUFS120) .
  DEL SYSMOD(TUFS110) .
 ENDUCL .
/*
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 RESETRC .
 LIST CDS  SYSMOD(TUFSDEL) .
 LIST ACDS SYSMOD(TUFSDEL) .
 LIST CDS  SYSMOD(TUFS154) .
 LIST CDS  SYSMOD(TUFS153) .
 LIST ACDS SYSMOD(TUFS154) .
 LIST ACDS SYSMOD(TUFS153) .
 LIST CDS  SYSMOD(TUFS152) .
 LIST ACDS SYSMOD(TUFS152) .
 LIST CDS  SYSMOD(TUFS151) .
 LIST ACDS SYSMOD(TUFS151) .
 LIST CDS  SYSMOD(TUFS150) .
 LIST ACDS SYSMOD(TUFS150) .
 LIST CDS  SYSMOD(TUFS140) .
 LIST ACDS SYSMOD(TUFS140) .
 LIST CDS  SYSMOD(TUFS130) .
 LIST ACDS SYSMOD(TUFS130) .
 LIST CDS  SYSMOD(TUFS120) .
 LIST ACDS SYSMOD(TUFS120) .
 LIST CDS  SYSMOD(TUFS110) .
 LIST ACDS SYSMOD(TUFS110) .
/*
//
```)

Every #cmd("DEL") finds its entry, because the dummy function left a mark for
every id it named, also for those that the system never had. Both #cmd("UCLIN")
steps end with return code 00, and each #cmd("DEL") reports
#cmd("HMA2550 UPDATE COMPLETE"). This is the output of the step
#cmd("UCLCDS"):

#screen(raw(read("../ex/ug-remove/uclcds-free.txt")))

The step #cmd("UCLACDS") gives the same. Any other message is not expected.

== Step 4: Read the LIST <ug-remove-list>

The last step of the job is the result. For every id, in both zones, it must
answer that the entry was not found. These are the first two of the twenty
statements, as the step printed them:

#screen(raw(read("../ex/ug-remove/list-gone.txt")))

and the step must end with the highest return code 04. Return code 04 together
with this answer means that the FMID is free, and #cmd("TUFSDEL") with it.
Both zones count: an id gone from one and still in the other is not free.

*Read the stanzas, not the return code of the step.* A mark that is still
there answers with return code 00, so it does not raise the return code of
the step above the 04 that you expect. The job has twenty #cmd("LIST")
statements, and all twenty must show the id as not found. A stanza that names
#cmd("TYPE = FUNCTION") is an entry that is still there, whether it shows the
status #cmd("REC APP ACC") or only a #cmd("DELBY") of its successor. This is
what the statements #cmd("LIST CDS SYSMOD(TUFS154)") and
#cmd("LIST CDS SYSMOD(TUFSDEL)") print after step 2, before step 3 has run:

#screen(raw(read("../ex/ug-remove/list-present.txt")))

== Step 5: Scratch the Libraries <ug-remove-scratch>

After step 2 the two libraries are empty, but they still exist. The allocation
job of the installation allocates them only when the step #cmd("CHECK") finds
neither. With either of them present, the job ends at #cmd("CHECK") with RC 8
and the step #cmd("ALLOC") does not run. Delete them in a job of your own:

#screen(```
  DELETE UFSD.LINKLIB  NONVSAM SCRATCH PURGE
  DELETE UFSD.AUFSDLOD NONVSAM SCRATCH PURGE
```)

*If the accept job never ran,* the staging library #cmd("UFSD.UFSDLOAD") is
still on the system (the accept job scratches it in its last step). Add a third
statement for it:

#screen(```
  DELETE UFSD.UFSDLOAD NONVSAM SCRATCH PURGE
```)

Leave that line out when the accept job did run: #cmd("IDCAMS") ends with return
code 8 on a data set that is not there. Whether the library exists, you see in
ISPF 3.4 or in the job log of the accept job.

Do this only when you remove UFSD for good. After an upgrade, these are the
data sets that the next release installs into; leave them. #cmd("UFSD.SAMPLIB")
may stay. The install job scratches it itself the next time, as it does the
staging library.

== The Fallback: UCLIN Alone <ug-remove-uclin>

#idx("UCLIN")
Use this way when the dummy function cannot be used, and in the upgrade routes
of @ug-install-upgrade, where the libraries must stay. After step 1, submit
this job instead of steps 2 and 3. It changes the two SMP data bases and no
library:

#screen(```
//UFSDUCL  JOB (SYS),'UFSD UNINSTALL',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//UCLCDS  EXEC SMPAPP
//SMPCNTL  DD  *
 UCLIN CDS .
  DEL SYSMOD(TUFS154) MOD(UFSD) .
  DEL SYSMOD(TUFS153) MOD(UFSD) .
  DEL SYSMOD(TUFS154) MOD(UFSDSSIR) .
  DEL SYSMOD(TUFS153) MOD(UFSDSSIR) .
  DEL SYSMOD(TUFS154) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS153) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS154) MOD(UFSFMT) .
  DEL SYSMOD(TUFS153) MOD(UFSFMT) .
  DEL MOD(UFSD) .
  DEL MOD(UFSDSSIR) .
  DEL MOD(UFSDCLNP) .
  DEL MOD(UFSFMT) .
  DEL LMOD(UFSD) .
  DEL LMOD(UFSDSSIR) .
  DEL LMOD(UFSDCLNP) .
  DEL LMOD(UFSFMT) .
  DEL SYSMOD(TUFS154) .
  DEL SYSMOD(TUFS153) .
  DEL SYSMOD(TUFS152) .
  DEL SYSMOD(TUFS151) .
  DEL SYSMOD(TUFS150) .
  DEL SYSMOD(TUFS140) .
  DEL SYSMOD(TUFS130) .
  DEL SYSMOD(TUFS120) .
  DEL SYSMOD(TUFS110) .
 ENDUCL .
/*
//UCLACDS EXEC SMPAPP
//SMPCNTL  DD  *
 UCLIN ACDS .
  DEL SYSMOD(TUFS154) MOD(UFSD) .
  DEL SYSMOD(TUFS153) MOD(UFSD) .
  DEL SYSMOD(TUFS154) MOD(UFSDSSIR) .
  DEL SYSMOD(TUFS153) MOD(UFSDSSIR) .
  DEL SYSMOD(TUFS154) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS153) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS154) MOD(UFSFMT) .
  DEL SYSMOD(TUFS153) MOD(UFSFMT) .
  DEL MOD(UFSD) .
  DEL MOD(UFSDSSIR) .
  DEL MOD(UFSDCLNP) .
  DEL MOD(UFSFMT) .
  DEL SYSMOD(TUFS154) .
  DEL SYSMOD(TUFS153) .
  DEL SYSMOD(TUFS152) .
  DEL SYSMOD(TUFS151) .
  DEL SYSMOD(TUFS150) .
  DEL SYSMOD(TUFS140) .
  DEL SYSMOD(TUFS130) .
  DEL SYSMOD(TUFS120) .
  DEL SYSMOD(TUFS110) .
 ENDUCL .
/*
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 RESETRC .
 LIST CDS  SYSMOD(TUFS154) .
 LIST CDS  SYSMOD(TUFS153) .
 LIST ACDS SYSMOD(TUFS154) .
 LIST ACDS SYSMOD(TUFS153) .
 LIST CDS  SYSMOD(TUFS152) .
 LIST ACDS SYSMOD(TUFS152) .
 LIST CDS  SYSMOD(TUFS151) .
 LIST ACDS SYSMOD(TUFS151) .
 LIST CDS  SYSMOD(TUFS150) .
 LIST ACDS SYSMOD(TUFS150) .
 LIST CDS  SYSMOD(TUFS140) .
 LIST ACDS SYSMOD(TUFS140) .
 LIST CDS  SYSMOD(TUFS130) .
 LIST ACDS SYSMOD(TUFS130) .
 LIST CDS  SYSMOD(TUFS120) .
 LIST ACDS SYSMOD(TUFS120) .
 LIST CDS  SYSMOD(TUFS110) .
 LIST ACDS SYSMOD(TUFS110) .
/*
//
```)

Every #cmd("DEL") that finds its entry reports #cmd("HMA2550 UPDATE COMPLETE").
An id that was never in the zone is reported as #cmd("HMA2532") and
#cmd("HMA2560"). A module that the entry of an id does not own is reported as
#cmd("HMA3572") and #cmd("HMA2560"): the entry of an earlier release is only a
mark and owns none. The step then ends with return code 08. That is expected
for the ids your system never had, and for the marks; the statements after it
are still processed. It
is no sign that a line did what you wanted, and a step that ends with return
code 08 can also hide a statement that failed for another reason. Read every
message, and take the #cmd("LIST") of step 4 as the only proof. This is the
output of the step #cmd("UCLCDS") on a system that went from 1.4.0 to 1.5.0 and
to 1.5.4, so that #cmd("TUFS120") and #cmd("TUFS110") were never in its zone and
#cmd("TUFS153") is a mark only:

#screen(raw(read("../ex/ug-remove/uclcds.txt")))

The step #cmd("UCLACDS") gives the same, without the #cmd("LMOD") statements.
Any other message is not expected.

#cmd("HMA2293 ** CONTROL STATEMENT IGNORED DUE TO PREVIOUS ERROR") is why the
two zones have a step each. After a step has ended with return code 08, SMP
does nothing with the next #cmd("UCLIN") of the same step and says so with
that message. With both blocks in one step, the ids that the system never had
would leave the ACDS untouched.

Then read the #cmd("LIST") as in step 4, here eighteen statements without
#cmd("TUFSDEL"), and, if you remove UFSD for good, scratch the libraries as in
step 5. #cmd("UCLIN") changes only the inventory: until you scratch them, the
load modules are still in the target library, and the copies that SMP accepted
are in the distribution library.

== What Is Not Removed <ug-remove-left>

SMP never owned these, so you have to take care of them:

- the procedures and the member of the configuration that you copied into the
  procedure library and the parameter library of the system;
- the entry for #cmd("UFSD.LINKLIB") in the APF list, if you made one;
- *your file systems.* The data sets that #cmd("ROOT") and #cmd("MOUNT") name in
  the member hold your files. None of the steps above touches them.

== Why RESTORE and REJECT Do Not Work <ug-remove-why>

The install job ends after the #cmd("APPLY"), and the #cmd("ACCEPT") is the
step of the accept job (@ug-install-accept). So the answer depends on which of
the two jobs has run. Releases up to 1.5.2 accepted in the install job, and with
them neither way back was open at all.

*After the accept job* neither way back is open. #cmd("RESTORE") refuses a
SYSMOD that has been accepted. On a first install, in the order install job,
accept job, #cmd("RESTORE"), the messages are:

#screen(raw(read("../ex/ug-remove/restore-reject.txt")))

#cmd("HMA2452") is the #cmd("RESTORE") (return code 12). The #cmd("REJECT"),
submitted as a job of its own, fails for a reason that looks unrelated:
#cmd("HMA2462") says that the SYSMOD is not on the #cmd("SMPPTS") data set,
although the job received it from there. (In the same job as the
#cmd("RESTORE"), the #cmd("REJECT") is not executed: SMP answers
#cmd("HMA2293 ** CONTROL STATEMENT IGNORED DUE TO PREVIOUS ERROR").) The
#cmd("RESTORE") gives the other message, #cmd("HMA2452 ... DELETES SYSMODS"), as
soon as the function was restored once before, and after an upgrade (see below).

The cause of the #cmd("HMA2462"), on the system where this was measured, is the
option #cmd("PURGE=YES") in the system entry of the #cmd("SMPPTS"). With it, SMP
deletes a SYSMOD from the PTS as soon as it has accepted it. The entry shows
with #cmd("LIST PTS ."):

#screen(raw(read("../ex/ug-remove/pts-system.txt")))

*Before the accept job*, after the install job alone, the function is applied
and not accepted. What #cmd("RESTORE") does then depends on what the function
replaced:

- *First install.* #cmd("RESTORE") worked in the test. It deletes the four load
  modules from #cmd("UFSD.LINKLIB") and takes the function out of the target
  zone, and ends with RC 0:

  #screen(raw(read("../ex/ug-remove/restore-early.txt")))

  It also takes the function out of the #cmd("SMPPTS"): the install job could
  receive it again and ended with #cmd("COND CODE 0000"). The accept job does
  not run after a #cmd("RESTORE"): its #cmd("GUARD") step ends with RC 4,
  because the function is no longer in the target zone, and the step
  #cmd("NOTAPPL") ends with RC 8. When the function was restored once, applied
  again and accepted, a second #cmd("RESTORE") was refused with
  #cmd("HMA2452 ... DELETES SYSMODS") instead of #cmd("HAS BEEN ACCEPTED"). The
  cause was not investigated. Do not count on #cmd("RESTORE") more than once.
- *Upgrade.* #cmd("RESTORE") is refused, because the function deletes the
  entries of its predecessors:

  #screen(raw(read("../ex/ug-remove/restore-upgrade.txt")))

  #cmd("REJECT") is no way back either: on an applied function it printed
  #cmd("HMA4081 ... NOT APPLIED OR NOT ACCEPTED") and ended with RC 4. It took
  the function out of the #cmd("SMPPTS") and left the entry in the target zone
  with the status #cmd("REC APP"). The accept job then ended with RC 12
  (#cmd("HMA4012 ** SYSMOD TUFS154 SELECTED FOR ACCEPT NOT FOUND ON SMPPTS LIBRARY")),
  and a new install job
  received the function again and ended with #cmd("COND CODE 0000"). Do not use
  #cmd("REJECT") to go back.

So the one case that the separate accept step opens is the first install that
you want to take back before you accept it, and even that worked only once in the
test. Everything else ends in the dummy function #cmd("TUFSDEL") and the
#cmd("UCLIN") of this chapter. They work in both states, applied and accepted.
Before the accept job the distribution library is still empty (first install),
and the #cmd("ACCEPT") of #cmd("TUFSDEL") has nothing to delete there and ends
with RC 0. The #cmd("APPLY") ends with RC 0, too, not with 4. The staging library
stays, which is why the last step has a statement for it.

Two things have not been measured: a system with #cmd("PURGE=NO"), and a
#cmd("REJECT") after the #cmd("ACCEPT") there. No #cmd("UCLIN") statement was
found that changes the system entry, so this book does not change it. It
removes the FMID in ways that do not need the PTS.

*What this was measured with.* The statements about the two states, the dummy
function and the screens of this chapter were measured on TK5 test containers
(HMASMP LVL 04.48) with a package of 1.5.4 built from the sources of the release
with the toolchain that the release workflow pins (mbt 3.0.1, cc370 1.6.3,
libc370 2.25.1\; FMID #cmd("TUFS154"),
#cmd("DELETE(TUFS153,TUFS152,TUFS151,TUFS150)")). The package that the tagged
release builds was not measured.

The accept is worth its price: it fills the distribution library, which is the
base that a later #cmd("RESTORE") of a PTF returns to, and without it the
#cmd("RESTORE") would delete the module instead of reverting it. You take that
step yourself, with the accept job, after you have tried the product.
