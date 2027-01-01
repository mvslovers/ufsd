#import "../bookmaster/bookmaster.typ": *

= Upgrading to UFSD 2.0.0 <ug-upgrade>

#idx("upgrade")
#idx("upgrade", "from 1.5.3")
Release 2.0.0 is not a plain replacement of the release before it. The
server mounts disks of format 2 only, a client reaches the server in a new
way, and every disk that a release 1.x made is a disk of format 1. An
upgrade therefore has more steps than the installation of a new release:
new disks, a conversion, a new member. This chapter walks the whole way once,
from release 1.5.3 to release 2.0.0, and the way back.

#idx("TUFS200")
*The current release is 2.1.0,* and the way from a release 1.x to it is this one:
in step 4, install 2.1.0. The chapter and its screens were made with 2.0.0. With
2.1.0 the names of the files begin with #cmd("ufsd-2.1.0-"), and the release is
#cmd("TUFS210") where the chapter shows #cmd("TUFS200"). Release 2.1.0 deletes
what 2.0.0 deletes, and 2.0.0 (#cmd("TUFS200")) too. With the #cmd("DELETE") list
of 2.1.0, the SMP part of the upgrade was run over 1.5.4; the other steps were
run with 2.0.0 only. A system on 2.0.0 needs none of this chapter
(@ug-install-from200).

*On TK5 Update 6* the starting point is a different one: UFSD 1.5.2 is there,
and SMP does not know it. Read @ug-upgrade-tk5 first.

The old disks are never written. UFSD 2.0.0 reads one only to tell what it is
(@ug-config-f1), and #cmd("UFSMIGR") reads it and writes a new data set. So the
old release can run again on the old disks until you decide to stay.

The screens of this chapter are real output of a throwaway system with 1.5.3
installed under SMP and three disks with data on them (the root, a scratch
disk on #cmd("/tmp") and a home disk on #cmd("/u/herc01")). The names of the
data sets are those of that system. Use your own.

#tab(caption: [The steps of the upgrade])[
  #table(columns: (0.5in, 1fr),
    [Step], [What you do],
    [1], [Look at what you have (@ug-upgrade-look).],
    [2], [Stop the clients and UFSD (@ug-upgrade-stop).],
    [3], [Keep the way back open (@ug-upgrade-save).],
    [4], [Install release 2.0.0 with SMP (@ug-upgrade-install).],
    [5], [Format a new disk for each old one (@ug-upgrade-format).],
    [6], [Convert each old disk into its new one with #cmd("UFSMIGR")
      (@ug-upgrade-convert).],
    [7], [Check each new disk with #cmd("UFSFSCK") (@ug-upgrade-check).],
    [8], [Name the new disks in the member (@ug-upgrade-member).],
    [9], [Start UFSD 2.0.0 and look at the result (@ug-upgrade-start).],
    [10], [Start the clients that are built for 2.0.0 (@ug-upgrade-clients).],
  )
]

== Before You Start <ug-upgrade-plan>

#idx("upgrade", "planning")
*The starting point.* This chapter starts from 1.5.3. The releases 1.5.0 to
1.5.2 and 1.5.4 are the same upgrade: release 2.0.0 deletes them as well
(@ug-install-from15). From 1.5.4, only the SMP part was run. An older release
needs more work with SMP before step 4
(@ug-install-upgrade). The steps after step 4 were not run from an older
release. A system with a release candidate, 2.0.0-rc1 or 2.0.0-rc2, has disks of
format 2 already, and needs no conversion (@ug-install-fromrc1).

*The room.* The new data sets are new, so for a time the old and the new disks
are on the system together. Make each new data set at least as large as the old
one. It can need more, because a disk of format 2 holds less data than a disk
of format 1 of the same size. Both kinds of disk use some blocks for their
tables (@ug-disks-space-f2). On the system of this chapter, a data set of
1284 blocks held 1277 free blocks of data as a disk of format 1 and 1207 free
blocks as a disk of format 2. A source that holds more than the target
can take is refused before anything is written:

#screen(raw(read("../ex/ug-upgrade/room-refused.txt")))

The source of that run was a disk of 1284 blocks that held 4943 KB. The
target was a data set that #cmd("UFSFMT") formatted with 1280 blocks. The same
source went through into a data set of 1536 blocks (a size that was tried, not
a limit), and #cmd("UFSFSCK") found nothing wrong on the result:

#screen(raw(read("../ex/ug-upgrade/room-ok.txt")))

So allocate each new data set with the size of the old one, and a larger one
for a disk that is nearly full. #cmd("UFSMIGR") tells you before it writes
(@ug-disks-migr-trouble). The saved copy of the load library of step 3 needs a
library of its own. The job of step 3 gives it 5 cylinders, and 12 of its 75
tracks were used.

*The clients.* HTTPD, FTPD, mvsMF and every program of your own that is linked
with the library of an earlier release do not find a UFSD of release 2.0.0
(@ug-install-svc). Plan their stop and their new build with the stop of UFSD. A program of your own
is compiled again and linked (@ug-libufs-relink).

#idx("upgrade", "concatenated member")
#idx("UFSDPRM", "concatenated")
*The DD statement #cmd("UFSDPRM").* If it is a concatenation in your procedure,
read all its data sets before the upgrade. Release 1.5.3 reads the first one
only and says nothing about the others. Release 2.0.0 reads them all, so
statements that you appended there are now carried out. Remove what you do not
want. A disk that only such a statement names was not mounted until now, and it
is a disk of format 1 until you convert it.

The data sets of a concatenation must all have the same record format and record
length, and the one with the largest block size comes first. UFSD does not
report every violation of this rule (section "The Member" in the _UFSD
Reference_). A member in a data set with spanned records (VS, VBS) ends the
start with #cmd("UFSD106E").

*The time.* UFSD is down from step 2 to step 9, and the clients from step 2
until they are compiled and linked again. How long the conversion takes depends on the
disks. None larger than 5 MB was run.

== Step 1: Look at What You Have <ug-upgrade-look>

#idx("upgrade", "inventory")
Write down three things before you change anything.

*The release that owns the modules.* Ask SMP, as the start of
@ug-install-upgrade says. The owner is #cmd("TUFS153") on the system of
this chapter, and #cmd("TUFS154") on one that comes from 1.5.4:

#screen(raw(read("../ex/ug-upgrade/list-before.txt")))

*The disks.* They are in the member of UFSD (@ug-config-member), the root
first, and each is a data set that you must convert:

#screen(raw(read("../ex/ug-upgrade/parm-old.txt")))

The size of each data set is in ISPF 3.4 or in a catalog listing. The three
data sets here have 22, 107 and 107 tracks.

*What is on them.* Take a listing of the tree with a client of your release,
so that you can compare it after the upgrade. The program below lists a
directory and everything under it with the owner, the group and the size. It
is linked with the library of the release that runs, here 1.5.3
(@ug-libufs-get, @ug-libufs-build). The path to list is the parameter of the
step, here #cmd("PARM='/u/herc01'"), and the library is the one that
#cmd("mbt deploy") filled:

#code(read("../ex/ug-upgrade/ufsls.c"), numbers: true)

#v(0.6em)
#screen(```
//LS       EXEC PGM=UFSLS,PARM='/u/herc01'
//STEPLIB  DD  DISP=SHR,DSN=UFSLS153.DEV.LINKLIB
//SYSPRINT DD  SYSOUT=*
```)

The output is the state of the home disk:

#screen(raw(read("../ex/ug-upgrade/ls-before.txt")))

The owner and the group of a file on a disk of format 1 are names. The home
disk has three directories and three files, one of them of 3 MB.

== Step 2: Stop the Clients and UFSD <ug-upgrade-stop>

#idx("upgrade", "stop")
Stop the clients first, then the server (@ug-ops-stop):

#screen(```
/P HTTPD
/P UFSD
```)

UFSD writes the superblock of each disk before it ends. Wait for
#cmd("UFSD099I"):

#screen(raw(read("../ex/ug-upgrade/stop-old.txt")))

Nothing may have the old disks open from here on. A job that asks for a data
set that a server holds waits for it (@ug-disks-migr).

== Step 3: Keep the Way Back Open <ug-upgrade-save>

#idx("upgrade", "way back")
The install job of step 4 replaces the load modules in
#cmd("UFSD.LINKLIB"), and SMP keeps no copy of the old ones that you could
restore (@ug-remove-why). So take a copy now, in a library of your own, and
copy the member of UFSD too. The job below does both:

#screen(raw(read("../ex/ug-upgrade/backup-job.txt")))

The volume serial and the space are those of the system of this chapter. The
job ends with the condition code 0 and lists the four modules of release 1.5.3
that it copied. Release 2.0.0 has six, and not #cmd("UFSDSSIR"):

#screen(raw(read("../ex/ug-upgrade/backup.txt")))

Add a procedure that starts the old release. It is the procedure #cmd("UFSD")
(@ug-config-proc) with a name of its own, the saved library in its
#cmd("STEPLIB") and the saved member as its default:

#screen(raw(read("../ex/ug-upgrade/proc153.txt")))

The saved library is not under SMP and need not be in the APF list when
UFSD gets its authority through RAKF (@ug-install-auth). On a system that
authorises through the APF list, the saved library needs an entry, and an
entry costs an IPL. The start from the saved library was run on a system with
RAKF only.

== Step 4: Install 2.0.0 <ug-upgrade-install>

#idx("upgrade", "install job")
Send the two XMIT files, change the two names in the install job and submit it
(@ug-install-upload, @ug-install-job). Skip the allocation job: the data sets
exist. The job ends with the condition code 4, and that is right for an
upgrade (@ug-install-from153). These are the steps of the install job on the
system of this chapter:

#tab(caption: [The result of the install job])[
  #table(columns: (1.2in, 1fr),
    [Step], [Result],
    [#cmd("RECV1"), #cmd("RECV2")], [Condition code 0000.],
    [#cmd("RECV")], [Return code 0, #cmd("HMA3930 SYSMOD TUFS200 SUCCESSFULLY RECEIVED").],
    [#cmd("APPLYCHK")], [Return code 0.],
    [#cmd("APPLY")], [Return code 4. The messages of the #cmd("APPLY") are below.],
  )
]

#screen(raw(read("../ex/ug-install/apply-upgrade.txt")))

The return code 4 is the message #cmd("HMA2461"): SMP finds no backup entry of
#cmd("TUFS153") in the #cmd("SMPSCDS"), and a deleted release that was
accepted never has one (@ug-install-from153). From 1.5.4, the message names
#cmd("TUFS154"). The pairs #cmd("HMA2240") and
#cmd("HMA2380") show that the old modules are gone and the new ones are in,
six of them. #cmd("HMA2240") names #cmd("LINKLIB") and #cmd("HMA2380") names
#cmd("UFSLINK"), two DD names for the same library (@ug-install-ddname). Check
the members of #cmd("UFSD.LINKLIB") (@ug-install-verify). Do not submit the
accept job yet. It comes after you have tried the release
(@ug-upgrade-clients).

== Step 5: Format the New Disks <ug-upgrade-format>

#idx("upgrade", "UFSFMT")
Make one new data set for each old disk and format it. The job below does the
three of this system, in the steps #cmd("A...") (allocate) and #cmd("F...")
(format). The size of each is that of the old data set (@ug-upgrade-plan):
256 blocks for the root, 1280 for each of the others, which MVS rounds up to
22 and 107 tracks. The names of the new data sets end with a 2.

#screen(raw(read("../ex/ug-upgrade/fmt-job.txt")))

#cmd("OWNER") and #cmd("GROUP") name the user and the group that
#cmd("UFSFMT") writes into the files #cmd("/etc/passwd") and
#cmd("/etc/group") of the new disk. #cmd("UID") and #cmd("GID") are their
numbers (@ug-disks-owner). #cmd("UFSMIGR") looks up the names of the old disk
in those two files. Every step ends with the condition code 0. This is the
report of the root disk, the first of the three:

#screen(raw(read("../ex/ug-upgrade/fmt-root.txt")))

The jobs of the steps 5 to 7 run from #cmd("UFSD.LINKLIB"), which holds release
2.0.0 since step 4. The #cmd("UFSFMT") of release 1.5.3 writes a disk of format 1.
The three disks, with what #cmd("UFSFMT") said of their size:

#screen(raw(read("../ex/ug-upgrade/fmt-sizes.txt")))

The blocks that #cmd("UFSFMT92I") calls unused are the end of the data set
after the last whole cylinder.

#idx("upgrade", "RAKF")
#idx("RAKF", "new disks of an upgrade")
*Look at the RAKF rules now, before the first start of release 2.0.0.* The
new disks have new names. Where UFSD runs under a user ID of its own, as on
TK5 Update 6, it may mount a disk only if a rule lets that user update it
(@ug-install-rakf):

- A new name under #cmd("UFSD."), #cmd("UFSD.ROOT2") for example, needs
  nothing.
- A rule that is there for an old disk may cover the new one. On TK5 Update 6
  a rule for #cmd("HERC01.UFSHOME") without #cmd("*") covers
  #cmd("HERC01.UFSHOME2"), because the new name begins with the old one.
- A new name that no rule covers, #cmd("HERC01.HOME2") for example, needs a
  rule of its own. Without it UFSD starts without that disk, and a root
  without it ends the start.

== Step 6: Convert <ug-upgrade-convert>

#idx("upgrade", "UFSMIGR")
#idx("UFSMIGR", "upgrade")
#cmd("UFSMIGR") copies one old disk into one new disk, and a job has one
step for each pair. The statement #cmd("CHECK") makes it look at everything and
write nothing, so run that first. The job names the old disk in
#cmd("SOURCE") and the new one in #cmd("TARGET"). #cmd("UFSMIGR") is a member
of #cmd("UFSD.LINKLIB") and needs no server (@ug-disks-migr):

#screen(raw(read("../ex/ug-upgrade/check-job.txt")))

The root disk and the scratch disk would go through. The home disk is
refused, with the return code 8 for the job:

#screen(raw(read("../ex/ug-upgrade/check-refused.txt")))

Something on the old home disk belongs to the group #cmd("USER"), and the new
disk does not know that group. Every name is looked up in the files that
#cmd("UFSFMT") wrote and in the data sets #cmd("PASSWD") and #cmd("GROUP") of
the job (@ug-disks-migr-names). The new #cmd("GROUP") DD statement gives the
group the number 101:

#screen(raw(read("../ex/ug-upgrade/names-job.txt")))

With it, every step of #cmd("CHECK") ends with the message
#cmd("UFSMIG140I") and the return code 0:

#screen(raw(read("../ex/ug-upgrade/check-ok.txt")))

The counts are those of the old disks: the root holds three directories and no
file (they are the mount points #cmd("/tmp"), #cmd("/u") and
#cmd("/u/herc01")), the scratch disk one file, the home disk three
directories and three files, which are 3074 KB.

Now convert. Take the statement #cmd("CHECK") out of #cmd("SYSIN") and leave
it empty. The #cmd("TARGET") statements have #cmd("DISP=OLD"), as a run that
writes needs (@ug-disks-migr). The job ends with the condition code 0:

#screen(raw(read("../ex/ug-upgrade/convert-job.txt")))

#screen(raw(read("../ex/ug-upgrade/convert.txt")))

#cmd("UFSMIG160I") counts what was converted, and the counts are those of
#cmd("UFSMIG115I"). #cmd("UFSMIG162I") says that the old disk was not changed.
No name was mapped to 65534 (@ug-disks-migr-names). The return code 4 would say
that objects were left out or times cut, and 8 or 12 that the run stopped
(@ug-disks-migr, @ug-disks-migr-trouble). The old data sets were opened for
input only. Run the job once: a second run finds files on the new
disks and refuses them (@ug-disks-migr-trouble).

== Step 7: Check the New Disks <ug-upgrade-check>

#idx("upgrade", "UFSFSCK")
Run #cmd("UFSFSCK") on each new disk, as the report of #cmd("UFSMIGR") says
(@ug-recover-f2-check). The statement #cmd("CHECK") changes nothing:

#screen(raw(read("../ex/ug-upgrade/fsck-job.txt")))

Each step ends with the return code 0 and says that it found nothing:

#screen(raw(read("../ex/ug-upgrade/fsck.txt")))

Do not go on while a disk has a finding (@ug-recover-f2).

== Step 8: Name the New Disks in the Member <ug-upgrade-member>

#idx("upgrade", "member")
The member of UFSD names the old disks. You copied it in step 3, so the copy
#cmd("UFSDPRM1") still does. Change #cmd("SYS1.PARMLIB(UFSDPRM0)") to name the
new data sets, with the same mount points and the same options:

#screen(raw(read("../ex/ug-upgrade/parm-new.txt")))

The mount points #cmd("/tmp") and #cmd("/u/herc01") are directories of the
new root disk, because #cmd("UFSMIGR") copied them. Nothing else changes in the
member. Release 2.0.0 has one more statement, #cmd("SVC NUMBER()"), which
you can leave out (@ug-config-svc).

== Step 9: Start 2.0.0 and Look <ug-upgrade-start>

#idx("upgrade", "start")
Start UFSD. The procedure is the old one, with #cmd("UFSDPRM0") as its member
(@ug-ops-start):

#screen(```
/S UFSD
```)

#screen(raw(read("../ex/ug-upgrade/start-new.txt")))

The banner names the release and the build (the commit is shown as
#cmd("xxxxxxx") here). A build from a changed working tree adds
#cmd("UFSD006W"), and a release does not (@ug-install-start). Where release
1.5.3 reported its SSI router (#cmd("UFSD035I SSI ROUTER LOADED") and the
subsystem name #cmd("UFS1"), @ug-upgrade-back-lib), release 2.0.0 reports its
SVC routine and the subsystem name #cmd("UFS2"). The three disks mount without
#cmd("UFSD164I"), as every disk does that #cmd("UFSFMT") wrote.
#cmd("UFSD176I") says what UFSD kept of #cmd("/etc/passwd") and
#cmd("/etc/group") of the new root (@ug-config-identity). #cmd("UFSD167I") is
the SVC number 238 taken, which is why that number must be free
(@ug-install-svc).

Look at the tree with the same program as in step 1, compiled again and linked
with the header and the library of 2.0.0:

#screen(raw(read("../ex/ug-upgrade/ls-after.txt")))

The files are those of step 1. The directory #cmd("/u/herc01/etc") is new: it is
the directory that #cmd("UFSFMT") made. The owner and the group are numbers,
1000 and 100, which are the #cmd("UID") and the #cmd("GID") of the format job
(@ug-disks-migr-names). The 3 MB file was also read back through #cmd("libufs") and
its CRC-32 compared with that of the file that was written before the upgrade:
they are equal.

The permission bits are checked in release 2.0.0 (@ug-install-identity). Look
at the owner and the mode of each directory that your clients write in.

== Step 10: The Clients, the Accept, the Clean-Up <ug-upgrade-clients>

#idx("upgrade", "clients")
A client that is linked with the library of 1.5.3 does not find UFSD 2.0.0.
The program of step 1, linked with the library of 1.5.3, ends with the
return code 12 against the server of step 9:

#screen(raw(read("../ex/ug-upgrade/ls-oldclient.txt")))

A mvsMF that is linked with the library of an earlier release fails each file
request of UFSD. Under an HTTPD of an earlier release it answers with the HTTP
status 503 and the text #cmd("UFSD subsystem not available"). Under HTTPD 4.7.0
the answers of mvsMF 1.4.1 are different (@ug-upgrade-tk5-clients). Compile
every program of your own again and link it (@ug-libufs-relink), and start the
clients that are built for release 2.0.0. For the web server that is HTTPD 4.7.0 or later.

When you have tried the release and decided to stay, submit the accept job
(@ug-install-accept). After that:

- *Keep the old disks and the saved library* for as long as you may want to go
  back (@ug-upgrade-back).
- *Remove them,* the procedure of step 3 and the member #cmd("UFSDPRM1") when you
  are sure that you stay. Neither the install job nor the accept job does it.

== Going Back <ug-upgrade-back>

#idx("upgrade", "going back")
You can go back to 1.5.3 as long as you kept the old disks and the saved
library. Everything that was written to the new disks after step 9 stays on
them, and the old release does not see it. A release before 2.0.0 does not
mount a disk of format 2 (@ug-disks-convert-back).

=== From the Saved Library <ug-upgrade-back-lib>

Stop UFSD 2.0.0 and the clients, and start the procedure of step 3. It
names the saved library and the saved member, so the old release mounts the old
disks:

#screen(```
/P UFSD
/S UFSD153
```)

#screen(raw(read("../ex/ug-upgrade/start-back.txt")))

The server of 1.5.3 mounts the old disks and the files are as they were: a
client of 1.5.3 lists them, and the 3 MB file read back with the checksum
that it had before. On the system of this chapter the three old data sets were
also downloaded in binary at step 2, and again after the install, the
conversion and a run of 2.0.0, before the old release was started. The
checksums of the two copies were the same for all three: neither the install,
nor #cmd("UFSMIGR"), nor the server of 2.0.0 had written the old disks.

A procedure with a name of its own, such as #cmd("UFSD153"), runs under the
default account of the started tasks, also on a system with a user
#cmd("UFSD"). It shows #cmd("RAKF0010I") then, and needed no RAKF rule on the
system where this was tried (@ug-install-rakf).

No SMP job ran in this way, so the inventory still names #cmd("TUFS200") as the
owner of the modules of #cmd("UFSD.LINKLIB"), although the server runs from
the saved library. #cmd("UFSD000I") is the statement of which release runs. The
way through SMP, below, makes the inventory say 1.5.3 again.

=== Through SMP <ug-upgrade-back-smp>

#idx("upgrade", "way back", "SMP")
To make 1.5.3 the release that SMP records, you can not install its package
over 2.0.0. SMP refuses, because release 2.0.0 deleted 1.5.3:

#screen(raw(read("../ex/ug-upgrade/smp-refused.txt")))

Release 2.0.0 deleted 1.5.4 as well, and SMP refuses its package in the same
way (#cmd("HMA3792 ** SYSMOD TUFS154 SELECTED FOR APPLY IS DELETED")). If 1.5.4
was applied and never accepted, SMP stops earlier: the #cmd("RECV") step ends
with the return code 8 (#cmd("HMA3862 ** SYSMOD TUFS154 ALREADY RECEIVED")). Of
the way back to 1.5.4, only these two refusals were run\; for the steps below,
put #cmd("TUFS154") in place of #cmd("TUFS153").

The install job of 1.5.3 ends with the condition code 12: the #cmd("RECV") step
received the function, the #cmd("APPLYCHK") step ended with the return code 12, and
the #cmd("APPLY") step was flushed. The way is this:

+ Run the fallback of the removal chapter (@ug-remove-uclin). It takes
  #cmd("TUFS200") and every older FMID out of the two zones and changes no
  library. On the system of this chapter it ended with the return code 8,
  because some of the ids in it were never there, as @ug-remove-uclin says.
+ Take the two received functions out of the #cmd("SMPPTS"). The job ends with
  the return code 4. #cmd("HMA4081") is the message for #cmd("TUFS200"), which the
  fallback had already removed from the zones. If you installed 2.1.0, the job
  names #cmd("TUFS210") in place of #cmd("TUFS200")\; this way back has not been
  run with 2.1.0:

#screen(```
//UFSDREJ  JOB (SYS),'UFSD REJECT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//REJECT  EXEC SMPAPP
//SMPCNTL  DD  *
 REJECT S(TUFS200,TUFS153) .
/*
//
```)

#screen(raw(read("../ex/ug-upgrade/rej.txt")))

3. Run the install job of 1.5.3 again. It ended with the condition code 0.
4. Start the old release from #cmd("UFSD.LINKLIB") with the saved member:
  #cmd("/S UFSD,M=UFSDPRM1"). #cmd("UFSD000I") named 1.5.3, #cmd("UFSD060I")
  the three old disks, and a client of 1.5.3 read the files.

This was run with #cmd("TUFS200") applied and not accepted, and without the accept
job of 1.5.3. After an accept job of 2.0.0 the fallback has a step for the
distribution zone as well, but that case was not run.

== TK5 Update 6 <ug-upgrade-tk5>

#idx("upgrade", "TK5 Update 6")
#idx("TK5 Update 6", "upgrade")
TK5 Update 6 comes with UFSD 1.5.2, and SMP did not install it. #cmd("LIST")
finds no load module #cmd("UFSD"), in neither zone:

#screen(raw(read("../ex/ug-upgrade/tk5-list.txt")))

It finds none of #cmd("TUFS150") to #cmd("TUFS153") either. So for SMP this is a
*first installation*, and for the disks it is an *upgrade*: you move the library
of TK5 aside, run the allocation job and the install job, and then format,
convert and check the disks as in the steps 5 to 7. Follow this section from the
top. It names the steps of this chapter that it uses.

=== What Works Afterwards <ug-upgrade-tk5-clients>

#idx("TK5 Update 6", "clients")
*Read this before you change anything.* HTTPD 4.5.1, mvsMF 1.4.1 and FTPD 1.3.4
of TK5 Update 6 are linked with the library of UFSD 1.x. They do not find a UFSD
of release 2.0.0 (@ug-install-svc). This is what a system of the run did with
UFSD 2.0.0 and these three:

#tab(caption: [The programs of TK5 Update 6 with UFSD 2.0.0])[
  #table(columns: (0.9in, 1fr),
    [Program], [With UFSD 2.0.0],
    [HTTPD], [Starts and reports #cmd("HTTPD001I"). A page under #cmd("/www"),
      #cmd("/index.html") for example, gives the HTTP status 404.],
    [mvsMF], [Requests for data sets and jobs work. A request for a file of
      UFSD fails: under HTTPD 4.5.1 with the HTTP status 503 and
      #cmd("UFSD subsystem not available").],
    [FTPD], [Data sets and jobs work. A #cmd("cd") to a directory of UFSD is
      answered with #cmd("550 UFS service not available").],
  )
]

#idx("TK5 Update 6", "web server")
#idx("web server", "after the upgrade")
*For the web server, use HTTPD 4.7.0 or later.* It is built for UFSD 2.0 and
serves the pages of the converted web disk again. Install it when UFSD 2.0.0
runs, as the _HTTPD User's Guide_ says. mvsMF 1.4.1 runs under it, and requests
for data sets and jobs work. A request for a file of UFSD still fails, with
another answer:

#tab(caption: [A file request to mvsMF 1.4.1 under HTTPD 4.7.0])[
  #table(columns: (1fr, 2.1in),
    [Request], [Answer],
    [List a directory], [404, #cmd("Path not found")],
    [Read, write or delete a file, make a directory],
      [500, #cmd("Unknown UFSD error")],
  )
]

In the run, these requests changed no file on the disk.

FTP on UFSD needs a release of FTPD that is built for UFSD 2.0.0, and the file
services of mvsMF need such a release of mvsMF. Until you have them, only HTTPD
4.7.0 or later and programs that you link with the library of 2.0.0 reach the
files. If you need FTP on UFSD or the file services of mvsMF, stay on 1.5.2 for
now. The same holds for the web server as long as HTTPD 4.7.0 is not released.

=== What Is on the System <ug-upgrade-tk5-found>

#tab(caption: [UFSD on TK5 Update 6])[
  #table(columns: (2.3in, 1fr),
    [What], [What you do],
    [#cmd("UFSD.LINKLIB"), with #cmd("UFSD"), #cmd("UFSDCLNP"),
      #cmd("UFSDSSIR") and #cmd("UFSFMT")],
      [Rename it. It is your way back.],
    [#cmd("UFSD.SAMPLIB")], [Rename it. The install job deletes a data set of
      this name.],
    [#cmd("UFSD.ROOT"), the root], [Convert it.],
    [#cmd("HTTPD.WEBROOT.UFS"), mounted on #cmd("/www")], [Convert it.],
    [#cmd("SYS2.PROCLIB(UFSD)")], [Keep it.],
    [#cmd("SYS2.SYSINLIB(UFSDPRM0)")], [Keep it, and change the two names of
      the disks.],
  )
]

There is no #cmd("UFSD.AUFSDLOD"), and #cmd("SYS1.PARMLIB(IEAAPF00)") has no
entry for a library of UFSD. UFSD runs under the user #cmd("UFSD") of RAKF. If
you added disks of your own to the member, convert them the same way, and look
at @ug-install-rakf for their new names.

=== Upload the Files and Stop <ug-upgrade-tk5-stop>

Send the two XMIT files while the system is still running
(@ug-install-upload). The FTPD of TK5 Update 6 creates the data sets, with the
record format FB, the record length 80 and the block size 3120:

#screen(```
ftp> binary
ftp> put ufsd-2.0.0-load.xmit UFSD.LOAD.XMIT
ftp> put ufsd-2.0.0-samplib.xmit UFSD.SAMP.XMIT
```)

Then stop the web server and UFSD (@ug-upgrade-stop):

#screen(```
/P HTTPD
/P UFSD
```)

mvsMF runs inside HTTPD, so it is gone too. FTPD stays up, and it takes jobs.
Send the jobs of this section through FTPD, as the run did, or submit them from
TSO:

#screen(```
ftp> quote site filetype=jes
ftp> ascii
ftp> put ufsdren.jcl
ftp> dir
```)

#screen(raw(read("../ex/ug-upgrade/tk5-submit.txt")))

#cmd("dir") lists your jobs with their return codes, and #cmd("get") with the
job ID fetches the output.

=== Move the Library of TK5 Aside <ug-upgrade-tk5-rename>

#idx("upgrade", "way back")
The allocation job does not allocate over a name that is catalogued. This job
renames the two libraries and copies the member of UFSD:

#screen(raw(read("../ex/ug-upgrade/tk5-rename-job.txt")))

It ends with the condition code 0:

#screen(raw(read("../ex/ug-upgrade/tk5-rename.txt")))

=== Allocate and Install <ug-upgrade-tk5-install>

#idx("upgrade", "install job")
In the allocation job of the package (@ug-install-alloc), set the volumes of
TK5 on the #cmd("PROC") statement, and submit it:

#screen(```
//SMPALLOC PROC TGTVOL=TK5RES,DLBVOL=TK5DLB
```)

Both steps end with the condition code 0. The new #cmd("UFSD.LINKLIB") is on
#cmd("TK5RES"). In the install job (@ug-install-job), change only the two data
set names, to those you sent. Every step ends with the condition code 0. This
is a first installation, so the #cmd("APPLY") ends with the return code 0, and
there is no #cmd("HMA2240"):

#screen(raw(read("../ex/ug-upgrade/tk5-apply.txt")))

Check the six members of #cmd("UFSD.LINKLIB") (@ug-install-verify). Do not
submit the accept job yet.

=== Format, Convert and Check <ug-upgrade-tk5-convert>

#idx("upgrade", "UFSFMT")
#idx("upgrade", "UFSMIGR")
Make a new disk for each of the two (@ug-upgrade-format). The job below gives
each the size of the old one, 1280 and 256 blocks. UFSD may update both new
disks without a new RAKF rule: #cmd("UFSD.ROOT2") is under the user ID
#cmd("UFSD"), and the rule of TK5 for #cmd("HTTPD.*") covers
#cmd("HTTPD.WEBROOT.UFS2") (@ug-install-rakf). The job ran under
#cmd("HERC01"):

#screen(raw(read("../ex/ug-upgrade/tk5-fmt-job.txt")))

Every step ends with the condition code 0. A #cmd("IEC031I D37-04") in the job
log of a format step is normal (@ug-disks-report).

Then run #cmd("UFSMIGR") with the statement #cmd("CHECK") (@ug-upgrade-convert).
The files of the web disk of TK5 Update 6 belong to names that the new disk
does not know:

#screen(raw(read("../ex/ug-upgrade/tk5-check-refused.txt")))

Give each a number, with a #cmd("PASSWD") and a #cmd("GROUP") DD statement
(@ug-disks-migr-names). The numbers below are free numbers that the run chose.
The lines serve the conversion only: they do not go into the
#cmd("/etc/passwd") of the new disk (see below). With #cmd("CHECK") in #cmd("SYSIN") the
job then ends with the condition code 0. Without it, as below, it converts:

#screen(raw(read("../ex/ug-upgrade/tk5-migr-job.txt")))

#screen(raw(read("../ex/ug-upgrade/tk5-convert.txt")))

#idx("upgrade", "owners")
*A user who is to keep the files needs the same number.* The files of
#cmd("IBMUSER") and #cmd("A0611") now belong to 1001 and 1002. UFSD 2.0.0 takes
the identity of a user from #cmd("/etc/passwd") and #cmd("/etc/group") of the
new root, #cmd("UFSD.ROOT2"), and these hold #cmd("root"), #cmd("nobody") and
#cmd("HERC01") only. A user ID without a line there is #cmd("nobody")
(@ug-config-identity), also for the files that it owned before, and UFSD issues
no message. Give each such name its line with the same numbers
(@ug-config-idedit). Files that you mount at #cmd("/etc") for this take the
place of those of the root, so they also need the lines that #cmd("UFSFMT")
wrote. Do not give 1001 or 1002 to another user later: that user would own
these files.

The web disk of the run held one directory and two files more than that of
TK5 Update 6, written under 1.5.2 to have something to compare. The counts and
the 374 KB include them.

Check both new disks with #cmd("UFSFSCK") (@ug-upgrade-check). Each step ends
with the return code 0:

#screen(raw(read("../ex/ug-upgrade/tk5-fsck.txt")))

=== The Member and the Start <ug-upgrade-tk5-start>

In #cmd("SYS2.SYSINLIB(UFSDPRM0)") change the names of the two data sets, and
nothing else:

#screen(raw(read("../ex/ug-upgrade/tk5-parm.txt")))

*Keep the procedure of TK5 Update 6.* Do not copy the sample procedure over
#cmd("SYS2.PROCLIB(UFSD)"): the sample reads the member from
#cmd("SYS2.PARMLIB"), which TK5 does not have. The procedure of TK5 reads it
from #cmd("SYS2.SYSINLIB") and names #cmd("UFSD.LINKLIB"), so it needs no
change. Start UFSD, and HTTPD for the requests of mvsMF for data sets and jobs:

#screen(```
/S UFSD
/S HTTPD
```)

#screen(raw(read("../ex/ug-upgrade/tk5-start.txt")))

For the web server, then install HTTPD 4.7.0 or later
(@ug-upgrade-tk5-clients).

The package of the run was built from a working tree in which only the version
was set to 2.0.0, so it shows #cmd("-DIRTY") and #cmd("UFSD006W"). A release
does not.

A program linked with the library of 2.0.0, run under #cmd("HERC01"), then read
all 28 files. The size and the CRC-32 of each were those that FTP had given
under 1.5.2. The tree has one directory more, #cmd("/www/etc"), with the files
#cmd("passwd") and #cmd("group") that #cmd("UFSFMT") wrote. UFSD does not use
these two: it reads the files of the root, or of a file system mounted at
#cmd("/etc") (@ug-config-idfiles). #cmd("/www/etc/passwd") and
#cmd("/www/etc/group") lie under the document root of the web server. They
contain names and numbers, but no passwords.

=== The Way Back to 1.5.2 <ug-upgrade-tk5-back>

#idx("upgrade", "going back")
UFSD 1.5.2 comes back with its library and the old disks. The install job
wrote into a new library, and the old disks of the run were the same, byte for
byte, as before the install. If you have installed HTTPD 4.7.0 in the meantime,
go back to the HTTPD of TK5 Update 6 as well, as the installation guide of HTTPD
describes: HTTPD 4.7.0 gets no session from a UFSD 1.x.

Stop HTTPD and UFSD, and run this job. It renames
the libraries, saves the member of 2.0.0 as #cmd("UFSDPRM2") and puts the old
member back:

#screen(raw(read("../ex/ug-upgrade/tk5-back-job.txt")))

Then #cmd("/S UFSD") and #cmd("/S HTTPD"):

#screen(raw(read("../ex/ug-upgrade/tk5-start-back.txt")))

The files on the old disks were those of before, and HTTPD served
#cmd("/index.html") again. No SMP job runs in this way, so SMP still records
#cmd("TUFS200") as the owner of the modules. Before you run another SMP job for
UFSD, go forward again.

*To try 2.0.0 again,* stop HTTPD and UFSD, run the job below, and start them.
No SMP job is needed. If you went back with HTTPD as well, bring HTTPD 4.7.0 back
before you start it:

#screen(raw(read("../ex/ug-upgrade/tk5-again-job.txt")))

The new disks are as you left them. What you wrote on the old disks in between
is not on them.

=== Accept and Clean Up <ug-upgrade-tk5-accept>

When you have decided to stay, submit the accept job (@ug-install-accept). It
ends with the condition code 0, and both zones then show #cmd("TUFS200") as
accepted. When you no longer want to go back, delete
#cmd("UFSD.OLD.LINKLIB"), #cmd("UFSD.OLD.SAMPLIB"), #cmd("UFSD.ROOT"),
#cmd("HTTPD.WEBROOT.UFS") and the members #cmd("UFSDPRM1") and
#cmd("UFSDPRM2") of #cmd("SYS2.SYSINLIB"). No job of the package does it.

== When Something Goes Wrong <ug-upgrade-trouble>

#idx("upgrade", "problems")
#tab(caption: [What the upgrade can say])[
  #table(columns: (1.9in, 1fr),
    [You see], [What it means and what to do],
    [#cmd("UFSD041E") and #cmd("UFSD061E") at the start, return code 8],
      [The root in the member is a disk of format 1. Name the new disk
      (@ug-upgrade-member, @ug-install-format2).],
    [#cmd("UFSD041E") and #cmd("UFSD123W"), the server starts],
      [A mount in the member is a disk of format 1, and the server starts
      without it.],
    [#cmd("IEC150I 913-38"), #cmd("UFSD043E") and #cmd("UFSD123W") at the
      start],
      [RAKF does not let UFSD update the disk. Add the rule and start UFSD
      again (@ug-install-rakf). For the root the start ends.],
    [#cmd("UFSD184E") and #cmd("UFSD123W"), the server starts],
      [The member names a data set twice, or names the data set of the root
      again, and one of the two mounts is read/write. Release 1.5.3 made both
      mounts. Remove the #cmd("MOUNT") statement that you do not need
      (@ug-ops-mount).],
    [#cmd("UFSD106E") and #cmd("UFSD061E") at the start, return code 8],
      [The member could not be read to the end, for example because the data
      sets of a concatenation are in the wrong order (@ug-upgrade-plan).],
    [#cmd("UFSMIG121E") and #cmd("UFSMIG122E")],
      [The old disk has names that the new one does not know (step 6).],
    [#cmd("UFSMIG131E")],
      [The new data set is too small (@ug-upgrade-plan). Allocate a larger one
      and format it again.],
    [#cmd("UFSMIG101E") and #cmd("UFSMIG102E")],
      [The new disk holds files already. Format it again with #cmd("FORCE")
      (@ug-disks-migr-trouble).],
    [#cmd("HMA3792") and return code 12, or #cmd("HMA3862") and return code 8,
      of the install job of a release 1.5.x],
      [You went back with a package. Use the fallback (@ug-upgrade-back-smp).],
    [HTTP 503 from mvsMF, under HTTPD 4.7.0 404 or 500, or a program whose
      #cmd("ufsnew") fails],
      [The client is linked with the library of an earlier release
      (@ug-upgrade-clients).],
    [#cmd("UFSD168E")], [The SVC number is taken (@ug-install-svc).],
  )
]

== What Was Run <ug-upgrade-measured>

#idx("upgrade", "what was run")
The chapter was written from one run on a throwaway TK5 system. UFSD 1.4.0 was
there. Release 1.5.0 and then release 1.5.3 were installed from their
published packages, the second with its accept job, and the files were written
through mvsMF, a client of that release. Release 2.0.0 was a package built
from the source of the release with #cmd("mbt") 3.0.1 (the FMID is
#cmd("TUFS200")). The steps 1 to 9 were run in the order of this chapter, on
the three disks of the system. The listing of step 1 was taken from the server
that was started from the saved library of step 3: it is release 1.5.3 on the
same old disks. Of step 10, only the failure of the old clients was run. Then
both ways back were run, and the install of 2.0.0 was run a second time, over
the reinstalled 1.5.3. The disk of 4943 KB and the data sets of 1280 and
1536 blocks were made for @ug-upgrade-plan. The two builds of the program of
step 1 were made from the headers and the source of #cmd("libufs") of the two
releases, and not with #cmd("mbt deps").

@ug-upgrade-tk5 comes from a run of its own, on a throwaway TK5 Update 6
system as it is delivered, with the minimal configuration of TK5, and a package
built from the source of the release (the FMID is #cmd("TUFS200")). The steps
were run in the order of that section, the way back and the second try before
the accept job. The statements about HTTPD 4.7.0 come from another run on TK5
Update 6, with packages of HTTPD 4.7.0 and UFSD 2.0.0 built from their source.
The full configuration of TK5 was not tried.

The statements about RAKF rules in step 5, in the way back and in the table of
problems come from a separate run on TK5 Update 6, with release 1.5.3 and the release
candidate 2.0.0-rc1, on disks that were formatted for it and not converted.

Not run: a system with the APF list instead of RAKF, an upgrade from a
release before 1.5.3, a disk with symbolic links or hard links
(@ug-disks-migr has them), the accept job of 2.0.0 and then a way back
through SMP, and a TK4- or MVS/CE system.
