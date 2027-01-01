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

#note[If you installed a development build, and its FMID is not one of the ids
in @ug-remove-what (a build of the source tree that was 1.6.0-dev carries
#cmd("TUFS160")), none of the jobs below names it. Go to @ug-remove-dev
first.]

== What UFSD Put on the System <ug-remove-what>

#tab(caption: [What release 2.1.0 installed])[
  #table(columns: (1.6in, 1fr),
    [Item], [Name],
    [FMID], [#cmd("TUFS210")],
    [Load modules], [#cmd("UFSD"), #cmd("UFSDSVC"), #cmd("UFSDCLNP"), #cmd("UFSFMT"),
      #cmd("UFSFSCK"), #cmd("UFSMIGR")],
    [Target library], [#cmd("UFSD.LINKLIB")],
    [DD name SMP knows the target library by], [#cmd("UFSLINK") (releases 1.x:
      #cmd("LINKLIB"))],
    [Distribution library], [#cmd("UFSD.AUFSDLOD")],
    [Sample library], [#cmd("UFSD.SAMPLIB")],
  )
]

#idx("TUFS200")
#idx("TUFS2R1")
#idx("TUFS2R2")
Release 2.0.0 (#cmd("TUFS200")) and the two release candidates of 2.0.0,
#cmd("TUFS2R1") (2.0.0-rc1) and #cmd("TUFS2R2") (2.0.0-rc2), install through
#cmd("UFSLINK") as well. The install of 2.1.0 over any of them deletes its FMID.
The jobs below name all of these ids, so they also remove a system that has one
of them.

The data set names carry no version, so there is only one UFSD installation
on a system, whichever release put it there. Releases before 1.3.0 put the
version into the names (#cmd("UFSD.V1R2M2.LINKLIB") and so on). If you find
data sets of this kind, add the qualifier to every name below, and the FMID
is the one of that release (#cmd("TUFS120") for 1.2.x).

The staging library #cmd("UFSD.UFSDLOAD") is not on the list, because the
accept job (#cmd("ufsd-2.1.0-accept.jcl")) scratches it in its last step. If
the accept job never ran (you installed, tried the product, and want it gone),
the library is still there, and the last step below scratches it with the
others.

*Earlier releases left their FMIDs behind.* Each upgrade deletes the release
before it and leaves its id in the inventory as a mark, in both zones:

#screen(raw(read("../ex/ug-remove/mark-200.txt")))

Release 2.1.0 leaves such a mark for every id of its #cmd("DELETE") list
(#cmd("TUFS200"), #cmd("TUFS150") to #cmd("TUFS154"), and #cmd("TUFS2R1") and
#cmd("TUFS2R2") of the release candidates), also on a system that never had
them. A system that went from 1.2.x through 1.3.0, 1.4.0, 1.5.0, 1.5.1, 1.5.2,
1.5.3, 1.5.4 and 2.0.0 to 2.1.0 carries one mark for every step. Deleting the id
of the current release and of its predecessor clears only the newest of them.
Both ways below therefore name every id that UFSD has ever used
(#cmd("TUFS110"), #cmd("TUFS120"), #cmd("TUFS130"), #cmd("TUFS140"),
#cmd("TUFS150"), #cmd("TUFS151"), #cmd("TUFS152"), #cmd("TUFS153"),
#cmd("TUFS154"), #cmd("TUFS2R1"), #cmd("TUFS2R2"), #cmd("TUFS200") and
#cmd("TUFS210")), and you need not know which releases the system has seen. The
jobs are written for releases up to 2.1.0. If a later release adds an id, it is
added to every list in this chapter.

== Step 1: Stop the Server <ug-remove-stop>

#screen(```
P UFSD
```)

The stop gives the SVC number back (#cmd("UFSD169I")) and frees the common
storage. If it says #cmd("UFSD097E"), #cmd("UFSD098W") or #cmd("UFSD170W"),
it has kept the storage. In that case,
or if the server ended in another way and common storage is still held,
run #cmd("S UFSDCLNP") before you go on (@ug-recover-clnp). It gives back an
SVC number that the dead server still held.

== Step 2: Delete the Release with the Dummy Function <ug-remove-dummy>

#idx("TUFSDEL")
#idx("dummy function")
SMP deletes a function when a later function names it in a #cmd("DELETE")
operand, and it removes the load modules of the deleted function from the
libraries on the way. The job below receives, applies and accepts such a
function. #cmd("TUFSDEL") has no elements. It deletes all UFSD ids up to 2.1.0
in one #cmd("DELETE") statement.

*#cmd("TUFSDEL") is not a release FMID.* No release of UFSD ships it, the
job brings it in by itself, and step 3 frees it again in the same flow. Do not
use it for anything else, and do not keep it on the system.

Three things in the job matter:

- The #cmd("APPLY") and the #cmd("ACCEPT") step each carry a
  #cmd("HMASMP.LINKLIB"), a #cmd("HMASMP.UFSLINK") and a
  #cmd("HMASMP.AUFSDLOD") statement. SMP deletes a module through the DD name
  that it recorded when it installed it: #cmd("UFSLINK") for the releases from
  2.0.0 on and for the release candidates, #cmd("LINKLIB") for every release
  before them
  (@ug-install-ddname). Submit the
  job with all three\; a statement that the installed release does not use does
  no harm. The statements come after the #cmd("EXEC") statement and before
  #cmd("SMPCNTL"), in this order, as in the install job:
  #cmd("HMASMP.LINKLIB") overrides a statement of the SMP procedure and has to
  stand first. What happens without one of them:
  - #cmd("HMASMP.LINKLIB"), on a release 1.x: the #cmd("APPLY") still ends with
    return code 04 and prints the same #cmd("HMA2240") lines, but it deletes
    from the library that the procedure names itself (#cmd("SYS1.LINKLIB") on
    the systems measured), and #cmd("UFSD.LINKLIB") keeps its members. The
    member list of the last step is the only proof. (Measured with release
    1.5.2\; the behaviour is SMP's.)
  - #cmd("HMASMP.UFSLINK"), on a release from 2.0.0 on: the #cmd("APPLY") ends with return
    code 12 and #cmd("HMA2833 ** UFSLINK DDCARD MISSING"), and no load module is
    deleted. Do not just correct the job and submit it again
    (@ug-remove-2833).
  - #cmd("HMASMP.AUFSDLOD"): the #cmd("ACCEPT") ends with return code 12 and
    #cmd("HMA2833 ** AUFSDLOD DDCARD MISSING").
- The later steps run only on #cmd("COND=(4,LT,...)"). The #cmd("RECEIVE") ends
  with return code 04, because a function without elements raises
  #cmd("HMA3971"). With the usual #cmd("COND=(0,NE,...)") the job would stop
  right after the receive. The #cmd("ACCEPT") names the #cmd("RECEIVE") as well
  as the #cmd("APPLY"): when the #cmd("RECEIVE") fails, the #cmd("APPLY") is not
  run, and a condition on a step that was not run holds nothing back.
- The #cmd("++VER") statement is on two lines, and it has to stay so. SMP reads
  columns 1 to 72 of a card and nothing after them. With all ids on one line the
  card is far longer: measured with twelve ids, 117 characters, the #cmd("RECEIVE") ends with return
  code 08 and the messages #cmd("HMA2032 ** SYNTAX ERROR IN CONTROL STATEMENT AT COL 68") and #cmd("HMA3962 ** SYSMOD TUFSDEL HAS NO ++VER MODIFICATION CONTROL STATEMENT"). The #cmd("APPLY") and the #cmd("ACCEPT") step are then not run, and nothing is
  removed. The first line of the job below is 59 characters long, the second 69.

Submit this job:

#screen(```
//UFSDDEL  JOB (SYS),'UFSD DELETE',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//RECV    EXEC SMPREC
//SMPPTFIN DD  *
++FUNCTION(TUFSDEL) .
++VER(Z038) DELETE(TUFS110,TUFS120,TUFS130,TUFS140,TUFS150,
   TUFS151,TUFS152,TUFS153,TUFS154,TUFS2R1,TUFS2R2,TUFS200,TUFS210) .
/*
//SMPCNTL  DD  *
 RESETRC .
 RECEIVE SELECT(TUFSDEL) .
/*
//APPLY   EXEC SMPAPP,COND=(4,LT,RECV.HMASMP)
//HMASMP.LINKLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.UFSLINK  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.AUFSDLOD DD  DISP=SHR,DSN=UFSD.AUFSDLOD
//SMPCNTL  DD  *
 APPLY S(TUFSDEL) DIS(WRITE) .
/*
//ACCEPT  EXEC SMPAPP,COND=((4,LT,RECV.HMASMP),(4,LT,APPLY.HMASMP))
//HMASMP.LINKLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.UFSLINK  DD  DISP=SHR,DSN=UFSD.LINKLIB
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

The apply deletes the six load modules from the target library. After the
accept job it also ends with return code 04, because SMP does not find
#cmd("TUFS210") in the restore data set (#cmd("HMA2461")). On a system with
release 2.0.0 or a release candidate the line names the id of that release,
#cmd("TUFS200"), #cmd("TUFS2R1") or #cmd("TUFS2R2"):

#screen(raw(read("../ex/ug-remove/dummy-apply.txt")))

On a system with a release 1.x the same messages name #cmd("LINKLIB"), and the
modules are those of that release.

The accept deletes the six copies from the distribution library and ends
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

*One member can be left over.* On a system that was moved to 2.0.0 or later by
the UCLIN fallback (@ug-remove-uclin), from 1.4.0 or older, the member
#cmd("UFSDSSIR") of the old release is still in both libraries after this step.
The fallback took it out of the inventory of SMP without touching the libraries,
and no release from 2.0.0 on has a module of that name that SMP could replace.
Nothing in these releases loads it. The last step then lists it:

#screen(raw(read("../ex/ug-remove/members-ssir.txt")))

The last step of the chapter scratches both libraries and the member with them.
If the libraries stay (@ug-remove-dev), so does the member.

*What has been measured.* With release 2.1.0, this job and the job of step 3
were run on a TK5 test system after a first install that was accepted: both
libraries listed no member and the #cmd("LIST") found none of the ids. The
screens of the steps 2 to 4 are from that run, apart from the one with the
member #cmd("UFSDSSIR"), which is from release 2.0.0. On an install of 2.1.0 that was
not accepted, the job without the #cmd("HMASMP.UFSLINK") statement
(@ug-remove-2833), the fallback and the two #cmd("REJECT") jobs
(@ug-remove-uclin) were run as well. The package was built from the source of the
release.

An earlier form of the job, without #cmd("TUFS210"), was run on TK5 test systems
with a package of
release 2.0.0 built from the source of the release: with a fresh installation of
release 2.0.0, with the release candidate 2.0.0-rc1
alone, on a system that went from 1.5.3 over 2.0.0-rc1 to 2.0.0, with release
1.4.0 alone, and on a system that was moved from 1.4.0 by the fallback (the
leftover member above). Both libraries listed no member afterwards, apart from
that one. With #cmd("TUFS154") in the list, the job was run again on TK5 test
systems,
after a first install and an upgrade from 2.0.0-rc1, both accepted, and after an
upgrade from 1.5.4 before the accept job. An earlier form of the job, without
#cmd("TUFS2R1"), was also run after
the upgrades from 1.5.0, 1.5.1, 1.5.2 and 1.5.3 to 2.0.0, with release 1.5.3
alone, and with release 2.0.0 installed and not accepted. In the state before
the accept job the #cmd("APPLY") ends with return code 00 and prints no
#cmd("HMA2461") line. A system with more than one product in the same zones, and
a dummy function with a #cmd("++MAC") element instead of none have not been
measured. With #cmd("TUFS2R2") in the lists, the jobs of steps 2 and 3 were run
on a TK5 test system on which 2.0.0-rc2 had been installed over 2.0.0-rc1 and
accepted: both libraries listed no member and the #cmd("LIST") found none of the
ids. The fallback (@ug-remove-uclin) was run on MVS/CE with 2.0.0-rc2 installed
over 1.5.4 and accepted: its #cmd("LIST") found none of the ids either, and
again on TK5 with 1.4.0 and a plain install of 2.0.0 (the output shown there).
Whatever the system, the #cmd("LIST") in step 4 is the proof.

=== If the APPLY Ends With HMA2833 <ug-remove-2833>

#idx("HMA2833")
#idx("UFSLINK", "missing statement")
A job without the #cmd("HMASMP.UFSLINK") statement, such as one that was written
for a release 1.x, ends like this on release 2.1.0:

#screen(raw(read("../ex/ug-remove/dummy-nocard.txt")))

The return code of the #cmd("APPLY") is 12 and the #cmd("ACCEPT") does not run.
No load module was deleted, but the module entries of UFSD are gone from the
target zone: #cmd("LIST CDS MOD(UFSD)") no longer finds the module. Submitting
a corrected job again does not help. Its #cmd("RECEIVE") ends with return code
08 (#cmd("HMA3862 ** SYSMOD TUFSDEL ALREADY RECEIVED")). After a #cmd("REJECT")
of #cmd("TUFSDEL") the job runs, but its #cmd("APPLY") ends with return code 04
and deletes nothing from #cmd("UFSD.LINKLIB"), while its #cmd("ACCEPT") empties
#cmd("UFSD.AUFSDLOD"). Leave the dummy function and take the other way:

+ Take #cmd("TUFSDEL") out of the #cmd("SMPPTS"):

#screen(```
//UFSDREJ  JOB (SYS),'UFSD REJECT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//REJECT  EXEC SMPAPP
//SMPCNTL  DD  *
 REJECT S(TUFSDEL) .
/*
//
```)

2. Submit the job of the fallback (@ug-remove-uclin). It ends with return code
  08, because the module entries that the failed #cmd("APPLY") removed are
  reported as not existing. Its #cmd("LIST") is the result: every id must be
  not found.
3. Scratch the libraries (@ug-remove-scratch). The load modules go with them.

== Step 3: Free the Ids <ug-remove-free>

#idx("UCLIN")
#idx("FMID", "removal")
The dummy function has not made the ids free. It has left #cmd("TUFSDEL")
itself in both zones, with the status #cmd("REC APP ACC"), and a mark
#cmd("DELBY = TUFSDEL") on every id it deleted that no release had deleted
before. This job removes the fourteen
entries from the CDS (what is applied) and the ACDS (what is accepted). It
changes the two SMP data bases and no library:

#screen(```
//UFSDUCL  JOB (SYS),'UFSD UNINSTALL',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//UCLCDS  EXEC SMPAPP
//SMPCNTL  DD  *
 UCLIN CDS .
  DEL SYSMOD(TUFSDEL) .
  DEL SYSMOD(TUFS210) .
  DEL SYSMOD(TUFS200) .
  DEL SYSMOD(TUFS2R2) .
  DEL SYSMOD(TUFS2R1) .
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
  DEL SYSMOD(TUFS210) .
  DEL SYSMOD(TUFS200) .
  DEL SYSMOD(TUFS2R2) .
  DEL SYSMOD(TUFS2R1) .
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
 LIST CDS  SYSMOD(TUFS210) .
 LIST ACDS SYSMOD(TUFS210) .
 LIST CDS  SYSMOD(TUFS200) .
 LIST ACDS SYSMOD(TUFS200) .
 LIST CDS  SYSMOD(TUFS2R2) .
 LIST ACDS SYSMOD(TUFS2R2) .
 LIST CDS  SYSMOD(TUFS2R1) .
 LIST ACDS SYSMOD(TUFS2R1) .
 LIST CDS  SYSMOD(TUFS154) .
 LIST ACDS SYSMOD(TUFS154) .
 LIST CDS  SYSMOD(TUFS153) .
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
answer that the entry was not found. These are the first two of the twenty-eight
statements, as the step printed them:

#screen(raw(read("../ex/ug-remove/list-gone.txt")))

and the step must end with the highest return code 04. Return code 04 together
with this answer means that the FMID is free, and #cmd("TUFSDEL") with it.
Both zones count: an id gone from one and still in the other is not free. The
allocation job and the install job of the release run again after step 5, with
return code 00 in every step (measured after the removal of a fresh
installation).

*Read the stanzas, not the return code of the step.* A mark that is still
there answers with return code 00, so it does not raise the return code of
the step above the 04 that you expect. The job has twenty-eight #cmd("LIST")
statements, and all twenty-eight must show the id as not found. A stanza that
names
#cmd("TYPE = FUNCTION") is an entry that is still there, whether it shows the
status #cmd("REC APP ACC") or only a #cmd("DELBY") of its successor. This is
what the statements #cmd("LIST CDS SYSMOD(TUFS210)") and
#cmd("LIST CDS SYSMOD(TUFSDEL)") print after step 2, before step 3 has run:

#screen(raw(read("../ex/ug-remove/list-present.txt")))

== Step 5: Scratch the Libraries <ug-remove-scratch>

After step 2 the two libraries are empty, but they still exist. The allocation
job of the installation looks for both in the catalog first and allocates
nothing when one of them exists (@ug-install-alloc). Delete them in a job of
your own:

#screen(```
  DELETE UFSD.LINKLIB  NONVSAM SCRATCH PURGE
  DELETE UFSD.AUFSDLOD NONVSAM SCRATCH PURGE
```)

The server must be stopped (step 1). A library that a running UFSD has in its
#cmd("STEPLIB") is allocated to that job, and the #cmd("DELETE") of it ends with
return code 8:

#screen(```
IKJ56225I DATA SET UFSD.LINKLIB ALREADY IN USE, TRY LATER
IDC0551I **ENTRY UFSD.LINKLIB NOT DELETED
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
  DEL SYSMOD(TUFS210) MOD(UFSD) .
  DEL SYSMOD(TUFS210) MOD(UFSDSVC) .
  DEL SYSMOD(TUFS210) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS210) MOD(UFSFMT) .
  DEL SYSMOD(TUFS210) MOD(UFSFSCK) .
  DEL SYSMOD(TUFS210) MOD(UFSMIGR) .
  DEL SYSMOD(TUFS200) MOD(UFSD) .
  DEL SYSMOD(TUFS200) MOD(UFSDSVC) .
  DEL SYSMOD(TUFS200) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS200) MOD(UFSFMT) .
  DEL SYSMOD(TUFS200) MOD(UFSFSCK) .
  DEL SYSMOD(TUFS200) MOD(UFSMIGR) .
  DEL MOD(UFSD) .
  DEL MOD(UFSDSVC) .
  DEL MOD(UFSDCLNP) .
  DEL MOD(UFSFMT) .
  DEL MOD(UFSFSCK) .
  DEL MOD(UFSMIGR) .
  DEL MOD(UFSDSSIR) .
  DEL LMOD(UFSD) .
  DEL LMOD(UFSDSVC) .
  DEL LMOD(UFSDCLNP) .
  DEL LMOD(UFSFMT) .
  DEL LMOD(UFSFSCK) .
  DEL LMOD(UFSMIGR) .
  DEL LMOD(UFSDSSIR) .
  DEL SYSMOD(TUFS210) .
  DEL SYSMOD(TUFS200) .
  DEL SYSMOD(TUFS2R2) .
  DEL SYSMOD(TUFS2R1) .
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
  DEL SYSMOD(TUFS210) MOD(UFSD) .
  DEL SYSMOD(TUFS210) MOD(UFSDSVC) .
  DEL SYSMOD(TUFS210) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS210) MOD(UFSFMT) .
  DEL SYSMOD(TUFS210) MOD(UFSFSCK) .
  DEL SYSMOD(TUFS210) MOD(UFSMIGR) .
  DEL SYSMOD(TUFS200) MOD(UFSD) .
  DEL SYSMOD(TUFS200) MOD(UFSDSVC) .
  DEL SYSMOD(TUFS200) MOD(UFSDCLNP) .
  DEL SYSMOD(TUFS200) MOD(UFSFMT) .
  DEL SYSMOD(TUFS200) MOD(UFSFSCK) .
  DEL SYSMOD(TUFS200) MOD(UFSMIGR) .
  DEL MOD(UFSD) .
  DEL MOD(UFSDSVC) .
  DEL MOD(UFSDCLNP) .
  DEL MOD(UFSFMT) .
  DEL MOD(UFSFSCK) .
  DEL MOD(UFSMIGR) .
  DEL MOD(UFSDSSIR) .
  DEL SYSMOD(TUFS210) .
  DEL SYSMOD(TUFS200) .
  DEL SYSMOD(TUFS2R2) .
  DEL SYSMOD(TUFS2R1) .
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
 LIST CDS  SYSMOD(TUFS210) .
 LIST ACDS SYSMOD(TUFS210) .
 LIST CDS  SYSMOD(TUFS200) .
 LIST ACDS SYSMOD(TUFS200) .
 LIST CDS  SYSMOD(TUFS2R2) .
 LIST ACDS SYSMOD(TUFS2R2) .
 LIST CDS  SYSMOD(TUFS2R1) .
 LIST ACDS SYSMOD(TUFS2R1) .
 LIST CDS  SYSMOD(TUFS154) .
 LIST ACDS SYSMOD(TUFS154) .
 LIST CDS  SYSMOD(TUFS153) .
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
#cmd("HMA2560"), and the step ends with return code 08. That is expected for
the ids your system never had; the statements after it are still processed. It
is no sign that a line did what you wanted, and a step that ends with return
code 08 can also hide a statement that failed for another reason. Read every
message, and take the #cmd("LIST") of step 4 as the only proof. The statements
for #cmd("UFSDSSIR") are there for a system that comes from 1.5.4 or older;
no release from 2.0.0 on has such a module.

The #cmd("DEL SYSMOD(...) MOD(...)") statements name both #cmd("TUFS210") and
#cmd("TUFS200"), because either release may own the modules. The set for the one
that does not reports #cmd("HMA2532") or #cmd("HMA3572")
(#cmd("MOD ... TO BE DELETED FROM ENTRY DOES NOT EXIST")), each followed by
#cmd("HMA2560"). That is expected.

The screen below was taken with release 2.0.0 and the fallback job of that
release, without the statements for #cmd("TUFS210"). It is the output of the step
#cmd("UCLCDS") on a system that had 1.4.0 installed and on which the plain
install job of 2.0.0 had run once (the wall that @ug-install-from14 describes),
so that #cmd("TUFS120") and #cmd("TUFS110") were never in its zone, and
#cmd("TUFS200") was applied and not accepted:

#screen(raw(read("../ex/ug-remove/uclcds.txt")))

The step #cmd("UCLACDS") gives the same, without the #cmd("LMOD") statements. In
it, the statements that name #cmd("TUFS200"), #cmd("UFSDSVC"),
#cmd("UFSFSCK"), #cmd("UFSMIGR") and the ids that this zone never had end with
#cmd("HMA2532") and #cmd("HMA2560"), because nothing of 2.0.0 had been accepted
there. Any other message is not expected.

The two zones have a step each for a reason. After a step has ended with
return code 08, SMP does not execute the next #cmd("UCLIN") of the same
step: it answers #cmd("HMA2293 ** CONTROL STATEMENT IGNORED DUE TO PREVIOUS ERROR") and does nothing. With both blocks in one step, the ids that the
system never had would leave the ACDS untouched.

Then read the #cmd("LIST") as in step 4, here twenty-six statements without
#cmd("TUFSDEL"), and, if you remove UFSD for good, scratch the libraries as in
step 5. #cmd("UCLIN") changes only the inventory: until you scratch them, the
load modules are still in the target library, and the copies that SMP accepted
are in the distribution library.

*If the install job of the release ran before the fallback,* its received
function (#cmd("TUFS210") with 2.1.0) is still in the #cmd("SMPPTS"), and the
fallback does not touch that data set. The next install job then ends in its
#cmd("RECV") step with return code 08, and no later step runs:

#screen(raw(read("../ex/ug-remove/fallback-already.txt")))

Take it out of the #cmd("SMPPTS") first. The id in the job is the one of the
release whose install job ran: #cmd("TUFS210") for 2.1.0, #cmd("TUFS200") for
2.0.0. This job does that, and nothing else:

#screen(```
//UFSDREJ  JOB (SYS),'UFSD REJECT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//REJECT  EXEC SMPAPP
//SMPCNTL  DD  *
 REJECT S(TUFS210) .
/*
//
```)

The #cmd("REJECT") ends with return code 04, as the fallback has already
removed the function from both zones:

#screen(raw(read("../ex/ug-remove/fallback-reject.txt")))

A #cmd("LIST PTS SYSMOD(TUFS210) .") then does not find it, and the install job
runs with return code 00 in every step.

== You Installed a Development Build with a Later FMID <ug-remove-dev>

#idx("development build")
#idx("TUFS160")
A development build is packaged under an id of its own. A current #cmd("mbt")
refuses to package a pre-release without one (#cmd("[smp] fmid") in
#cmd("mbt.toml")), and builds of the source tree that was 1.6.0-dev carry
#cmd("TUFS160"). (A build of 2.0.0-dev from an older #cmd("mbt") is packaged
under the id that #cmd("mbt") derives for 2.0.0, which is #cmd("TUFS200"): the
main way names it. That case has not been run.) The examples of this section
were run with release 2.0.0 and the lists of that release, and with a package
of this tree under the throwaway id #cmd("TUFS160")\; the screens are from these
runs. If
you installed such a package by SMP, the system holds an id that no release of
this book knows. Neither the dummy function of step 2 nor the lists of step 3
name it, so it stays in both zones, and it still owns the load modules. Install
a release only after you have cleaned it up as described here.

A package that was built with a throwaway id of your own is the same case with
another name. Wherever this section says #cmd("TUFS160"), read your id, and name
it in the same places.

Ask SMP which id owns the load module. This job lists the module in both zones:

#screen(```
//UFSDLST  JOB (SYS),'UFSD LIST',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 LIST CDS  MOD(UFSD) .
 LIST ACDS MOD(UFSD) .
/*
//
```)

Read the #cmd("FMID") line of the stanza (the stanzas are shown in step 6
below). UFSD has used these ids, and no others: #cmd("TUFS110"),
#cmd("TUFS120"), #cmd("TUFS130"), #cmd("TUFS140"), #cmd("TUFS150"),
#cmd("TUFS151"), #cmd("TUFS152"), #cmd("TUFS153"), #cmd("TUFS154"),
#cmd("TUFS2R1") (2.0.0-rc1),
#cmd("TUFS2R2") (2.0.0-rc2), #cmd("TUFS200") and #cmd("TUFS210"). If the
#cmd("FMID") is one of them, the system belongs to the main way and this section
is not for you. If it is any other id, such as #cmd("TUFS160"), you are in the
right section.

The steps are those of the main way, with two differences. #cmd("TUFS160") is
named in every list, and the libraries stay.

*Step 1.* Stop the server as in @ug-remove-stop.

*Step 2.* Submit the job of @ug-remove-dummy with one change: #cmd("TUFS160") is
added to the #cmd("DELETE") operand, on a third line of the #cmd("++VER") card.
Everything else stays as it is there. The card needs the third line: with
#cmd("TUFS160") on it, the second line would be 77 characters long, and SMP
reads columns 1 to 72 and nothing after them. A #cmd("RECEIVE") of the card on
three lines ended with return code 04 on TK5\; the rest of this section was run
with the lists of 2.0.0.

#screen(```
//UFSDDEL  JOB (SYS),'UFSD DELETE',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//RECV    EXEC SMPREC
//SMPPTFIN DD  *
++FUNCTION(TUFSDEL) .
++VER(Z038) DELETE(TUFS110,TUFS120,TUFS130,TUFS140,TUFS150,
   TUFS151,TUFS152,TUFS153,TUFS154,TUFS2R1,TUFS2R2,TUFS200,TUFS210,
   TUFS160) .
/*
//SMPCNTL  DD  *
 RESETRC .
 RECEIVE SELECT(TUFSDEL) .
/*
//APPLY   EXEC SMPAPP,COND=(4,LT,RECV.HMASMP)
//HMASMP.LINKLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.UFSLINK  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.AUFSDLOD DD  DISP=SHR,DSN=UFSD.AUFSDLOD
//SMPCNTL  DD  *
 APPLY S(TUFSDEL) DIS(WRITE) .
/*
//ACCEPT  EXEC SMPAPP,COND=((4,LT,RECV.HMASMP),(4,LT,APPLY.HMASMP))
//HMASMP.LINKLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
//HMASMP.UFSLINK  DD  DISP=SHR,DSN=UFSD.LINKLIB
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

The receive ends with return code 04 and echoes the card. This is the echo of
the run with the lists of 2.0.0, which held #cmd("TUFS160") on the second line:

#screen(raw(read("../ex/ug-remove/dev-recv.txt")))

The apply deletes the six load modules of the development build and ends with
return code 04. The #cmd("HMA2461") line names #cmd("TUFS160"), the id that the
system had applied, and not #cmd("TUFS210") as in step 2. A build that was
packaged before release 2.0.0 changed the DD name of the target library was
installed through #cmd("LINKLIB"), and its lines name #cmd("LINKLIB")\; the job
has the statements for both.

#screen(raw(read("../ex/ug-remove/dev-apply.txt")))

The accept prints the six #cmd("HMA2240") lines for #cmd("AUFSDLOD") of the
development build, as step 2 does for the modules of the release, and ends with
return code 00. Both member lists must be empty, as in
step 2. If the receive ended with 08, the job removed nothing: do not run
step 3 then, because UCLIN changes only the inventory and leaves the load
modules where they are.

*Step 3.* Submit the job of @ug-remove-free with #cmd("TUFS160") added to the
#cmd("DEL") statements of both UCLIN blocks and to the #cmd("LIST") statements.
#cmd("TUFS160") is the second #cmd("DEL") statement of each block, right after
#cmd("TUFSDEL") and ahead of #cmd("TUFS210"). In the #cmd("LIST") step it
follows #cmd("TUFSDEL") in the same way (#cmd("LIST CDS") for #cmd("TUFSDEL")
and #cmd("TUFS160"), then #cmd("LIST ACDS") for both), and the thirteen pairs for
#cmd("TUFS210") down to #cmd("TUFS110") come after. Each zone takes fifteen
#cmd("DEL") statements, #cmd("TUFSDEL") and the fourteen ids, and the
#cmd("LIST") step has thirty statements.

The job that was run had the lists of 2.0.0, which do not name
#cmd("TUFS210"): fourteen #cmd("DEL") statements for each zone and twenty-eight
#cmd("LIST") statements. Both UCLIN steps ended with return code 00, and all
fourteen #cmd("DEL") statements of each reported #cmd("HMA2550"). The second
zone needed no statement beyond these. The step #cmd("UCLCDS") began like this:

#screen(raw(read("../ex/ug-remove/dev-uclcds.txt")))

Step #cmd("UCLACDS") gave the same. Read the #cmd("LIST") of your job as in
@ug-remove-list: all thirty statements must show their id as not found, and
the step ends with return code 04. A stanza with #cmd("TYPE = FUNCTION") for
#cmd("TUFS160") is an entry that is still there, in whichever zone it shows.

*Step 4.* Do not scratch the libraries. Leave out @ug-remove-scratch. The
release installs into #cmd("UFSD.LINKLIB") and #cmd("UFSD.AUFSDLOD"), which are
empty now.

*Step 5.* Install the release as in @ug-install-job, with the install job of
the release package. *Do not run the allocation job:* both libraries exist, and
it would end with return code 8 and allocate nothing. The steps of the install
job end with return code 00. The apply copies each of the modules of the release
into #cmd("UFSD.LINKLIB"), and there is no #cmd("HMA2461") line. These are the
lines of the apply:

#screen(raw(read("../ex/ug-remove/dev-install-apply.txt")))

Then submit the accept job (@ug-install-accept). It copies the modules into
#cmd("UFSD.AUFSDLOD"), with the same lines and #cmd("LIBRARY=AUFSDLOD").

*Step 6.* List the members of both libraries: #cmd("UFSD"), #cmd("UFSDCLNP"),
#cmd("UFSDSVC"), #cmd("UFSFMT"), #cmd("UFSFSCK") and #cmd("UFSMIGR") must be in both. The two
#cmd("LIST") statements must show the release, in both zones, as the owner of
the module, and not #cmd("TUFS160"):

#screen(raw(read("../ex/ug-remove/dev-owner.txt")))

#cmd("TUFS160"), #cmd("TUFSDEL") and #cmd("TUFS140") are not found in either
zone. #cmd("TUFS150"), #cmd("TUFS151"), #cmd("TUFS152"), #cmd("TUFS153"),
#cmd("TUFS154"),
#cmd("TUFS2R1") and #cmd("TUFS2R2") are there, in both zones, with
#cmd("DELBY = TUFS200") in the screens, which are from release 2.0.0. With 2.1.0
the mark reads #cmd("DELBY = TUFS210"), and #cmd("TUFS200") carries it too. That
is the mark which the release leaves for the ids of its #cmd("DELETE") list, as described in
@ug-remove-what, and not a rest of the development build. Start
UFSD and read the banner; it must name the release, and must not end in
#cmd("-DEV"):

#screen(raw(read("../ex/ug-remove/dev-banner.txt")))

A banner with #cmd("-DEV") after a clean install means that the server was
loaded from another library. A development build is deployed to
#cmd("UFSD.DEV.LINKLIB"). If the #cmd("STEPLIB") of your procedure names that
library ahead of #cmd("UFSD.LINKLIB") (the sample procedure of the release names
#cmd("UFSD.LINKLIB") alone, so this is a change you made), the server loads the
copy there. The SMP steps above act on #cmd("UFSD.LINKLIB") alone, so they leave
that copy where it is. Delete the library, or take it out of the #cmd("STEPLIB"),
and start the server again. This has not been measured for UFSD; it was measured on
another product built the same way.

*What happens without this section.* The 2.0.0 install job ends with return code
00 in all its steps, and prints no warning. The accept job does the same. In
the apply check, the apply and the accept, each of the six modules of the development build is #cmd("NOT SEL"):
#cmd("TUFS160") still owns it, and #cmd("TUFS200") is installed but owns none of them.
Their copies in both libraries are the old ones, the #cmd("LIST") statements still
show #cmd("TUFS160") as #cmd("FMID") and #cmd("RMID"), and the server starts as the
development build. A module that the development build does not have has no
owner, and SMP copies it (@ug-install-from14):

#screen(raw(read("../ex/ug-remove/dev-banner-control.txt")))

The return codes do not tell you this. The banner and the #cmd("FMID") do.

*What has been measured.* The section was followed on a TK5 test system with the
jobs shown here: the development build (this source tree, packaged under the
throwaway id #cmd("TUFS160")) was installed and accepted by SMP first, and
release 2.0.0 was then installed and accepted. The server was not started. The
control run without the section, and the banner above, are from an earlier run
whose jobs did not yet name #cmd("TUFS2R1")\; its server was started only to
read the banner, and the start ended there, because the disks of that system
were of format 1.

*What has not been measured.* A system that really went through the earlier
releases, a second development build installed over the first (#cmd("TUFS160"),
then a later id), a throwaway id of your own instead of #cmd("TUFS160"), a
development build installed over a system that already holds release 2.0.0,
MVS/CE, the removal without a release afterwards (see below), and a copy in
#cmd("UFSD.DEV.LINKLIB").

*If you want to remove UFSD and not install a release.* Steps 1 to 3 above clear
the development build from both zones and both libraries. UFSD is then gone from
SMP, apart from the two empty libraries, which @ug-remove-scratch scratches.
That combination, steps 1 to 3 of this section followed by the scratch step of
the main way, has not been run. Check it as you check the main way: the
libraries are gone, and #cmd("LIST CDS MOD(UFSD)") and #cmd("LIST ACDS MOD(UFSD)") find nothing.

== What Is Not Removed <ug-remove-left>

SMP never owned these, so you have to take care of them:

- the procedures and the member of the configuration that you copied into the
  procedure library and the parameter library of the system. The member holds
  the #cmd("SVC") statement, if you named an SVC number;
- the entry for #cmd("UFSD.LINKLIB") in the APF list, if you made one;
- #cmd("UFSD.DEV.LINKLIB"), if you deployed a development build there. SMP never
  wrote it, and neither the steps above nor the install of a release clear it;
- *your file systems.* The data sets that #cmd("ROOT") and #cmd("MOUNT") name in
  the member hold your files. None of the steps above touches them.

== Why RESTORE and REJECT Do Not Work <ug-remove-why>

Since 1.5.3 the install job ends after the #cmd("APPLY"), and the #cmd("ACCEPT")
is the step of the accept job. So the answer depends on which of the two jobs
has run. The messages of this section were taken with release 2.0.0, whose FMID
is #cmd("TUFS200"). With 2.1.0 the release is #cmd("TUFS210").

*After the accept job* neither way back is open. #cmd("RESTORE") refuses a
SYSMOD that has been accepted. On a first install, where the function deletes
nothing, the messages are:

#screen(raw(read("../ex/ug-remove/restore-reject.txt")))

#cmd("HMA2452") is the #cmd("RESTORE") (return code 12). The #cmd("REJECT") that
follows fails for a reason that looks unrelated: #cmd("HMA2462") says that the
SYSMOD is not on the #cmd("SMPPTS") data set, although the job received it from
there. After an upgrade the #cmd("RESTORE") is refused with
#cmd("DELETES SYSMODS") instead, see below.

The cause of the #cmd("HMA2462"), on the system where this was measured, is the
option #cmd("PURGE=YES") in the system entry of the #cmd("SMPPTS"). With it, SMP
deletes a SYSMOD from the PTS as soon as it has accepted it. The entry shows
with #cmd("LIST PTS ."):

#screen(raw(read("../ex/ug-remove/pts-system.txt")))

*Before the accept job*, after the install job alone, the function is applied
and not accepted. What #cmd("RESTORE") does then depends on what the function
replaced:

- *First install.* #cmd("RESTORE") works. It deletes the six load modules from
  #cmd("UFSD.LINKLIB") (with the three #cmd("HMASMP") statements of step 2 in
  the job) and takes the function out of the target zone, and ends with return
  code 00. Without the #cmd("HMASMP.UFSLINK") statement it ends with return code
  12 and #cmd("HMA2832 ** UFSLINK DDCARD MISSING FOR LOAD MODULE UFSD IN SYSMOD TUFS200")
  and deletes nothing\; the same job with the statement then works. These are
  the messages of the job with the statements:

  #screen(raw(read("../ex/ug-remove/restore-early.txt")))

  It also takes the function out of the #cmd("SMPPTS"), so a #cmd("REJECT")
  after it finds nothing (#cmd("HMA2462")). Run the install job again to start
  over. The accept job does not run after a #cmd("RESTORE"): its #cmd("GUARD")
  step ends with RC 4, because the function is no longer in the target zone, and
  the #cmd("NOTAPPL") step ends with RC 8, so that the #cmd("ACCEPT") step does
  not run. *The marks stay.* The #cmd("RESTORE") leaves the marks of the
  ids of the #cmd("DELETE") list (#cmd("DELBY = TUFS200") in this run) in the target
  zone. SMP then sees an install over entries that exist, and a #cmd("RESTORE")
  of the install job that follows is refused as in an upgrade
  (#cmd("DELETES SYSMODS")). Take that second install out with the dummy
  function and the #cmd("UCLIN") of this chapter.
- *Upgrade.* #cmd("RESTORE") is refused, before the accept job just as after it,
  because the function deletes the entry of its predecessor:

  #screen(raw(read("../ex/ug-remove/restore-upgrade.txt")))

  #cmd("REJECT") is no way back either: on an applied function it prints
  #cmd("HMA4081 ... NOT APPLIED OR NOT ACCEPTED"), ends with RC 4, and takes the
  function out of the #cmd("SMPPTS") only. The target zone still holds it as
  applied (#cmd("REC APP")), the modules stay the owner's, and nothing was
  removed.

*Do not REJECT between the two jobs after an APPLY that succeeded.* An
#cmd("APPLY") that failed in an upgrade and left #cmd("UFSD.LINKLIB") empty is a
different case: there #cmd("REJECT") is the first step of the way back, see
@ug-install-applyfail. After a successful #cmd("APPLY"), the #cmd("REJECT")
takes the function out of the #cmd("SMPPTS") and leaves it applied, so the
accept job has nothing to accept. Its #cmd("GUARD") step ends with RC 0, because
the function is in the target zone, and its #cmd("ACCEPT") ends with RC 12:

#screen(```
HMA4012 ** SYSMOD TUFS200 SELECTED FOR ACCEPT NOT FOUND ON SMPPTS LIBRARY
```)

This was measured on a first install. To go on, submit the install job again,
which receives and applies the function once more (measured over an upgrade:
return code 00 in every step), and then the accept job.

So the one case that the separate accept step opens is the first install that
you want to take back before you accept it. Everything else ends in the dummy
function #cmd("TUFSDEL") and the #cmd("UCLIN") of this chapter. They work in
both states, applied and accepted. Before the accept job the distribution
library is still empty (first install), and the #cmd("ACCEPT") of
#cmd("TUFSDEL") has nothing to delete there and ends with RC 0. The staging
library stays, which is why the last step has a statement for it.

Two things have not been measured: a system with #cmd("PURGE=NO"), and a
#cmd("REJECT") after the #cmd("ACCEPT") there. No #cmd("UCLIN") statement was
found that changes the system entry, so this book does not change it. It
removes the FMID in ways that do not need the PTS.

*What this was measured with.* The statements about the two states were
measured on a TK5 test container (HMASMP LVL 04.48) with a package of release
2.0.0 built locally with mbt 3.0.1 (FMID #cmd("TUFS200"),
#cmd("DELETE(TUFS153,TUFS152,TUFS151,TUFS150)")). The #cmd("RESTORE") of a
first install, with and without the #cmd("HMASMP.UFSLINK") statement, was
measured again with the package as it installs through #cmd("UFSLINK"). The
#cmd("HMA2452") and
#cmd("HMA2462") lines above and the #cmd("PURGE=YES") entry are from this
system. The refusal on an upgrade was measured over an accepted 1.5.3 that had
been installed from its published package.

The accept is worth its price: it fills the distribution library, which is the
base that a later #cmd("RESTORE") of a PTF returns to, and without it the
#cmd("RESTORE") would delete the module instead of reverting it. Since 1.5.3 you
take that step yourself, with the accept job, after you have tried the product.
