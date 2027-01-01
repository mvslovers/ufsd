#import "../bookmaster/bookmaster.typ": *

= Installing UFSD <ug-install>

#idx("installation")
This chapter installs UFSD 2.1.0 on an MVS 3.8j system (TK4-, TK5, MVS/CE or
a Hercules build of your own) from the release package. The installation is
done by SMP Release 4, the SMP that comes with MVS 3.8j, not SMP/E. SMP keeps
a record of what was installed, and so there is a defined way to remove it
again (@ug-remove).

Report a problem as an issue at https://github.com/mvslovers/ufsd/issues.
Add the two build stamps that UFSD writes at the start (#cmd("UFSD000I") and
#cmd("UFSD005I"), @ug-install-start), the console messages and, for an
installation problem, the job output. Questions go to the Discord server of
the project.

The names of the data sets carry no version. #cmd("UFSD.LINKLIB") is the
same name in every release. The #cmd("STEPLIB") of the procedure, client JCL
that names the library and an APF entry are written once. The price is that
two releases cannot be installed side by side: an upgrade replaces what is
there. There is no way back to the previous release through SMP: a release
deletes its predecessor, and SMP refuses a #cmd("RESTORE") of a function that
deletes another one, before the accept job has run and after it
(@ug-remove-why). A copy of the load library that you take before the upgrade
is a way back (@ug-upgrade-save). Only a first install, which deletes nothing,
can be taken out again with #cmd("RESTORE"), until you submit the accept job
(@ug-install-accept). To take UFSD out of the system, follow @ug-remove.

An upgrade from a release 1.x has steps of its own, because the server mounts
disks of format 2 only from release 2.0.0 on. @ug-upgrade walks it, from the
stop of the old server to the way back. This chapter has the install job and the
other starting points of an upgrade. An upgrade from release 2.0.0 is the
install job and nothing more (@ug-install-from200).

== What Is in the Package <ug-install-files>

#idx("package", "contents")
The package #cmd("ufsd-2.1.0-dist.zip") (or #cmd("ufsd-2.1.0-dist.tar.gz")) has
six files. In their names, 2.1.0 is the release. (A package before 1.5.3 had
five files, without the accept job, and its install job also accepted.)

#tab(caption: [The files of the installation package])[
  #table(columns: (2.7in, 1fr),
    [File], [What it is],
    [#cmd("README.md")], [The installation guide as a text file.],
    [#cmd("ufsd-2.1.0-load.xmit")], [The six load modules, in a form that
      TSO RECEIVE reads.],
    [#cmd("ufsd-2.1.0-samplib.xmit")], [The sample library: two
      procedures, a configuration pattern, a format job, a check job and a job that
      converts a disk of format 1.],
    [#cmd("ufsd-2.1.0-alloc.jcl")], [Allocates the data sets SMP installs
      into. Run once.],
    [#cmd("ufsd-2.1.0-inst.jcl")], [The job #cmd("UFSDINS"): receives both
      XMIT files and applies the SYSMOD. Can be repeated.],
    [#cmd("ufsd-2.1.0-accept.jcl")], [The job #cmd("UFSDACC"): accepts the
      SYSMOD and scratches the staging library. You submit it when you have
      tried the product (@ug-install-accept).],
  )
]

The load modules are #cmd("UFSD"), #cmd("UFSDSVC"), #cmd("UFSDCLNP"),
#cmd("UFSFMT"), #cmd("UFSFSCK") and #cmd("UFSMIGR"). (The module #cmd("UFSDSSIR") of the
releases before 2.0.0 is gone: the SVC routine #cmd("UFSDSVC") takes its place,
@ug-install-svc.) When the installation is done, they are here:

#deflist(width: 1.6in,
  [#cmd("UFSD.LINKLIB")], [The load modules. The #cmd("STEPLIB") points here.],
  [#cmd("UFSD.SAMPLIB")], [The patterns that you copy in @ug-install-proc.],
  [#cmd("UFSD.AUFSDLOD")], [The distribution library of SMP. The accept job
    fills it, and until then it is empty on a first install. A later PTF can
    be restored to the level in it. It is not a way back to the previous
    release (@ug-remove-why).],
)

The fourth file of the release, #cmd("ufsd-2.1.0-lib.tar.gz"), is not part of
the package and is not needed to install UFSD. It holds #cmd("libufs") and
its headers for programs that want to use UFSD (@ug-libufs-get).

=== The DD Name of the Load Library <ug-install-ddname>

#idx("UFSLINK")
#idx("DD name", "load library")
SMP does not record data set names. It records the DD name that it installed a
module through. For #cmd("UFSD.LINKLIB") that name is #cmd("UFSLINK") from
release 2.0.0 on, and the messages show it (#cmd("LIBRARY=UFSLINK")). Releases
1.x used #cmd("LINKLIB"), which the SMP procedures use for
#cmd("SYS1.LINKLIB"): an SMP run with those procedures and no statement of its
own acted on the system library.

The jobs of the release carry the statements that they need, and need no change
for this. A job of your own that changes the installed modules of release 2.0.0 or later,
a #cmd("RESTORE") for example, needs this statement:

#screen(```
//HMASMP.UFSLINK  DD  DISP=SHR,DSN=UFSD.LINKLIB
```)

Without it SMP stops with #cmd("UFSLINK DDCARD MISSING").

== What You Need <ug-install-prereq>

#idx("prerequisites")
- MVS 3.8j running on Hercules, with SMP 4 in working order: the
  procedures #cmd("SMPREC") and #cmd("SMPAPP") and the #cmd("SYS1.SMP*") data
  sets. They are there on TK4-, TK5 and MVS/CE as delivered.
- A user ID that may submit jobs, change a procedure library of the started
  tasks and change a PARMLIB.
- A way to send a file to the host in binary (@ug-install-upload).
- About 15 cylinders of disk space for the data sets of the product.

=== Authority <ug-install-auth>

#idx("authorization")
#idx("APF")
UFSD enters supervisor state and works in key-0 common storage, so it must
run authorised. There are two ways to get that. Only UFSD and UFSDCLNP need
this. The programs that use UFSD as clients need no authority from release
2.0.0 (@ug-libufs-auth).

*Through RAKF.* UFSD asks for authority itself at the start. The request is
the SVC 244, which RAKF supplies. TK4- and TK5 have RAKF, so UFSD needs no
other setup there. The start shows #cmd("UFSD007I AUTHORIZED BY SVC (MODULE KEY 8)").

*Through the APF list.* Add #cmd("UFSD.LINKLIB") to
#cmd("SYS1.PARMLIB(IEAAPF00)"). MVS 3.8j reads the APF list at the IPL only,
so the entry costs one IPL. The name of the library does not change in
later releases, so it costs only that one. The start shows
#cmd("UFSD007I AUTHORIZED BY LIBRARY (MODULE KEY 0)").

If neither way is open, the start ends with this message, even after a clean
installation:

#screen(```
UFSD091E APF SETUP FAILED RC=n (STEPLIB NOT APF AUTHORIZED?)
```)

Settle the question before you start UFSD for the first time.

#note[The release 1.5.0 was tested on the RAKF route. A start from an
APF-authorised library was not run for this release, and neither was the
change of the APF list on MVS/CE.]

== Sending the Two XMIT Files <ug-install-upload>

#idx("upload")
Both XMIT files are EBCDIC NETDATA streams. Send them in binary: no
translation between ASCII and EBCDIC, no conversion of line ends. They go
into sequential data sets with #cmd("RECFM=FB"), #cmd("LRECL=80") and
#cmd("BLKSIZE=3120").

You choose the names of the data sets. The install job names them in its
own #cmd("RECEIVE") commands (@ug-install-job). This book uses
#cmd("IBMUSER.UFSD.LOAD.XMIT") and #cmd("IBMUSER.UFSD.SAMP.XMIT").

Some ways to send need a data set that already exists. Where this book says
_pre-allocate_, allocate both as #cmd("DSORG=PS"), #cmd("RECFM=FB"),
#cmd("LRECL=80") and #cmd("BLKSIZE=3120"), with a primary of about 50
tracks and a secondary of 20 (TSO or ISPF 3.2). Use one of these ways:

#deflist(width: 1.6in,
  [FTPD (mvslovers/ftpd), port 2121, no pre-allocation],
  [Log in, switch to binary and put each file. FTPD creates the data set.
   A #cmd("quote site") is accepted, but its parameters are ignored.],
  [mvsMF with zowe, pre-allocate],
  [#cmd("zowe zos-files upload file-to-data-set") with the option
   #cmd("--binary"), once for each file.],
  [Another FTP server, pre-allocate],
  [Switch to binary and put each file into the existing data set. The
   #cmd("SITE") keywords for data set attributes differ between the TCP/IP
   stacks of MVS 3.8j and are not the z/OS ones, so pre-allocating is the safe
   way.],
  [#cmd("IND$FILE") of a 3270 emulator, no pre-allocation],
  [Use the file transfer of the emulator in binary mode, with the attributes
   above. The syntax of the options depends on the emulator.],
)

An example with the FTPD of the project:

#screen(```
ftp -P 2121 your-mvs-host
> binary
> put ufsd-2.1.0-load.xmit    'IBMUSER.UFSD.LOAD.XMIT'
> put ufsd-2.1.0-samplib.xmit 'IBMUSER.UFSD.SAMP.XMIT'
> quit
```)

If a file arrives in text mode, the install job fails later with an
S106 abend (@ug-install-trouble).

== Allocating the Product Data Sets <ug-install-alloc>

#idx("alloc.jcl")
Open #cmd("ufsd-2.1.0-alloc.jcl"). The job allocates its two libraries on
volumes that you name, and not on the volume that #cmd("SYSDA") would pick. The
volumes are two parameters on the #cmd("PROC") statement of the job:

#tab(caption: [The volumes of the allocation job])[
  #table(columns: (1in, 1fr, 1in),
    [Parameter], [Volume of], [Default],
    [#cmd("TGTVOL")], [#cmd("UFSD.LINKLIB"), the library that SMP installs
      into], [#cmd("MVSRES")],
    [#cmd("DLBVOL")], [#cmd("UFSD.AUFSDLOD"), the distribution library that the
      accept job fills], [#cmd("SMP000")],
  )
]

#idx("TGTVOL")
#idx("DLBVOL")
The defaults are the volumes of an MVS/CE system. *On TK5 write
#cmd("TGTVOL=TK5RES") and #cmd("DLBVOL=TK5DLB")*, on the #cmd("PROC") statement
or on the #cmd("EXEC ALLOC") statement:

#screen(```
//SMPALLOC PROC TGTVOL=TK5RES,DLBVOL=TK5DLB
```)

#idx("IEF238D")
A volume that is not mounted does not fail the job, it holds it. The console
shows the request, and the job waits:

#screen(```
IEF238D UFSDALC - REPLY DEVICE NAME OR 'CANCEL'.
```)

Reply #cmd("CANCEL") with the number of the request, correct the volume and
submit the job again. If #cmd("SYS1.PARMLIB(IEAAPF00)") already has an entry for
a library of this product, set #cmd("TGTVOL") to the volume of that entry: the
entry names a data set and a volume, and a library of the same name on another
volume is not authorised. The job does not read the list.

Apart from the volumes and the space there is nothing to change. The job has two
steps. #cmd("CHECK") looks for both libraries in the catalog. On a first run it
prints #cmd("IDC3012I ENTRY ... NOT FOUND") for both, which is the wanted
answer. #cmd("ALLOC") then creates #cmd("UFSD.LINKLIB") and
#cmd("UFSD.AUFSDLOD") and nothing else. The libraries that the next step
receives into are not allocated here, on purpose: TSO RECEIVE creates its own
target and refuses to merge into an existing data set. Both steps end with
#cmd("COND CODE 0000").

#note[Run this job once for the life of the system, not once for each
release. The names carry no version, so a later upgrade finds both data sets
and skips this step. On a second run the step #cmd("CHECK") ends with return
code 8, the step #cmd("ALLOC") does not run, and nothing is allocated. The job
has no DELETE step on purpose: #cmd("UFSD.AUFSDLOD") holds the accepted copy of
every module, and a re-run that scratched it would leave the SMP records
describing an installation that is no longer there. To start over, remove the
SYSMOD first (@ug-remove).]

== Running the Install Job <ug-install-job>

#idx("inst.jcl")
Open #cmd("ufsd-2.1.0-inst.jcl") and replace the two placeholder data set
names with the names you sent in @ug-install-upload:

#screen(```
  RECEIVE INDSN('CHANGE.ME.UFSDLOAD') -      <- IBMUSER.UFSD.LOAD.XMIT
  RECEIVE INDSN('CHANGE.ME.SAMPLIB') -       <- IBMUSER.UFSD.SAMP.XMIT
```)

On TK5 these are the only lines to change. On MVS/CE, TSO RECEIVE also needs
a volume to allocate on. Add a #cmd("VOLUME()") operand to both
#cmd("RECEIVE") commands (the steps #cmd("RECV1") and #cmd("RECV2")),
#cmd("PUB000") on a stock MVS/CE or another volume of yours:

#screen(```
  RECEIVE INDSN('IBMUSER.UFSD.LOAD.XMIT') -
    DATASET('UFSD.UFSDLOAD') -
    VOLUME('PUB000')
```)

Submit the job. It has six steps, and each runs only if the one before it
ended well, so the job stops at the first failure. It ends after the
#cmd("APPLY"): the SYSMOD is applied and not accepted. The accept is a job of
its own (@ug-install-accept).

#tab(caption: [The steps of the install job])[
  #table(columns: (1.1in, 1fr),
    [Step], [What it does],
    [#cmd("DELOLD")], [Scratches the targets of the RECEIVE, so that the job
      can be run again.],
    [#cmd("RECV1")], [Receives the load XMIT into #cmd("UFSD.UFSDLOAD"), a
      staging library.],
    [#cmd("RECV2")], [Receives the samplib XMIT into #cmd("UFSD.SAMPLIB").],
    [#cmd("RECV")], [Receives the SYSMOD into the SMP inventory. The SYSMOD
      is inline in the job; there is no third file.],
    [#cmd("APPLYCHK")], [A dry run. The #cmd("APPLY") runs only if this one
      ends with RC 0.],
    [#cmd("APPLY")], [Copies the load modules into #cmd("UFSD.LINKLIB").],
  )
]

=== What a Good Run Looks Like <ug-install-good>

On a new installation, every step ends with #cmd("COND CODE 0000"). In an
upgrade the #cmd("APPLY") ends with 4 and so does the job
(@ug-install-from153). The one exception is
an upgrade over a release that was never accepted, 2.0.0 or a release candidate
(@ug-install-from200, @ug-install-fromrc1). In the SMP
output of the #cmd("APPLY") step, #cmd("HMA2380") appears once for each module
and the step ends with return code 0:

#screen(raw(read("../ex/ug-install/apply-new.txt")))

The step then prints more reports; the screen shows the first. The status
lines #cmd("DELETED") of the screen (the ids of release 2.0.0, of every release
1.5.x and of the release candidates 2.0.0-rc1 and 2.0.0-rc2)
also appear on a new installation, because the SYSMOD names those ids in its
#cmd("DELETE") operand. The
#cmd("ACCEPT") step of the accept job has the same messages for the library
#cmd("AUFSDLOD") (@ug-install-accept).

In an upgrade, the element reports that follow can show #cmd("NOT SEL") next
to the line #cmd("DELETED"). That is normal. What shows that the upgrade
happened is the pair #cmd("HMA2240") and #cmd("HMA2380") for each module (see
@ug-install-from153). A #cmd("NOT SEL") in place of #cmd("HMA2380") is the
failure described in @ug-install-verify.

SMP copies the modules and does not link them again, so the link attributes
(among them AC(1)) are exactly those of the build.

=== List the Members <ug-install-verify>

#idx("verification")
The return codes show that the job ran. They do not show that the work
happened: SMP names the library by its ddname, and a ddname says nothing
about the data set behind it. An installation that owns none of its
elements ends with RC 00 in every step and an empty library. So list the
members, and take that as the result. ISPF 3.4 does it, or submit this job
with the volume serial of the library in place of #var("volser"):

#screen(```
//UFSDLIST JOB (SYS),'UFSD MEMBERS',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//LIST    EXEC PGM=IEHLIST
//SYSPRINT DD  SYSOUT=*
//DD1      DD  DISP=SHR,DSN=UFSD.LINKLIB
//SYSIN    DD  *
 LISTPDS DSNAME=UFSD.LINKLIB,VOL=SYSDA=volser
/*
//
```)

The volume serial is in the message #cmd("IEF285I ... VOL SER NOS=") of the
allocation job, or in ISPF 3.4. The job lists the directory:

#screen(raw(read("../ex/ug-install/members.txt")))

The members #cmd("UFSD"), #cmd("UFSDSVC"), #cmd("UFSDCLNP"), #cmd("UFSFMT"),
#cmd("UFSFSCK") and #cmd("UFSMIGR") must all be there. The first number behind each
name is the place of the member on the volume and differs from library to library.

If the list is empty although the job said success, the #cmd("APPLY") printed
#cmd("NOT SEL") instead of #cmd("HMA2380"). Another SYSMOD owns the module
names in the SMP inventory. A release deletes only the FMIDs of its
#cmd("DELETE") list (for 2.1.0: #cmd("TUFS200") of release 2.0.0,
#cmd("TUFS154") to #cmd("TUFS150"), and #cmd("TUFS2R1") and #cmd("TUFS2R2") of
the release candidates 2.0.0-rc1 and 2.0.0-rc2), so the owner
goes away with the installation only if you come from one of them. The usual
cause is a skipped release (@ug-install-upgrade).
The command #cmd("LIST CDS MOD(UFSD) .") names the owner. The UCLIN job of the
fallback in the removal chapter (@ug-remove-uclin) removes it.

=== If the APPLY Failed and the Library Is Empty <ug-install-applyfail>

#idx("APPLY", "failed")
#idx("upgrade", "failed APPLY")
#idx("REJECT", "after a failed APPLY")
#idx("HMA2382")
#idx("S806")
This was measured with release 2.0.0, whose FMID is #cmd("TUFS200"), and the
screens below are from that run. With 2.1.0 the release being installed is
#cmd("TUFS210"): read #cmd("TUFS210") for #cmd("TUFS200") in them.

In an upgrade the #cmd("APPLY") deletes the modules of the old release before
it copies the new ones. If the copy fails, the step ends with return code 12,
#cmd("UFSD.LINKLIB") is empty and the server cannot be started. The SMP output
of the step shows the deletes (#cmd("HMA2240")) and then one #cmd("HMA2382")
for each of the six modules:

#screen(raw(read("../ex/ug-install/apply-failed.txt")))

This screen is from an upgrade from 1.5.4. Over 2.0.0-rc2 there are six lines
#cmd("HMA2240"), for #cmd("UFSLINK"), and #cmd("HMA3022") names
#cmd("TUFS2R2") in place of #cmd("TUFS154").

You recognise the state by this:

- The step #cmd("APPLY") of the install job ends with #cmd("COND CODE 0012").
- #cmd("UFSD.LINKLIB") has no member (@ug-install-verify).
- #cmd("/S UFSD") ends with the abend S806:

  #screen(raw(read("../ex/ug-install/start-failed.txt")))

- #cmd("LIST CDS SYSMOD(TUFS210) .") shows
  #cmd("STATUS = REC  APP  ERR"). The #cmd("APP") does not mean that anything
  is installed.

Submitting the install job again does not help: its step #cmd("RECV") ends with
return code 8 (#cmd("HMA3862 ** SYSMOD TUFS210 ALREADY RECEIVED")), and
#cmd("APPLY") does not run. It does no harm either. #cmd("RESTORE") is not a way
out, although the header of the install job names it for an applied function:
SMP refuses it with #cmd("HMA2452"), because the function deletes others.
#cmd("REJECT") does work in this state. What @ug-remove-why says about it is
about an #cmd("APPLY") that succeeded.

#note[*A defect* (mbt\#407): *Do not submit the accept job in this state.* Its
step #cmd("GUARD") does not stop it, although the header of the job says that it
stops after an #cmd("APPLY") that ended with 8 or 12. The #cmd("ACCEPT") can end
with return code 12 after it has deleted the accepted modules of the old release
from #cmd("UFSD.AUFSDLOD"). After a second run of the install job it can end
with return code 0, and #cmd("UFSD.LINKLIB") is still empty.]

*The way back* was the same over both predecessors it was run with, 1.5.4 and
2.0.0-rc2. It has not been run over 2.0.0. Leave UFSD stopped. Look for
the cause of the failed copy and remove it: the #cmd("IEBCOPY") messages of the
#cmd("APPLY") step, under the DD name #cmd("COPPRINT"), name it. The staging
library #cmd("UFSD.UFSDLOAD") needs no repair, because the install job scratches
it and receives it again. The two data sets that you sent to MVS must still
exist\; if not, send the files again (@ug-install-upload).

+ Take the SYSMOD out of the #cmd("SMPPTS"):

  #screen(```
  //UFSDREJ  JOB (SYS),'UFSD REJECT',
  //             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
  //             REGION=4096K
  //REJECT  EXEC SMPAPP
  //SMPCNTL  DD  *
   REJECT SELECT(TUFS210) .
  /*
  //
  ```)

  The job ends with #cmd("COND CODE 0000"). This is the run with 2.0.0:

  #screen(raw(read("../ex/ug-install/reject-failed.txt")))

  If it ends with 12 and
  #cmd("HMA2462 ** SYSMOD TUFS200 NOT FOUND ON SMPPTS LIBRARY"), the accept job
  has run in this state and accepted the SYSMOD. Go on with step 2.
+ Submit the install job again, with the same changes as the first time
  (@ug-install-job). The steps up to #cmd("APPLYCHK") end with 0. The
  #cmd("APPLY") ended with 0 over 2.0.0-rc2, and with 4 over 1.5.4
  (#cmd("HMA2461"), as in any upgrade from it). It prints #cmd("HMA2380") for
  each of the six modules.
+ List the members of #cmd("UFSD.LINKLIB") (@ug-install-verify). All six
  modules must be there.

Then go on as after any install job: after an upgrade from 1.x the new disks and
the member, if you have not made them yet (@ug-upgrade-format), the start (@ug-install-start) and, when
you have tried the release, the accept job (@ug-install-accept). Submit the
accept job also if it ran in the failed state.

*What was measured.* The way back was run on TK5 test containers with a package
of release 2.0.0, over 1.5.4 (installed and accepted) and over 2.0.0-rc2
(installed, not accepted). The copy was made to fail with a staging library that
#cmd("IEBCOPY") could not read. The accept job in the failed state was run over
both after a second run of the install job, and over 1.5.4 also at once. Not
measured: over 2.0.0, MVS/CE, an #cmd("APPLY") step that ends with an abend or is cancelled,
a full #cmd("UFSD.LINKLIB"), a new installation, and the conversion of old disks
after the way back.

== Procedures and Configuration <ug-install-proc>

#idx("procedure")
#idx("PARMLIB")
SMP does not touch your procedure library or your PARMLIB. The product owns
the patterns, and your system owns the copies. If SMP owned the running
procedure, every change you made to it would be replaced by the next update.
So this step is yours, and it is the one place where you must read what you
copy.

Copy these members from #cmd("UFSD.SAMPLIB"):

#tab(caption: [The members of the sample library])[
  #table(columns: (1.2in, 1.9in, 1fr),
    [Member], [Copy it to], [Change],
    [#cmd("UFSD")], [a procedure library in the started-task concatenation],
      [Usually nothing: #cmd("STEPLIB") names #cmd("UFSD.LINKLIB").],
    [#cmd("UFSDCLNP")], [the same procedure library], [Likewise.],
    [#cmd("UFSDPRM0")], [a PARMLIB], [Yes, see below.],
    [#cmd("UFSFMT")], [wherever you keep JCL; it is a job, not a procedure],
      [The data set name and the size (@ug-disks).],
    [#cmd("UFSFSCK")], [wherever you keep JCL; it is a job, not a procedure],
      [The data set name (@ug-recover-f2).],
    [#cmd("UFSMIGR")], [wherever you keep JCL; it is a job, not a procedure],
      [The data set names, and the numbers and names of the users. Only for an
        upgrade that has disks of format 1 (@ug-disks-migr).],
  )
]

A procedure library of the started tasks is, for example,
#cmd("SYS2.PROCLIB"). Look at the master JCL of your system if you are not
sure which libraries the started tasks search.

=== Which PARMLIB <ug-install-parmlib>

The procedure #cmd("UFSD") has two symbolic parameters. #cmd("D") names the
PARMLIB and defaults to #cmd("SYS2.PARMLIB"). #cmd("M") names the member and
defaults to #cmd("UFSDPRM0"). A second configuration can live next to the
first as another member, chosen with #cmd("M=").

On TK5 the data set #cmd("SYS2.PARMLIB") does not exist. Put the member in
#cmd("SYS1.PARMLIB") and either change the #cmd("D=") in your copy of the
procedure or override it when you start:

#screen(```
/S UFSD,D='SYS1.PARMLIB'
```)

On MVS/CE the default is expected to be right, because #cmd("SYS2.PARMLIB")
exists there. That was not checked on a running MVS/CE for this release.

=== Edit UFSDPRM0 <ug-install-prm>

The member that comes with UFSD is a pattern, not a working configuration.
It names data sets of the development system. Every data set named in a
#cmd("ROOT") or #cmd("MOUNT") statement must exist and be formatted before
UFSD starts. UFSD does not allocate or format one. The pattern reads as
follows. This copy is abridged: the member in #cmd("UFSD.SAMPLIB") has two
more #cmd("MOUNT") statements for the home directories #cmd("MVSCE01") and
#cmd("MVSCE02"), a commented-out #cmd("MOUNT") for #cmd("UFSD.ARCHIVE"), and
comments.

#screen(```
ROOT     DSN(UFSD.ROOT)

MOUNT    DSN(HTTPD.WEBROOT.UFS)  PATH(/www)          MODE(RO)
MOUNT    DSN(IBMUSER.UFSHOME)    PATH(/u/ibmuser)    MODE(RW) OWNER(IBMUSER)
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)
```)

Remove every #cmd("MOUNT") statement whose data set you will not create,
or turn it into a comment with a #cmd("#") in the first non-blank column.
The statements are described in @ug-config.

== Creating the Disks <ug-install-disks>

Each mounted file system is one data set that holds a formatted image. You
need at least the data set of the root before the first start. @ug-disks
describes how to size, allocate and format them with the job
#cmd("UFSD.SAMPLIB(UFSFMT)"). Every disk, the root too, must be of format 2
(@ug-install-format2).

== Access to the Disks <ug-install-rakf>

#idx("RAKF", "data set rules")
#idx("IEC150I 913-38")
#idx("RAKF000A")
UFSD opens every data set that it mounts for update, also one that it mounts
read only. So the user under which UFSD runs needs #cmd("UPDATE") access to
each of them. Without it the mount fails, and the server starts without that
file system. A root that cannot be mounted ends the start
(#cmd("UFSD061E")). On the console the refusal looks like this:

#screen(raw(read("../ex/ug-install/rakf-refused.txt")))

*Under which user UFSD runs* depends on the user table of RAKF. If the table
has no user with the name of the procedure, UFSD runs under the default account
of the started tasks, and the start shows
#cmd("RAKF0010I STC name STARTED USING DEFAULT STC ACCOUNT") with the name of
the procedure.

On the system that was tried, a UFSD under the default account needed no rule
for its disks, because RAKF gives that account the OPERATIONS authority. The
account reaches more data sets than the user #cmd("UFSD"), so it is not a
setup to prefer.

*TK5 Update 6 has a user #cmd("UFSD")*, so there the message does not appear
and UFSD runs under that user. Of the data sets that hold disks, the tables of
TK5 Update 6 let it update these:

- the data sets whose first qualifier is #cmd("UFSD"), for example
  #cmd("UFSD.ROOT") and #cmd("UFSD.SCRATCH"), because RAKF lets a user work
  with the data sets under its own user ID;
- the data sets #cmd("HTTPD.*"), by a rule of TK5.

Every other disk needs a rule of its own, a home disk
#cmd("HERC01.UFSHOME") for example. Make the rule with the RAKF commands, not by
editing #cmd("SYS1.SECURE.CNTL(PROFILES)"). RAKF has them from 2.0.0 on\; TK5
Update 6 has RAKF 2.1.1.

#idx("ADDSD")#idx("PERMIT")#idx("LISTP")#idx("RDELETE")
Run the commands in a TSO batch job of a user with the SPECIAL authority who is
in the group #cmd("RAKFADM"), #cmd("HERC01") on TK5 for example:

#screen(```
//UFSRULE  JOB (1),'UFSD RULE',CLASS=A,MSGCLASS=H,GROUP=RAKFADM
//TSO      EXEC PGM=IKJEFT01,DYNAMNBR=20
//SYSPRINT DD SYSOUT=*
//SYSTERM  DD SYSOUT=*
//SYSIN    DD DUMMY
//SYSTSPRT DD SYSOUT=*
//SYSTSIN  DD *
ADDSD HERC01.UFSHOME UACC(NONE)
PERMIT HERC01.UFSHOME ID(ADMIN) ACCESS(ALTER)
PERMIT HERC01.UFSHOME ID(UFSD) ACCESS(UPDATE)
/*
```)

The answers:

#screen(raw(read("../ex/ug-install/rakf-rule-commands.txt")))

The commands change the table on disk. Make RAKF read it again with
#cmd("S RAKFPROF"), then stop and start UFSD:

#screen(```
/S RAKFPROF
/P UFSD
/S UFSD
```)

After the reload #cmd("LISTP HERC01") shows the rule. It needs APF
authorization: where it is not in the table of authorized TSO commands it ends
with the abend S047 (see the documentation of RAKF). To remove the rule, run
#cmd("RDELETE HERC01.UFSHOME CLASS(DATASET)") and reload.

The table then has these lines. The user or group starts in column 53, the
access in column 61:

#screen(raw(read("../ex/ug-install/rakf-rule.txt")))

The rule takes the place of the rule #cmd("DATASET *") for the data sets that
it covers. The third line is the one for UFSD, and the second gives the group
#cmd("ADMIN") what #cmd("DATASET *") gives it on TK5.

#idx("RAKF", "read access to a disk")
*The first line is stricter than #cmd("DATASET *")*, which gives everybody
#cmd("READ") on TK5. Whoever may read the data set can read every file on it
with a batch job, whatever the permission bits of the files say, because such a
job does not go through UFSD. UFSD needs no #cmd("READ") for everybody.

The disks under #cmd("UFSD.*") and #cmd("HTTPD.*") need no new rule, but on
TK5 Update 6 everybody may read them, and with them every file on them.

*On an older RAKF*, TK5 before Update 6 for example, there are no such commands.
Write the lines into the member yourself, then run #cmd("S RAKFPROF") and read
the console before the next IPL. A table that RAKF rejects is not loaded.

#idx("RAKF", "rule without an asterisk")
*On TK5 Update 6, a name without #cmd("*") covers every data set whose name
begins with it.* The rule for #cmd("HERC01.UFSHOME") also lets UFSD update
#cmd("HERC01.UFSHOME2"), but not #cmd("HERC01.HOME2"): the refusal above was
taken from that run. A longer name wins. With a second rule, for
#cmd("HERC01.UFSHOME2"), that has no line for #cmd("UFSD"), UFSD is refused on
that disk, although the rule for #cmd("HERC01.UFSHOME") covers it too.

== Starting UFSD and Checking the Start <ug-install-start>

#idx("start")
Start UFSD from the console:

#screen(```
/S UFSD                      default member (UFSDPRM0)
/S UFSD,M=UFSDPRM1           another member
/S UFSD,D='SYS1.PARMLIB'     another PARMLIB, needed on TK5
```)

A start that went well ends with #cmd("UFSD001I ... READY"). The set of
lines depends on your configuration. This is the console of a system with
six file systems:

#screen(raw(read("../ex/ug-ops/start.txt")))

Two lines identify the build. #cmd("UFSD000I") gives the version and the
commit the module was built from. #cmd("UFSD005I") gives the version of
LIBC/370 (libc370) it was linked with. Quote both in a bug report. A build
made from a changed working tree marks its hash with #cmd("-DIRTY") and
adds #cmd("UFSD006W")\; a released build never does.

The root is shown as #cmd("(ROOT)") and not as #cmd("RW") or #cmd("RO"). It is
mounted for writing only as long as UFSD needs to create the mount-point
directories, and then it is switched to read only, before the first client
can reach it. #cmd("UFSD040I") is only a count. For the state of each file
system use #cmd("/F UFSD,MOUNT LIST") (@ug-ops-mount).

The complete order of the messages of a start is in @ug-ops-start.

== Accepting the SYSMOD <ug-install-accept>

#idx("ACCEPT")#idx("UFSDACC")#idx("accept job")
The install job does not accept the SYSMOD. #cmd("ACCEPT") is the point without
a way back: SMP refuses #cmd("RESTORE") and #cmd("REJECT") for an accepted
function (@ug-remove-why). The decision is yours, so the accept job is a job of
its own. Start the server and try it (@ug-install-start), then submit
#cmd("ufsd-2.1.0-accept.jcl"). Nothing in it needs editing, because it names
the same data sets as the install job.

#tab(caption: [The steps of the accept job])[
  #table(columns: (1.1in, 1fr),
    [Step], [What it does],
    [#cmd("GUARD")], [#cmd("LIST CDS SYSMOD()") of the FMID. Ends with RC 0
      when the function is applied, with RC 4 when it is not. Only RC 0 goes
      on.],
    [#cmd("ACCEPT")], [Copies the six modules into #cmd("UFSD.AUFSDLOD") and
      makes this level the base that the #cmd("RESTORE") of a later PTF returns
      to.],
    [#cmd("CLEANUP")], [Scratches the staging library
      #cmd("UFSD.UFSDLOAD"). It runs only when #cmd("GUARD") and
      #cmd("ACCEPT") both ended with RC 0.],
  )
]

#screen(raw(read("../ex/ug-install/accept.txt")))

The screen shows the #cmd("ACCEPT") step. The job ends with #cmd("COND CODE 0000").

#note[*A defect* (mbt\#407): #cmd("GUARD") does not stop the accept job after an
#cmd("APPLY") that failed in the copy. List the members of
#cmd("UFSD.LINKLIB") before you submit it (@ug-install-applyfail).]

What the system looks like between the two jobs, and after the second:

#tab(caption: [The state after each job])[
  #table(columns: (1.9in, 1fr, 1fr),
    [], [After #cmd("UFSDINS")], [After #cmd("UFSDACC")],
    [Job end], [First install: 0000. Upgrade: 0004 (#cmd("HMA2461")). Over a
      release that was never accepted: 0000 (@ug-install-from200,
      @ug-install-fromrc1).],
      [0000.],
    [FMID in the target zone (CDS)], [#cmd("REC APP")], [#cmd("REC APP ACC")],
    [FMID in the distribution zone (ACDS)], [not found],
      [#cmd("REC APP ACC RGN")],
    [Previous release (upgrade)], [CDS: only the mark #cmd("DELBY"). ACDS:
      still #cmd("REC APP ACC RGN"), but nothing for a release that was never
      accepted, 2.0.0 or a release candidate (@ug-install-from200,
      @ug-install-fromrc1).], [The mark, in both zones.],
    [#cmd("UFSD.AUFSDLOD")], [First install: empty. Upgrade: the modules of
      the last accepted release; empty if there was none.], [The new modules.],
    [#cmd("UFSD.UFSDLOAD")], [present], [scratched],
  )
]

This is the entry of the FMID in the target zone after the install job, and
after the accept job:

#screen(raw(read("../ex/ug-install/list-tufs210-applied.txt")))

#screen(raw(read("../ex/ug-install/list-tufs210-accepted.txt")))

The same #cmd("LIST") against the distribution zone (#cmd("LIST ACDS")) shows
the function as #cmd("REC APP ACC RGN") after the accept job, and finds nothing
before it.

Until the accept job has run, the staging library is on the system, and
#cmd("RESTORE") works on a first install: it deletes the six modules from
#cmd("UFSD.LINKLIB") and takes the FMID out of the target zone. After an upgrade
it does not work, because SMP refuses to restore a function that deletes
another one, whether the accept job has run or not (@ug-remove-why). After a
#cmd("RESTORE") the accept job does not run: #cmd("GUARD") ends with RC 4, the
step #cmd("NOTAPPL") ends with RC 8 so that the step #cmd("ACCEPT") does not run,
and nothing is accepted or scratched. Run the install job again first. A
#cmd("RESTORE") leaves the marks of the ids of the #cmd("DELETE") list in the
target zone, so a #cmd("RESTORE") after that second install is refused as in an
upgrade (@ug-remove-why).

*A second run of the accept job* ends at the step #cmd("ACCEPT") with
#cmd("JCL ERROR"). #cmd("GUARD") runs first and ends with RC 0, because the
function is still in the target zone. The first run scratched the staging
library, and the #cmd("ACCEPT") step names it:
#cmd("IEF212I UFSDACC HMASMP ACCEPT UFSDLOAD - DATA SET NOT FOUND").
#cmd("ACCEPT") and #cmd("CLEANUP") do not run, and #cmd("GUARD") only lists, so
the second run changes nothing.

Check, after the accept job, that #cmd("UFSD.AUFSDLOD") lists the six members
(as in @ug-install-verify), that #cmd("UFSD.UFSDLOAD") is gone, and that the
#cmd("LIST") of the FMID shows #cmd("REC APP ACC").

*What was measured, and with what.* The screens and the statements of this
section were measured on TK5 test containers with a package of release 2.0.0
(FMID #cmd("TUFS200"), #cmd("DELETE(TUFS153,TUFS152,TUFS151,TUFS150)")) built
locally with #cmd("mbt") 3.0.1: a first install, an upgrade from 1.5.3 (installed
from its published package), the accept job after both, a second run, a
#cmd("RESTORE") before the accept on a first install, and the accept job after
it. The refusal of #cmd("RESTORE") before the accept was measured on the upgrade.
The UFSD server of the image (1.4.0) was stopped before the libraries were
changed. Not measured: the accept job on MVS/CE, and on a system with more than
one SMP product in the zones.

The #cmd("APPLY") of a first install was also run with the whole #cmd("DELETE")
list of release 2.0.0, and an upgrade from an accepted 1.5.4 (a package built
from the sources of that release) with that list before #cmd("TUFS2R2") joined it.

With the #cmd("DELETE") list of release 2.1.0, a package of 2.1.0 was run on a
TK5 test container: a first install and the accept job, and an upgrade over an
installed 2.0.0, once accepted and once not (@ug-install-from200). The screens
of the #cmd("APPLY") of a first install, of the accept job and of the two
#cmd("LIST") statements of the FMID are from the first of these runs.

== Upgrading from an Earlier Release <ug-install-upgrade>

#idx("upgrade")
The upgrade from a release 1.x as a whole, with the disks, is @ug-upgrade. This
section is about the SMP part of an upgrade to 2.1.0, for every starting point.

Ask SMP first which FMID owns the modules, because a release deletes only the
FMIDs of its #cmd("DELETE") list. Run this under the SMP procedure:

#screen(```
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 LIST CDS  MOD(UFSD) .
 LIST ACDS MOD(UFSD) .
/*
```)

#tab(caption: [What the owner of MOD(UFSD) tells you])[
  #table(columns: (1in, 1fr),
    [Owner], [What to do],
    [#cmd("TUFS200")], [From 2.0.0 (@ug-install-from200).],
    [#cmd("TUFS2R2"), #cmd("TUFS2R1")], [From the release candidate 2.0.0-rc2
      or 2.0.0-rc1 (@ug-install-fromrc1).],
    [#cmd("TUFS154"), #cmd("TUFS153")], [An upgrade from 1.5.4 or 1.5.3. Stop
      UFSD, run the install job, start UFSD.],
    [#cmd("TUFS152")], [From 1.5.2. This release deletes it as well, so the
      upgrade is direct, without 1.5.3 or 1.5.4 first (@ug-install-from15).],
    [#cmd("TUFS151")], [From 1.5.1. Direct as well (@ug-install-from15).],
    [#cmd("TUFS150")], [From 1.5.0. Direct as well (@ug-install-from15).],
    [#cmd("TUFS140")], [From 1.4.0. This release does not delete 1.4.0, so
      read the part for 1.4.0 below.],
    [#cmd("TUFS130")], [From 1.3.0. This release does not delete 1.3.0, so
      read the part for 1.3.0 below.],
    [#cmd("TUFS120")], [From 1.2.x. Read the part for 1.2.x below.],
    [not found], [A new installation, or a system that never had UFSD under
      SMP. For the second case read the part for the system without SMP
      below. Then run the allocation job and the install job. TK5 Update 6 is
      such a system: read @ug-upgrade-tk5.],
  )
]

Every release has an FMID of its own. #cmd("TUFS210"), the FMID of this release
(2.1.0), deletes #cmd("TUFS200") (2.0.0), #cmd("TUFS154") (1.5.4), the FMIDs of
the releases before it in the 1.5.x line (#cmd("TUFS153"), #cmd("TUFS152"),
#cmd("TUFS151") and #cmd("TUFS150")), and #cmd("TUFS2R1") and #cmd("TUFS2R2"),
the FMIDs of the release candidates 2.0.0-rc1 and 2.0.0-rc2. There is no release
1.6.0 and no release 1.7.0: what was planned for them ships with 2.0.0. An owner
of #cmd("MOD(UFSD)") that is not in that list (1.4.0 and older) stays, and then
SMP installs nothing.

#idx("ufs_rmdir")
*The upgrade does not repair a directory that an earlier release damaged.*
Up to release 1.5.3, #cmd("ufs_rmdir") of a path that ends in #cmd(".")
returns 0 for an empty directory: it frees the directory and leaves its name in
the parent, and the next new directory can get the same place on disk, so that
two names show one directory. If a file system that is mounted read/write is
empty, the path of its mount point with #cmd("/.") or #cmd("/..") at the end,
such as #cmd("/tmp/."), frees its root directory. Releases from 2.0.0 on refuse
both endings.

=== From 2.0.0 <ug-install-from200>

#idx("upgrade", "from 2.0.0")
#idx("TUFS200")
2.0.0 (#cmd("TUFS200")) installs into #cmd("UFSD.*") through the DD name
#cmd("UFSLINK"), like this release, and this release deletes it. There is nothing
to allocate and no #cmd("STEPLIB") to change. The disks are of format 2 already,
so there is nothing to convert, and the member stays as it is.

+ Stop the clients and then UFSD with #cmd("/P UFSD").
+ Send the two XMIT files and run the install job (@ug-install-upload,
  @ug-install-job).
+ Start UFSD with #cmd("/S UFSD") and read #cmd("UFSD000I"): it must name the
  version and the commit you just installed. Start the clients.
+ When you have tried the release, run the accept job (@ug-install-accept).

This is the #cmd("APPLY") step over a 2.0.0 that was accepted. It ends with
RC 04, and so does the job:

#screen(raw(read("../ex/ug-install/apply-200.txt")))

The element report of the job shows each module as #cmd("APPLIED") under
#cmd("TUFS210"), with a second line below it that reads #cmd("NOT SEL") for the
deleted #cmd("TUFS200"). That line is normal. Over a 2.0.0 that was installed and
never accepted, the #cmd("APPLY") ends with RC 00 and prints no #cmd("HMA2461"),
and the accept job of 2.0.0 is not needed first. Afterwards
#cmd("LIST CDS MOD(UFSD)") names #cmd("TUFS210"). After the accept job,
#cmd("TUFS200") is left as a mark (#cmd("DELBY = TUFS210")) in both zones.

A program that was built with the #cmd("libufs") of 2.0.0 keeps working with
the 2.1.0 server: the structures of #cmd("libufs.h") are unchanged, so it needs
no new build.

Both cases were run on a TK5 test system, over the published package of 2.0.0.
In the accepted case, the 2.1.0 server was started afterwards with the member and
the root disk that 2.0.0 had used, and it mounted the root.

=== After the Upgrade to 2.0.0: the SVC and the Clients <ug-install-svc>

This section and the next three are about what changed with release 2.0.0. They
apply when you come from a release 1.x. A system on 2.0.0 has all of this behind
it.

#idx("upgrade", "SVC")
#idx("recompile")
#idx("relink")
Release 2.0.0 changes how a client reaches UFSD (@ug-intro-how). Three things
follow for an upgrade.

*An SVC number must be free.* UFSD takes the number 238, unless the member
names another one with #cmd("SVC NUMBER()") (@ug-config-svc). It takes the
number when it has mounted everything. A number that something else holds
stops the start with #cmd("UFSD168E"), after the file systems are mounted. Name
a free number in the member and start again. The number is read by the clients
from UFSD, so a client needs no change when the number does.

*The router is gone.* The load module #cmd("UFSDSSIR") is not in release 2.0.0.
The module #cmd("UFSDSVC") takes its place, and UFSD loads it into the common
storage in the same way. It is 2,488 bytes (message #cmd("UFSD035I")).
Install #cmd("UFSD"),
#cmd("UFSDSVC") and #cmd("UFSDCLNP") together, from the same release. The
install job of the release does that. The subsystem name is now #cmd("UFS2").
A server of an earlier release that ended without freeing its storage left a
subsystem entry
#cmd("UFS1"). Neither the start nor #cmd("UFSDCLNP") of 2.0.0 sees it. Free it
with the #cmd("UFSDCLNP") of the old release before the upgrade
(@ug-recover-ssname).

*Every client is compiled again and linked.* A program that was linked with the
library of a release 1.x asks for the subsystem #cmd("UFS1") and finds
nothing, and a program linked with the library of 2.0.0 does the same the other
way round. A mixed pair does nothing but fail at the first call. Compile every
client again with the #cmd("libufs.h") of 2.0.0 and then link it with the
#cmd("libufs.a") of 2.0.0. Linking alone is not enough: #cmd("UFSDLIST") is 200
bytes larger than before, and #cmd("ufs_stat") fills all of it
(@ug-libufs-relink). Put the new UFSD and the new clients into service
together. No program needs authority any more. A program that calls #cmd("clib_apf_setup") can go on doing so.

#note[A build of the development tree that has the SVC transport and not yet the
checks of identity and permissions lets every program on the system send any
request, and so read and write every file. Do not run such a build on a system whose
users you do not trust. Release 2.0.0 has all of them, with the binding of a session
to the address space that opened it (@ug-libufs-who).]

Plan the stop of the old UFSD with the stop of its clients: stop the clients,
stop UFSD (#cmd("P UFSD")), install the release, start UFSD, and start the
rebuilt clients.

=== After the Upgrade to 2.0.0: Large Files and Large Directories <ug-install-large>

#idx("upgrade")
#idx("file size")
Release 2.0.0 follows the double indirect block of an inode. A file can then
grow past the 4.06 MB that releases before 2.0.0 allowed at the block size 4096, and
a directory past the 16 direct blocks that releases before 2.0.0 followed (@ug-intro-limits). Nothing is left to do
after the upgrade: no #cmd("UFSFMT") for this, and no change in the member.

=== After the Upgrade to 2.0.0: Format 2 <ug-install-format2>

#idx("upgrade")
#idx("format 2", "upgrade")
#idx("format 1", "refused")
#idx("UFSD041E")
#idx("UFSFMT", "default format")
Release 2.0.0 mounts disks of format 2 only (@ug-disks-f2). An upgrade changes
nothing on the disks you have, but every disk that a release 1.x made is a
disk of format 1, and UFSD 2.0.0 refuses it, as the root and as a mount
(@ug-config-f1). It reads the disk only to tell what it is, and it never writes
it. The refusal of a root looks like this:

#screen(raw(read("../ex/ug-config/root-f1.txt")))

The root gives #cmd("UFSD041E") and #cmd("UFSD061E"), and the server ends with the
return code 8. A #cmd("MOUNT") statement of the member gives #cmd("UFSD041E") and
#cmd("UFSD123W"), and the server starts without that disk. So the disks of the
member, the root first, must be disks of format 2 before the server of release
2.0.0 is started on them. The message names #cmd("UFSMIGR"), the program that
converts a disk of format 1 to format 2. It is a member of #cmd("UFSD.LINKLIB"), a
batch program that runs without UFSD, and the sample library has a job for it,
#cmd("UFSD.SAMPLIB(UFSMIGR)") (@ug-disks-migr). So the upgrade has one step more
for every disk: format a new data set as format 2 with #cmd("UFSFMT"), convert the
old disk into it, check it with #cmd("UFSFSCK"), and name the new data set in the
member. A disk of format 1 can also be converted on a host, with #cmd("ufsd-utils")
from its release 2.0.0 (@ug-disks-convert-host). Neither way changes the data set of
the old disk.

Two things are new for #cmd("UFSFMT"):

- *#cmd("UFSFMT") writes format 2 unless it is told #cmd("FORMAT 1").* A job
  that formats a new disk and has no #cmd("FORMAT") statement makes a disk of format 2.
  #cmd("OWNER") and #cmd("GROUP") of a job of an earlier release no longer name the
  owner of the root directory: the root directory of a disk of format 2 belongs to
  the numbers #cmd("UID") and #cmd("GID"), which are 0 and 0 when not given, and the
  two names go into the files #cmd("/etc/passwd") and #cmd("/etc/group") that
  #cmd("UFSFMT") writes on the disk (@ug-disks-owner). Add #cmd("UID") and #cmd("GID")
  to give the user the numbers that you want. #cmd("FORMAT 1") still makes
  a disk of format 1, which UFSD 2.0.0 does not mount.
- *The job of the sample library formats format 2.* #cmd("UFSD.SAMPLIB(UFSFMT)")
  of release 2.0.0 has #cmd("BLKSIZE"), #cmd("UID") and #cmd("GID") in its
  #cmd("SYSIN") and a table of space for format 2 in its comments
  (@ug-disks-format). A copy of the job that you made from an earlier release
  is not changed by the upgrade.

Going back is another matter. A release before 2.0.0 does not know format 2. It
refuses a data set of format 2 with #cmd("UFSD044E") and writes nothing to it. A
file system of the member that it refuses is left out, and the server goes on with
the others (#cmd("UFSD123W")). If the refused file system is the root, the server
stops with #cmd("UFSD061E") and the return code 8. Before you run an earlier
release again, take every disk of format 2 out of the member, or the server
that is started does not mount it. Only the releases before 2.0.0 mount a disk of
format 1. There is no tool that converts a disk of format 2 into format 1
(@ug-disks-convert).

=== The Identity and the Permissions of a Session After the Upgrade <ug-install-identity>

#idx("upgrade", "identity")
#idx("upgrade", "permissions")
Release 2.0.0 gives every session an identity (@ug-config-identity), and holds every
call to the permission bits of the files with it (@ug-config-perm). The clients of an
earlier release are authorized programs. A session of such a program is
#cmd("nobody") with no user ID until the program calls #cmd("ufs_setuser"), as it
always did, and the call returns 0 as before. FTPD and mvsMF call it for the user they
serve. What is new:

- *A program that is not authorized can use UFSD,* and it is the user of its
  ACEE. A mount with #cmd("OWNER()") lets it write when its user ID is the owner.
  #cmd("ufs_setuser") from such a program is refused with 84.
- *UFSD reads #cmd("/etc/passwd") and #cmd("/etc/group")* when it starts. A root
  that #cmd("UFSFMT") of release 2.0.0 formatted has them. A root that an earlier
  release formatted, and that was converted to format 2, has them only if somebody put
  them there. Without them every start says #cmd("UFSD177W /ETC/PASSWD NOT FOUND")
  and #cmd("UFSD177W /ETC/GROUP NOT FOUND"). The server starts, and every
  program that is not authorized is #cmd("nobody"), with its user ID as the name of the
  session. To give the users numbers, make the files (@ug-config-idsetup).
- *The files need a place that clients cannot write* (@ug-config-idtrust).
- *The permission bits are checked.* A program that is #cmd("nobody"), because it
  never named a user, is an ordinary user with the uid 65534, and mostly held to the
  bits for the others. A server that made
  files in a directory that was open to every client before, a mount without an
  #cmd("OWNER()"), may now be refused with 72 (EACCES). A new file system has a
  root directory that belongs to the #cmd("UID") and the #cmd("GID") that
  #cmd("UFSFMT") was given, with the mode #cmd("rwxr-xr-x"). Before you start the
  clients, look at the mode and the owner of each directory that they write in. Give
  the directory the bits that the users need, with #cmd("ufs_chmod") and
  #cmd("ufs_chown") (@ug-config-perm has a program for it). The owner of every file on a disk that was
  converted from format 1 is a number from the files of the conversion, or 65534
  for a name that is in none of them (@ug-disks-convert). Look at the owners after the
  conversion, too.

=== From a Release Candidate <ug-install-fromrc1>

#idx("upgrade", "from a release candidate")
#idx("release candidate")
#idx("TUFS2R1")
#idx("TUFS2R2")
The release candidates have FMIDs of their own, #cmd("TUFS2R1") (2.0.0-rc1) and
#cmd("TUFS2R2") (2.0.0-rc2). They install into #cmd("UFSD.*") through the DD
name #cmd("UFSLINK"), like this release, and this release deletes them. There is
nothing to allocate. A candidate mounts disks of format 2 only, so there is
nothing to convert. Stop UFSD with #cmd("/P UFSD"), run the install job
(@ug-install-upload, @ug-install-job) and the accept job (@ug-install-accept),
start UFSD with #cmd("/S UFSD"), and read #cmd("UFSD000I"): it must name the
version and the commit you just installed.

This is the #cmd("APPLY") step over a candidate that was accepted, here
2.0.0-rc1. It ends with RC 04. The screen is from the install of 2.0.0; with
2.1.0 it names #cmd("TUFS210") where it shows #cmd("TUFS200"):

#screen(raw(read("../ex/ug-install/apply-rc1.txt")))

Over 2.0.0-rc2 the lines are the same, and #cmd("HMA2461") names
#cmd("TUFS2R2"). Both #cmd("HMA2240") (the delete) and #cmd("HMA2380") (the
copy) name #cmd("UFSLINK"). The element report of the job shows each module as
#cmd("APPLIED") under #cmd("TUFS210"), with a second line below it that reads
#cmd("NOT SEL") for the deleted candidate. That line is normal.

*A candidate that was installed and never accepted* is upgraded in the same
way. The #cmd("APPLY") then ends with RC 00 and prints no #cmd("HMA2461"). The
accept job of the candidate is not needed first.

Afterwards #cmd("LIST CDS MOD(UFSD)") names #cmd("TUFS210"). After the accept
job, the candidate's FMID is left as a mark (#cmd("DELBY = TUFS210")) in both
zones.

Both cases were run on TK5 test systems, with the published packages of
2.0.0-rc1 and 2.0.0-rc2 and a package of 2.0.0 built from the source of the
release. Running the server on its disks after these upgrades was not part of
the runs.

=== From 1.5.3 or 1.5.4 <ug-install-from153>

An upgrade from 1.5.3 or 1.5.4 is the steps in @ug-install-upload
and @ug-install-job, and the accept job (@ug-install-accept) when you have tried
the new release, and nothing else. The names of the data sets do not
change, and the SYSMOD removes its predecessor itself.

- *Skip the allocation job.* #cmd("UFSD.LINKLIB") and #cmd("UFSD.AUFSDLOD")
  exist already. The job would end with return code 8 and allocate nothing
  (@ug-install-alloc).
- *There is no removal step.* The ways of @ug-remove take UFSD away. They do
  not replace it, and in an upgrade the dummy function would empty and the
  scratch step would delete the data sets that you install into.
- *Install the three modules together.* Since 1.5.1 the free request and
  buffer pools of the server are changed with a double-word compare-and-swap,
  and the anchor in common storage is 152 bytes long instead of 132 (anchor
  version 2). Release 2.0.0 changes the layout again (the anchor is version 3 there,
  with the fields of the SVC at its end), and the rule stays all the same. The router #cmd("UFSDSSIR") of the releases up to
  1.5.4 and #cmd("UFSDCLNP") use the layout, so #cmd("UFSD"), #cmd("UFSDSSIR") and
  #cmd("UFSDCLNP") must come from the same release. A router of 1.5.0 would
  work on a pool head word that the 1.5.1 server no longer maintains. The request queue is also shared by a new rule:
  the router adds a request to one chain with a compare-and-swap, and the
  server takes the whole chain and keeps the requests in a list of its own. The
  anchor word that a 1.5.0 router uses as the tail of the queue is that list in
  1.5.1, so a router and a server from different releases do not agree on where
  the queue ends. The install job cannot get this wrong, because
  one SYSMOD carries all of them. It matters if you copy modules by hand or
  keep a second library with an older module in a #cmd("STEPLIB").
- *Stop the server first:* #cmd("/P UFSD") before the install job and
  #cmd("/S UFSD") after it. A running task keeps its own copy of the load
  module in storage and goes on using it, so an upgrade without this stop
  looks as if it had done nothing.
- *Expect RC 04 from the APPLY and let it stand.* A deleted FMID that
  was accepted has no backup entry in #cmd("SYS1.SMPSCDS") and never will. The step reports
  success, and then a 4. The screen is from the install of 2.0.0 over 1.5.3; with
  2.1.0 it names #cmd("TUFS210") where it shows #cmd("TUFS200"):

#screen(raw(read("../ex/ug-install/apply-upgrade.txt")))

#idx("UFSLINK", "upgrade")
#cmd("HMA2240") names #cmd("LINKLIB") and #cmd("HMA2380") names
#cmd("UFSLINK"). Both are #cmd("UFSD.LINKLIB"): the delete goes by the DD name
of the old release, the copy by the new one (@ug-install-ddname). The
#cmd("APPLY CHECK"), #cmd("APPLY") and #cmd("ACCEPT") steps of the shipped jobs
carry a statement for each name. *Leave #cmd("//HMASMP.LINKLIB") in the jobs.*
Without it the delete goes to the library that the SMP procedure names
#cmd("LINKLIB"), which is #cmd("SYS1.LINKLIB"). SMP reports #cmd("HMA2240") all
the same, and #cmd("UFSDSSIR") stays in #cmd("UFSD.LINKLIB").

From 1.5.4 the lines are the same, and #cmd("HMA2461") names #cmd("TUFS154").

That is the normal result of a replacement, and the install job ends with
#cmd("COND CODE 0004"). The accept job does not look at that code: it asks SMP
whether the SYSMOD is applied, and runs through (@ug-install-accept).

Check the members, not the condition codes. For each module the two messages
#cmd("HMA2240") (the old module is deleted) and #cmd("HMA2380") (the new one is
copied) show that the upgrade happened. List the members of #cmd("UFSD.LINKLIB")
as in @ug-install-verify. All six modules must be there (release 2.0.0 and later).

If SMP meets an element that it does not own, it prints #cmd("NOT SEL"),
copies nothing and still ends with RC 00 and #cmd("HMA2270 ... SUCCESSFULLY COMPLETED"). That is an install that reports success and changes nothing.
Read #cmd("UFSD000I") after the restart as the last word: it names the
version and the commit of the running module. (#cmd("UFSD005I") names the
LIBC/370 it was linked with and does not tell you whether the upgrade took.)

=== From 1.5.0, 1.5.1 or 1.5.2 <ug-install-from15>

These releases (#cmd("TUFS150"), #cmd("TUFS151"), #cmd("TUFS152")) install into
#cmd("UFSD.*") like this release, so there is nothing to allocate and no
#cmd("STEPLIB") to change. This release deletes all three, and #cmd("TUFS153")
and #cmd("TUFS154") as
well, so the upgrade is the plain one described in @ug-install-from153:
#cmd("/P UFSD"), the steps in @ug-install-upload and @ug-install-job, then
#cmd("/S UFSD"), and read #cmd("UFSD000I"): it must name the version and the
commit you just installed. The #cmd("APPLY") ends with RC 04 (#cmd("HMA2461")),
and no fallback is needed. Neither 1.5.3 nor 1.5.4 has to be installed in between.

Run #cmd("LIST CDS MOD(UFSD)") first, as at the top of this section, and check
that the #cmd("FMID") is one of #cmd("TUFS150") to #cmd("TUFS154"). SMP does not
complain when it is not: it prints #cmd("NOT SEL") and ends with RC 00.

This direct upgrade was run from each of the three, on a TK5 test system, with
the published packages of 1.5.0, 1.5.1 and 1.5.2 (their install job accepts in
the same job) and the package of 2.0.0: the #cmd("APPLY") ended with RC 04 and
#cmd("HMA2461") naming #cmd("TUFS150"), #cmd("TUFS151") or #cmd("TUFS152"),
printed #cmd("HMA2240") on #cmd("LINKLIB") for the four modules of the old
release (with #cmd("UFSDSSIR")) and #cmd("HMA2380") on #cmd("UFSLINK") for the
six of 2.0.0, the accept job ended with RC 00, #cmd("LIST CDS MOD(UFSD)") named
#cmd("TUFS200") as the owner, and both libraries listed the six modules of 2.0.0
and no #cmd("UFSDSSIR"). The server was not started in these runs. The screen
above is the run from 1.5.3. With 2.1.0 the new owner is #cmd("TUFS210").

=== From 1.4.0 <ug-install-from14>

1.4.0 (#cmd("TUFS140")) installs into #cmd("UFSD.*") like this release, so
there is nothing to allocate and no #cmd("STEPLIB") to change. But this
release deletes #cmd("TUFS200"), the 1.5.x FMIDs (#cmd("TUFS150") to
#cmd("TUFS154")) and those of the two release candidates (#cmd("TUFS2R1"),
#cmd("TUFS2R2")) only, and a system that is still on 1.4.0 never had any of
them.
#cmd("TUFS140") still owns #cmd("MOD(UFSD)"):

#screen(```
 LIST CDS  MOD(UFSD) .
SMPCDS  MODULE ENTRIES
  NAME
UFSD      LASTUPD         = TUFS140  TYPE=ADD
          LIBRARIES       = DISTLIB=AUFSDLOD
          FMID            = TUFS140
          RMID            = TUFS140
          LMOD            = UFSD
```)

A plain install does not install the server, and says so only where it is easy to
overlook. This is the #cmd("APPLY") step of the install job of 2.0.0 on such a
system\; with 2.1.0 the function is #cmd("TUFS210"). It ends with RC 00. The modules that 1.4.0 has and 2.0.0 keeps (#cmd("UFSD"),
#cmd("UFSDCLNP") and #cmd("UFSFMT")) read #cmd("NOT SEL"): there is no
#cmd("HMA2240") and they are not copied. The three modules that 1.4.0 does not
have, #cmd("UFSDSVC"), #cmd("UFSFSCK") and #cmd("UFSMIGR"), have no owner and are copied
(#cmd("HMA2380")), so the library is not empty afterwards:

#screen(raw(read("../ex/ug-install/apply-wall.txt")))

The server that is started afterwards is still 1.4.0: #cmd("UFSD000I") names
that version. Either install 1.5.0 first and this release after it (two
ordinary upgrades), or release the inventory by hand:

+ Stop UFSD with #cmd("/P UFSD").
+ Run the UCLIN job of the fallback in the removal chapter
  (@ug-remove-uclin) and nothing else. Do not run the dummy function
  (@ug-remove-dummy) and do not scratch the libraries (@ug-remove-scratch). If
  you have already run the plain install once, as above, it has applied
  #cmd("TUFS210") and entered #cmd("UFSDSVC"), #cmd("UFSFSCK") and #cmd("UFSMIGR") as its
  modules. The fallback names #cmd("TUFS210") and the six modules, so it
  removes them from the zones again. It does not touch the #cmd("SMPPTS"),
  where the received #cmd("TUFS210") stays: a second install job ends in its
  #cmd("RECV") step with RC 08 (#cmd("HMA3862 ** SYSMOD TUFS210 ALREADY RECEIVED")), and no step after it runs. Take it out first with the
  #cmd("REJECT") job that the removal chapter shows after the fallback. It ends
  with RC 04 (#cmd("HMA4081")), and the #cmd("SMPPTS") then no longer holds
  #cmd("TUFS210").
+ Run the steps in @ug-install-upload and @ug-install-job. Start UFSD and read
  #cmd("UFSD000I"): it must name the version and the commit you just
  installed.

This route was run once with release 2.0.0, on a throwaway system that had 1.4.0
installed under SMP, after the plain install above had failed in the way shown.
The fallback ended with RC 08 because of the ids that the system never had (see
the removal chapter), the #cmd("REJECT") ended with RC 04, and the install job
then ended with RC 00 and copied the six modules (#cmd("HMA2380"), once for each
module). The server was not started in that run.
*#cmd("UFSDSSIR") of 1.4.0 stays* in both libraries: SMP no longer owns it, and
release 2.0.0 has no module of that name that it could replace. Nothing in 2.0.0
loads it. The removal of UFSD lists it once more (@ug-remove-dummy).

=== From 1.3.0 <ug-install-from13>

1.3.0 (#cmd("TUFS130")) installs into #cmd("UFSD.*") already, so no name
changes, and there is nothing to allocate and no #cmd("STEPLIB") to change.
But this release deletes #cmd("TUFS200"), the 1.5.x FMIDs, #cmd("TUFS2R1") and
#cmd("TUFS2R2") only, so #cmd("TUFS130") still owns
#cmd("MOD(UFSD)"), and a plain install prints #cmd("NOT SEL") and ends with
RC 00 with nothing copied.

Either install 1.4.0 and 1.5.0 first and this release after them (three
ordinary upgrades), or release the inventory by hand:

+ Stop UFSD with #cmd("/P UFSD").
+ Run the UCLIN job of the fallback in the removal chapter
  (@ug-remove-uclin) and nothing else. It edits the CDS and the ACDS and
  touches no library. Do not run the dummy function (@ug-remove-dummy), which
  empties the libraries, and do not scratch them (@ug-remove-scratch).
+ Run the steps in @ug-install-upload and @ug-install-job. Start UFSD and read
  #cmd("UFSD000I"): it must name the version and the commit you just
  installed.

The hand route has not been run from 1.3.0 to 2.0.0 (the last one tried was 1.5.2). The UCLIN it relies on
has been measured on its own.

=== From 1.2.x <ug-install-from12>

1.2.0, 1.2.1 and 1.2.2 kept their data sets under #cmd("UFSD.V1R2M0.*"),
#cmd("UFSD.V1R2M1.*") or #cmd("UFSD.V1R2M2.*"), and all three came under the
FMID #cmd("TUFS120"). Later releases install into #cmd("UFSD.*"). The first
upgrade across the rename is therefore a move: the old data sets are not
written to, and you scratch them yourself when the new server runs.

Only 1.3.0 deletes #cmd("TUFS120"). This release leaves it as the owner of
#cmd("MOD(UFSD)"), and SMP prints #cmd("NOT SEL") for every module. Release the
inventory by hand first:

+ Stop UFSD with #cmd("/P UFSD").
+ Run the UCLIN job of the fallback in the removal chapter
  (@ug-remove-uclin) and nothing else. Do not run the dummy function
  (@ug-remove-dummy) and do not scratch the libraries (@ug-remove-scratch).
+ Run the allocation job (@ug-install-alloc). It creates #cmd("UFSD.LINKLIB")
  and #cmd("UFSD.AUFSDLOD") next to the old ones. This is the one upgrade
  that needs it.
+ Run the steps in @ug-install-upload and @ug-install-job. SMP does not
  touch the old data sets. It records the ddname through which an element was
  installed and not the data set behind it, so it resolves #cmd("UFSLINK") in
  this job, where it names the new library.
+ Change what names the library: the #cmd("STEPLIB") of your procedures
  #cmd("UFSD") and #cmd("UFSDCLNP"), client JCL that names it and, if you
  took the APF route, the entry in #cmd("SYS1.PARMLIB(IEAAPF00)"). That is one
  more IPL, and the last one, because the name does not change again.
+ Start UFSD and read #cmd("UFSD000I"). It must name the version and the
  commit you just installed. If it still names the old build, the previous
  step did not take effect: the task loads from a library you did not change.
  Do not go on until it names the new build.
+ Only then scratch the old data sets: #cmd("DELETE UFSD.V1R2Mx.LINKLIB"),
  #cmd(".AUFSDLOD") and #cmd(".SAMPLIB") with #cmd("NONVSAM SCRATCH PURGE").
  Copy first what you want out of the old SAMPLIB.

#note[The last two steps are the upgrade, not housekeeping. The old library
survives the installation, still filled, still a working load module, and
still authorised if it was before. Nothing in the job output mentions it. A
#cmd("STEPLIB") that was not changed keeps loading the old server, and the
installation that reported success from top to bottom looks as if it had
done nothing.]

An upgrade is proven by a positive statement and never by the absence of a
failure. Nothing reports the old server as still running. Only
#cmd("UFSD000I") that names the new commit is evidence. Until you scratch the
old data sets, both installations sit side by side, and a bad start is one
edit of the procedure away from being undone. See that as a window that you
chose and then close.

Each step of this route was measured on its own. The sequence as a whole has
not been run from 1.2.x to 2.0.0 (the last one tried was 1.5.2). The alternative is to walk through the
releases in order, 1.3.0, 1.4.0, 1.5.0 and then this one, each an ordinary
upgrade after the first.

=== From a System Without SMP <ug-install-fromnosmp>

Before 1.2.0, UFSD was installed with a plain TSO RECEIVE into a load library
of the site's choice, and SMP knew nothing about it. The check at the top of
this section finds nothing, and there is nothing to release. The route that
worked is a new SMP installation next to the old one, and then a switch:

+ Do a new installation with the steps in @ug-install-upload to
  @ug-install-job, the allocation job included. The old load library stays as
  it is.
+ Change what names the library: the #cmd("STEPLIB") of your procedures,
  client JCL and, on the APF route, the APF entry (one IPL).
+ Stop UFSD, start it, and read #cmd("UFSD000I"). It must name the version and
  the commit you just installed.
+ Only then scratch the old load library.

Your #cmd("ROOT") and #cmd("MOUNT") data sets and your PARMLIB member are not
touched by any of this.

The install job writes #cmd("UFSD.LINKLIB"), #cmd("UFSD.AUFSDLOD"),
#cmd("UFSD.UFSDLOAD") and #cmd("UFSD.SAMPLIB"). If your old installation uses
one of these names, stop first. The allocation job allocates nothing when
#cmd("UFSD.LINKLIB") or #cmd("UFSD.AUFSDLOD") is cataloged, and the step #cmd("DELOLD") of
the install job scratches #cmd("UFSD.UFSDLOAD") and #cmd("UFSD.SAMPLIB").
Copy what you want out of them, or move the old library to another name.
That case has not been run.

== When Something Goes Wrong <ug-install-trouble>

#idx("troubleshooting", "installation")
#tab(caption: [Problems during installation and the first start])[
  #table(columns: (2.2in, 1fr),
    [Symptom], [Likely cause],
    [The allocation job ends with return code 8 in the step #cmd("CHECK").],
      [A library exists, because the job was run before. Do not force it
      (@ug-install-alloc).],
    [The allocation job does not end, and the console shows #cmd("IEF238D").],
      [A volume of #cmd("TGTVOL") or #cmd("DLBVOL") is not mounted
      (@ug-install-alloc).],
    [#cmd("HMA2832") or #cmd("HMA2833") with #cmd("UFSLINK DDCARD MISSING").],
      [An SMP job without the #cmd("HMASMP.UFSLINK") statement
      (@ug-install-ddname). For a removal job see @ug-remove-2833.],
    [#cmd("RECV1") or #cmd("RECV2") fails because the target exists.],
      [Something else allocated it. RECEIVE refuses to merge. Scratch the
      data set and run the job again.],
    [#cmd("APPLYCHK") ends non-zero and #cmd("APPLY") is skipped.], [Read
      the SMP output. The check exists to stop before anything is written.
      A missing DD statement is the usual cause.],
    [SMP reports success, but the module is not there.], [A ddname says
      nothing about the data set. Check the JCL, then look at the library
      itself (@ug-install-verify).],
    [S806 at #cmd("/S UFSD").], [The #cmd("STEPLIB") of the procedure does not
      name the library that the #cmd("APPLY") wrote to, or the library is empty
      after a failed #cmd("APPLY") (@ug-install-applyfail).],
    [#cmd("APPLY") ends with return code 12, and #cmd("UFSD.LINKLIB") is
      empty.], [The copy failed after the old modules were deleted. Do not
      submit the accept job (@ug-install-applyfail).],
    [#cmd("/S UFSD") is rejected, procedure not found.], [The procedure
      is not in a library of the started-task concatenation.],
    [#cmd("UFSD091E APF SETUP FAILED").], [There is no RAKF, so no SVC 244,
      and there is no APF entry (@ug-install-auth).],
    [S0C4 right after #cmd("UFSD047I"), only with an APF-authorised library.],
      [Release 1.2.0 or earlier. Upgrade, or drop the APF entry and let SVC
      244 do it.],
    [#cmd("UFSD100W"), then #cmd("UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN").],
      [The member cannot be opened. #cmd("D=") or #cmd("M=") is wrong, or the
      member is in a PARMLIB that the procedure does not name. On TK5 it
      is usually #cmd("SYS2.PARMLIB") that does not exist
      (@ug-install-parmlib). The text of #cmd("UFSD100W") says
      #cmd("USING DEFAULTS"), but there are none: the start ends with RC 8.],
    [#cmd("UFSD106E") instead of #cmd("UFSD100W").], [The member was found, but
      it could not be read to the end: an input/output error, a spanned record,
      a block that is too long or a damaged data set. In a concatenation, the
      data set with the largest block size must come first (section "The
      Member" in the _UFSD Reference_). The statements of the member are not
      the cause.],
    [#cmd("UFSD105W PARMLIB: ROOT STATEMENT MISSING") and #cmd("UFSD061E").], [The member has
      no #cmd("ROOT") statement.],
    [#cmd("UFSD120E") for the root or a mount.], [The data set cannot be
      allocated. It does not exist, or it is in use. Create it first
      (@ug-disks).],
    [#cmd("UFSD041E ddname: FORMAT 1 DISK, CONVERT IT WITH UFSMIGR"), and with it #cmd("UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN") for the root.], [The data set is a
      disk of format 1, which UFSD 2.0.0 does not mount. Nothing was written to it. The
      server ends with RC 8 when it is the root (@ug-install-format2,
      @ug-config-f1).],
    [#cmd("UFSD041E") and #cmd("UFSD123W CANNOT MOUNT DSN=dsn ON path").], [A #cmd("MOUNT")
      statement of the member names a disk of format 1. The server starts without
      that disk. The same disk given to the console command #cmd("MOUNT") gives
      #cmd("UFSD041E") alone (@ug-ops-mount).],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx CHECK=xxxx, NO UFS1 MAGIC: BYTES 9564-9567=xxxxxxxx)").], [The data
      set exists, but it is not a file system that UFSD mounts: its first
      block is not the boot block of format 1 (that would give #cmd("UFSD041E")), and the four bytes at byte
      9564 are not the UFS1 magic number #cmd("00011954") of format 2 (@ug-disks-f2). It was not
      formatted with UFSFMT, or it is not the data set you meant. The message
      shows what UFSD found. Releases before 2.0.0 print only
      #cmd("(TYPE=xxxx)"), and they refuse a data set of format 2 in the same
      way.],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx CHECK=xxxx, BYTES 9564-9567 UNREADABLE)") or #cmd("UFSD044E ddname: NOT A VALID UFS DISK (BOOT BLOCK UNREADABLE)").],
      [UFSD could not read the word at byte 9564 because the data set is too
      short, or it could not read block 0. Check the allocation of the data
      set (@ug-disks).],
    [#cmd("UFSD124E").], [The superblock of the disk of format 2 is one that UFSD does
      not accept, or UFSD could not read it. The cause can be storage, an
      input/output error, the block size or the disk itself. Do not format the
      disk before you have found it (@ug-disks-f2-mount).],
    [S106 at the start on a new library.], [The XMIT was sent in text mode.
      Send it again in binary and run the install job again.],
  )
]

The meaning of every message, with the action, is in the appendix of the
_UFSD Reference_.
