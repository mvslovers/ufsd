#import "../bookmaster/bookmaster.typ": *

= Installing UFSD <ug-install>

#idx("installation")
This chapter installs UFSD 1.5.4 on an MVS 3.8j system (TK4-, TK5, MVS/CE or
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
there. There is no way back to the previous release: a release deletes its
predecessor, and SMP refuses a #cmd("RESTORE") of a function that deletes
others (@ug-remove-why). Only an installation on a system that held no earlier
release can be taken out again with #cmd("RESTORE"), and only until you submit
the accept job (@ug-install-accept). To take UFSD out of the system, follow
@ug-remove.

== What Is in the Package <ug-install-files>

#idx("package", "contents")
The package #cmd("ufsd-1.5.4-dist.zip") (or #cmd("ufsd-1.5.4-dist.tar.gz")) has
six files. In their names, 1.5.4 is the release. (The packages of the releases
up to 1.5.2 had five files, without the accept job, and their install job also
accepted.)

#tab(caption: [The files of the installation package])[
  #table(columns: (2.7in, 1fr),
    [File], [What it is],
    [#cmd("README.md")], [The installation guide as a text file.],
    [#cmd("ufsd-1.5.4-load.xmit")], [The four load modules, in a form that
      TSO RECEIVE reads.],
    [#cmd("ufsd-1.5.4-samplib.xmit")], [The sample library: two
      procedures, a configuration pattern and a format job.],
    [#cmd("ufsd-1.5.4-alloc.jcl")], [Allocates the data sets SMP installs
      into. Run once.],
    [#cmd("ufsd-1.5.4-inst.jcl")], [The job #cmd("UFSDINS"): receives both
      XMIT files and applies the SYSMOD. Can be repeated.],
    [#cmd("ufsd-1.5.4-accept.jcl")], [The job #cmd("UFSDACC"): accepts the
      SYSMOD and scratches the staging library. You submit it when you have
      tried the product (@ug-install-accept).],
  )
]

The load modules are #cmd("UFSD"), #cmd("UFSDSSIR"), #cmd("UFSDCLNP") and
#cmd("UFSFMT"). When the installation is done, they are here:

#deflist(width: 1.6in,
  [#cmd("UFSD.LINKLIB")], [The load modules. The #cmd("STEPLIB") points here.],
  [#cmd("UFSD.SAMPLIB")], [The patterns that you copy in @ug-install-proc.],
  [#cmd("UFSD.AUFSDLOD")], [The distribution library of SMP. The accept job
    fills it, and until then it is empty on a first install. A later PTF can
    be restored to the level in it. It is not a way back to the previous
    release (@ug-remove-why).],
)

The fourth file of the release, #cmd("ufsd-1.5.4-lib.tar.gz"), is not part of
the package and is not needed to install UFSD. It holds #cmd("libufs") and
its headers for programs that want to use UFSD (@ug-libufs-get).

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
run authorised. There are two ways to get that.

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
> put ufsd-1.5.4-load.xmit    'IBMUSER.UFSD.LOAD.XMIT'
> put ufsd-1.5.4-samplib.xmit 'IBMUSER.UFSD.SAMP.XMIT'
> quit
```)

If a file arrives in text mode, the install job fails later with an
S106 abend (@ug-install-trouble).

== Allocating the Product Data Sets <ug-install-alloc>

#idx("alloc.jcl")
Submit #cmd("ufsd-1.5.4-alloc.jcl") after you have named the volumes. The job
allocates every library on a volume that you name, and it names the volumes of
an MVS/CE system by default: #cmd("TGTVOL=MVSRES") for the target library and
#cmd("DLBVOL=SMP000") for the distribution library. On TK5 write
#cmd("TGTVOL=TK5RES,DLBVOL=TK5DLB") on the #cmd("EXEC ALLOC") statement at the
end of the job. With the defaults, the job waits on TK5 with
#cmd("IEF238D ... REPLY DEVICE NAME OR 'CANCEL'"), because the volume is not
mounted. Reply #cmd("CANCEL"), correct the volumes and submit the job again. The
libraries are on the volumes that you name. The space is in cylinders.

The job creates #cmd("UFSD.LINKLIB") and #cmd("UFSD.AUFSDLOD") and nothing
else. The libraries that the next step receives into are not allocated
here, on purpose: TSO RECEIVE creates its own target and refuses to merge
into an existing data set. The step #cmd("CHECK") looks into the catalog first.
On a first run it prints #cmd("IDC3012I ENTRY UFSD.LINKLIB NOT FOUND") and the
same for #cmd("UFSD.AUFSDLOD"), and ends with RC 0. That is the answer wanted.
The expected result is #cmd("COND CODE 0000").

#note[Run this job once for the life of the system, not once for each
release. The names carry no version, so a later upgrade finds both data sets
and skips this step. A second run ends with #cmd("COND CODE 0008"): the step
#cmd("CHECK") lists the two libraries and ends with RC 8, the step
#cmd("ALLOC") does not run, and nothing is allocated. While UFSD is running, the
job does not get that far: the started task holds #cmd("UFSD.LINKLIB") in its
#cmd("STEPLIB"), so the job waits with #cmd("IEF099I ... WAITING FOR DATA SETS")
before #cmd("CHECK") runs, and it ends with #cmd("COND CODE 0008") only after
#cmd("/P UFSD"). The job has no DELETE step on purpose: #cmd("UFSD.AUFSDLOD")
holds the accepted copy of every module, and a re-run that scratched it
would leave the SMP records describing an installation that is no longer
there. To start over, remove the SYSMOD first (@ug-remove).]

== Running the Install Job <ug-install-job>

#idx("inst.jcl")
Open #cmd("ufsd-1.5.4-inst.jcl") and replace the two placeholder data set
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

Submit the job. It has six steps, and each runs only if the ones before it
ended well, so the job stops at the first failure. It ends after the
#cmd("APPLY"): the SYSMOD is applied and not accepted. The accept is a job of
its own (@ug-install-accept).

*Submitted again.* An install job that is submitted while the SYSMOD is received
already ends with return code 8. The step #cmd("RECV") says
#cmd("HMA3862 ** SYSMOD TUFS154 ALREADY RECEIVED"), the steps #cmd("APPLYCHK")
and #cmd("APPLY") do not run, and nothing is copied. Take the SYSMOD out first:
with #cmd("REJECT") if it is only received, with #cmd("RESTORE") if it is
applied (the header of the job says so). Then submit the job again.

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
(@ug-install-from15). In the SMP
output of the #cmd("APPLY") step, #cmd("HMA2380") appears once for each module
and the step ends with return code 0:

#screen(raw(read("../ex/ug-install/apply-new.txt")))

The step then prints more reports; the screen shows the first. The status
#cmd("TUFS150 DELETED") to #cmd("TUFS153 DELETED")
also appears on a new installation, because the SYSMOD names the four ids in its
#cmd("DELETE") operand. The
#cmd("ACCEPT") step of the accept job has the same messages for the library
#cmd("AUFSDLOD") (@ug-install-accept).

In an upgrade, the element reports that follow can show #cmd("NOT SEL") next
to the deleted predecessor, for instance #cmd("TUFS153 DELETED"). That is normal.
What shows that the upgrade happened is the pair #cmd("HMA2240") and
#cmd("HMA2380") for each module (see @ug-install-from15). A #cmd("NOT SEL") in place of #cmd("HMA2380") is the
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

The members #cmd("UFSD"), #cmd("UFSDSSIR"), #cmd("UFSDCLNP") and
#cmd("UFSFMT") must all be there. The first number behind each name is the
place of the member on the volume and differs from library to library.

If the list is empty although the job said success, the #cmd("APPLY") printed
#cmd("NOT SEL") instead of #cmd("HMA2380"). Another SYSMOD owns the module
names in the SMP inventory. Release 1.5.4 deletes the releases 1.5.0 to
1.5.3 and nothing older, so the owner goes away with the installation only
if you come from one of them. The usual cause is an older release
(@ug-install-upgrade).
The command #cmd("LIST CDS MOD(UFSD) .") names the owner. The UCLIN job of the
fallback in the removal chapter (@ug-remove-uclin) removes it.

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
#cmd("UFSD.SAMPLIB(UFSFMT)").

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
three file systems. The hash in #cmd("UFSD000I") is the commit of the build the
screen was taken from\; your console shows the commit of your build:

#screen(raw(read("../ex/ug-ops/start.txt")))

The first start after an upgrade from 1.5.2 or earlier has the messages of the
scan between #cmd("UFSD047I") and the #cmd("UFSD060I") of each file system
(@ug-install-rebuild-once).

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
#cmd("ufsd-1.5.4-accept.jcl"). Nothing in it needs editing, because it names
the same data sets as the install job.

#tab(caption: [The steps of the accept job])[
  #table(columns: (1.1in, 1fr),
    [Step], [What it does],
    [#cmd("GUARD")], [#cmd("LIST CDS SYSMOD()") of the FMID. Ends with RC 0
      when the function is applied, with RC 4 when it is not. Only RC 0 goes
      on.],
    [#cmd("NOTAPPL")], [Runs only when #cmd("GUARD") ended with RC 4. It prints
      #cmd("TUFS154 IS NOT APPLIED: NOTHING ACCEPTED, NOTHING SCRATCHED") and
      ends the job with RC 8.],
    [#cmd("ACCEPT")], [Copies the four modules into #cmd("UFSD.AUFSDLOD") and
      makes this level the base that the #cmd("RESTORE") of a later PTF returns
      to.],
    [#cmd("CLEANUP")], [Scratches the staging library
      #cmd("UFSD.UFSDLOAD"). It runs only when #cmd("GUARD") and
      #cmd("ACCEPT") both ended with RC 0.],
  )
]

#screen(raw(read("../ex/ug-install/accept.txt")))

The screen shows the #cmd("ACCEPT") step. The job ends with
#cmd("COND CODE 0000"), also after an upgrade whose install job ended with 0004.
The gate is the entry of the FMID in the target zone and not the return code of
the install job. The header of the job says to submit it after an install job
whose #cmd("APPLY CHECK") and #cmd("APPLY") ended with 0, or with 4 for
#cmd("HMA2461") alone, and not after 8 or 12.

What the system looks like between the two jobs, and after the second:

#tab(caption: [The state after each job])[
  #table(columns: (1.9in, 1fr, 1fr),
    [], [After #cmd("UFSDINS")], [After #cmd("UFSDACC")],
    [Job end], [First install: 0000. Upgrade: 0004 (#cmd("HMA2461")).],
      [0000.],
    [FMID in the target zone (CDS)], [#cmd("REC APP")], [#cmd("REC APP ACC")],
    [FMID in the distribution zone (ACDS)], [not found],
      [#cmd("REC APP ACC RGN")],
    [Previous release (upgrade)], [CDS: only the mark #cmd("DELBY"). ACDS:
      still #cmd("REC APP ACC RGN").], [The mark, in both zones.],
    [#cmd("UFSD.AUFSDLOD")], [First install: empty. Upgrade: the modules of
      the previous release.], [The new modules.],
    [#cmd("UFSD.UFSDLOAD")], [present], [scratched],
  )
]

This is the entry of the FMID in the target zone after the install job, and
after the accept job:

#screen(raw(read("../ex/ug-install/list-tufs154-applied.txt")))

#screen(raw(read("../ex/ug-install/list-tufs154-accepted.txt")))

The same #cmd("LIST") against the distribution zone (#cmd("LIST ACDS")) shows
the function as #cmd("REC APP ACC RGN") after the accept job, and finds nothing
before it. The #cmd("DELETE VER") line names the four releases that the
function deletes.

Until the accept job has run, the staging library is on the system.
#cmd("RESTORE") worked on a first install in the test: it deleted the four
modules from #cmd("UFSD.LINKLIB") and took the FMID out of the target zone. It
does not work after an upgrade, because SMP refuses to restore a function that
deletes others, and it is refused after the accept job (@ug-remove-why). After a
#cmd("RESTORE") the accept job does not run: #cmd("GUARD") ends with RC 4, the
step #cmd("NOTAPPL") ends with RC 8, and nothing is accepted or scratched. Run
the install job again first.

*A second run of the accept job* ends with #cmd("JCL ERROR"). The first run
scratched the staging library, and the #cmd("ACCEPT") step names it:
#cmd("IEF212I UFSDACC HMASMP ACCEPT UFSDLOAD - DATA SET NOT FOUND").
#cmd("GUARD") ends with RC 0, no step after it runs, and the second run changes
nothing.

Check, after the accept job, that #cmd("UFSD.AUFSDLOD") lists the four members
(as in @ug-install-verify), that #cmd("UFSD.UFSDLOAD") is gone, and that the
#cmd("LIST") of the FMID shows #cmd("REC APP ACC").

*What was measured, and with what.* The screens and the statements of this
section were measured on TK5 test containers with a package of 1.5.4 that was
built from the sources of the release with the toolchain that the release
workflow pins (mbt 3.0.1, cc370 1.6.3, libc370 2.25.1; FMID #cmd("TUFS154"), #cmd("DELETE(TUFS153,TUFS152,TUFS151,TUFS150)")): a first
install and the accept job after it, a second run of the accept job, the accept
job after a #cmd("RESTORE"), a #cmd("RESTORE") before and after the accept, and
upgrades from 1.5.0, 1.5.2 and 1.5.3, the accept job after the last of them. Not
measured: the accept job on MVS/CE, and the package that the tagged release
builds.

== Upgrading from an Earlier Release <ug-install-upgrade>

#idx("upgrade")
Ask SMP first which FMID owns the modules, because a release deletes only the
releases that its #cmd("SYSMOD") names. Release 1.5.4 names 1.5.0 to 1.5.3,
as 1.5.3 named 1.5.0 to 1.5.2. The releases before 1.5.3 named only the one
just before them. Run this
under the SMP procedure:

#screen(```
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 LIST CDS  MOD(UFSD) .
 LIST ACDS MOD(UFSD) .
/*
```)

#tab(caption: [What the owner of MOD(UFSD) tells you])[
  #table(columns: (1.4in, 1fr),
    [Owner], [What to do],
    [#cmd("TUFS153"), #cmd("TUFS152"), #cmd("TUFS151"), #cmd("TUFS150")], [An
      upgrade from 1.5.0 to 1.5.3. Stop UFSD, run the install job, start UFSD.
      Read the part for 1.5.0 to 1.5.3 below.],
    [#cmd("TUFS140")], [From 1.4.0. This release does not delete 1.4.0, so
      read the part for 1.4.0 below.],
    [#cmd("TUFS130")], [From 1.3.0. This release does not delete 1.3.0, so
      read the part for 1.3.0 below.],
    [#cmd("TUFS120")], [From 1.2.x. Read the part for 1.2.x below.],
    [not found], [A new installation, or a system that never had UFSD under
      SMP. For the second case read the part for the system without SMP
      below. Then run the allocation job and the install job.],
  )
]

Every release has an FMID of its own. #cmd("TUFS154") is the FMID of this
release. It deletes #cmd("TUFS153"), #cmd("TUFS152"), #cmd("TUFS151") and
#cmd("TUFS150"). An
older owner of #cmd("MOD(UFSD)") stays, and then SMP installs nothing.

=== The First Mount After an Upgrade from 1.5.0 to 1.5.2 <ug-install-rebuild-once>

#idx("REBUILD")
#idx("upgrade")
#idx("UFSD158I")
*Do not enter #cmd("F UFSD,REBUILD") on release 1.5.0, 1.5.1 or 1.5.2. Upgrade
instead.* After a #cmd("REBUILD"), or after a write that found the list of free
blocks empty, those releases can give a block that files use to a second file.
Nothing is reported, and the next writes overwrite the first file. The test that
shows it fails on release 1.4.0 as well. It was not run on older releases. The
list that release 1.5.3 and later build ends with an end mark, which prevents that
(@ug-ops-rebuild).

You do nothing for the free lists after the upgrade, whichever of these releases
you come from. A disk that release 1.5.3 has mounted read/write has the end mark
already, so the upgrade from 1.5.3 does not scan it. UFSD rebuilds a list
without the end mark by itself, once, at the
first read/write mount of the file system, which is the start of UFSD for the
file systems of the configuration member. You do not need to enter
#cmd("F UFSD,REBUILD").

For each such file system the start shows the messages of the scan and then
#cmd("UFSD158I FREE BLOCK LIST OF DSN=dsn HAD NO END MARK, REBUILT (FREEBLK=n)").
The disk carries the mark after that, and the next start is silent. A file system
that is mounted read-only is not scanned and not written. It is rebuilt at its
first read/write mount. The scan holds up UFSD for as long as a #cmd("REBUILD")
of that file system takes, so the first start after the upgrade can take longer
on a large disk, and clients wait until it is over. The scan was not timed in
the tests, which used small disks. If the scan fails,
#cmd("UFSD159W") says so, and the file system is mounted all the same. If the scan
itself failed, nothing has been written. If only the write of the superblock
failed, the list in memory is complete, but the disk may not carry the mark.
Remove the cause and enter #cmd("F UFSD,REBUILD"). From release 1.5.4, a scan
also fails when it cannot read an inode, and the file system then has no new
blocks to give (@ug-ops-rebuild). Both messages are in the appendix "Messages" of the
_UFSD Reference_. The first start after an upgrade from 1.5.2 is shown in
@ug-ops-mount.

Files that already share a block stay damaged. Releases before 1.5.2 could
cause that, and releases before 1.5.4 after a failed open for writing or after
a scan over an inode that could not be read. Neither
the mount nor #cmd("REBUILD") repairs them.

*There is no way back to 1.5.2 on a disk that 1.5.3 or later has written.* 1.5.2 mounts
the disk and reads it. It reads the end mark as a block number, and a write can
then be lost: in tests, one of 40 files of 32 KB came back shorter than written,
although the client had been told that the write worked. After that 1.5.2 builds
its list without the mark again. In one test the disk could no longer be mounted
by 1.5.3 afterwards (#cmd("UFSD044E ... NOT A VALID UFS DISK")), because 1.5.2
had given block 0, the boot block, to a file. That was seen once, and it was not
tested whether it happens every time. If you must go back, format the file
systems again or restore them from a copy. The tests were made on test
containers.

=== From 1.5.0 to 1.5.3 <ug-install-from15>

An upgrade from one of these releases is the steps in @ug-install-upload and
@ug-install-job, and the accept job (@ug-install-accept) when you have tried the
new release, and nothing else. The names of the data sets do not change, and the
SYSMOD removes its predecessors itself. One install job takes a system on 1.5.0,
1.5.1, 1.5.2 or 1.5.3 to this release, whichever of the four it is on.

- *Skip the allocation job.* #cmd("UFSD.LINKLIB") and #cmd("UFSD.AUFSDLOD")
  exist already. The job would end at the step #cmd("CHECK") with RC 8 and the
  step #cmd("ALLOC") would not run (@ug-install-alloc), harmlessly, and it has
  nothing to do.
- *There is no removal step.* The ways of @ug-remove take UFSD away. They do
  not replace it, and in an upgrade the dummy function would empty and the
  scratch step would delete the data sets that you install into.
- *Install the three modules together.* Since 1.5.1 the free request and
  buffer pools of the server are changed with a double-word compare-and-swap,
  and the anchor in common storage is 152 bytes long instead of 132 (anchor
  version 2). Releases 1.5.2 to 1.5.4 leave that layout as it is; the rule
  stays all the same. #cmd("UFSDSSIR") and
  #cmd("UFSDCLNP") use that layout, so #cmd("UFSD"), #cmd("UFSDSSIR") and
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
- *Expect RC 04 from the APPLY and let it stand.* A deleted FMID has no
  backup entry in #cmd("SYS1.SMPSCDS") and never will. The step reports
  success, and then a 4:

#screen(raw(read("../ex/ug-install/apply-upgrade.txt")))

That is the normal result of a replacement, and the install job ends with
#cmd("COND CODE 0004"). The accept job does not look at that code
(@ug-install-accept).

Check the members, not the condition codes. For each module the two messages
#cmd("HMA2240") (the old module is deleted) and #cmd("HMA2380") (the new one is
copied) show that the upgrade happened. List the members of #cmd("UFSD.LINKLIB")
as in @ug-install-verify. All four modules must be there.

If SMP meets an element that it does not own, it prints #cmd("NOT SEL"),
copies nothing and still ends with RC 00 and #cmd("HMA2270 ... SUCCESSFULLY COMPLETED"). That is an install that reports success and changes nothing.
Read #cmd("UFSD000I") after the restart as the last word: it names the
version and the commit of the running module. (#cmd("UFSD005I") names the
LIBC/370 it was linked with and does not tell you whether the upgrade took.)

#idx("regular file, names below")
*Files that an earlier release changed stay changed.* Releases up to 1.5.3 did
not refuse a name below a regular file. #cmd("mkdir /dir/file/name"), or an open
for writing of it, wrote the new entry into #cmd("file") as if it were a
directory, which changed the file without a message. A mount point configured
below a regular file did the same. The upgrade does not repair such a file:
write it again. Names that were created below it are no longer found. Their
inodes and blocks stay allocated.

#idx("mounting a data set twice")
*A data set is mounted only once if one of the mounts writes.* Releases up to
1.5.3 mounted a data set a second time on another path. Before the upgrade,
check the configuration member\: if it names a data set twice and one of the two
is #cmd("MODE(RW)"), or names the root data set again, the second mount is gone
after the next start (#cmd("UFSD184E"), then #cmd("UFSD123W")). The mounts are
made in the order of the depth of their paths, then in the order of the member\;
the one made first stays. The upgrade does not repair a file system that two
mounts have damaged.

#idx("ufs_rmdir")
*The upgrade does not repair a directory that an earlier release damaged.*
Before release 1.5.4, #cmd("ufs_rmdir") of a path that ends in #cmd(".")
returns 0 for an empty directory: it frees the directory and leaves its name in
the parent, and the next new directory can get the same place on disk, so that
two names show one directory. If a file system that is mounted read/write is
empty, the path of its mount point with #cmd("/.") or #cmd("/..") at the end,
such as #cmd("/tmp/."), frees its root directory. Release 1.5.4 refuses both
endings.

#idx("directory that cannot be read")
*A directory that could not be read.* Before release 1.5.4, UFSD took a
directory that it could not read for one without the name\: #cmd("mkdir") and an
open for writing could add a name a second time, and #cmd("rmdir") could remove
a directory that was not empty. The upgrade does not repair a directory that
holds a name twice, and it does not bring back entries that were lost this way.
From release 1.5.4, such a request ends with the code 52 (IO)
(@ug-libufs-trouble).

#idx("failed open for writing")
*A file that was overwritten after a failed open.* Before release 1.5.4, an open
for writing that failed with the code 52 (IO) could leave the blocks of the file
free while the file still named them. Files written later got these blocks and
overwrote it. The upgrade does not repair such a file. It must be written again,
and in this order, because it names blocks that belong to other files. First
make sure that no program has the file open, not even for reading\: the blocks
of a removed file that is open are released at its last close, which must not
happen after #cmd("REBUILD"). Then remove the file and enter
#cmd("F UFSD,REBUILD") (@ug-ops-rebuild). Write the file again only when
#cmd("REBUILD") has answered #cmd("UFSD074I") for this file system. Let no
program write to the file system between the removal and that answer. Do not
open the damaged file for writing\: the new text could overwrite the other
files. After these steps, the second number of #cmd("FREEBLK=") in
#cmd("UFSD018I") can be too high, because the removal also counts blocks as free
that other files use. #cmd("REBUILD") does not correct it.

#idx("indirect block")
*A file whose indirect block could not be read.* A file of more than 16 blocks
(64 KB at a block size of 4096) keeps the addresses of its further blocks in an
indirect block. Before release 1.5.4, when UFSD could not read that block, a
read ended after the 16th block as at the end of the file, without an error. A
write could report success although it had put an empty block in the place of
one that held data. The upgrade does not repair a file that was changed this
way, or a copy that was cut short: write it again. If the indirect block still
cannot be read, restore the data set from a copy first. From release 1.5.4,
such a read or write ends with the code 52 (IO).

#idx("inode that cannot be written")
*A write that did not reach the inode.* Before release 1.5.4, a write reported
success although UFSD could not store the new length and the new blocks of the
file. The file on the disk can be shorter than what was written, or empty. The
upgrade does not repair it: write it again. From release 1.5.4, such a write
ends with the code 52 (IO). Both changes are in the server\: a program does not
have to be linked again for them.

#idx("inode that cannot be read")
*A scan over an inode that could not be read.* Up to release 1.5.3, a scan for
free blocks skipped an inode that it could not read and counted the blocks of
that file as free. #cmd("REBUILD") and the mount reported success, and files
written later could overwrite the file. The upgrade does not repair files that
already share a block. A list of free blocks that such a scan wrote stays on the
disk, and 1.5.4 hands out its blocks without a new scan. They can include blocks
of that file. If #cmd("UFSD063E") has named a disk, or if in doubt, enter
#cmd("F UFSD,REBUILD") right after the upgrade, before programs write. If the
inode still cannot be read, #cmd("REBUILD") fails, nothing is handed out from the
old list, and writes that need a new block can end with 44 (@ug-ops-rebuild).
Such a #cmd("REBUILD") does not write the list of free blocks: the old list stays
on the disk until UFSD writes the superblock again, for instance when a file is
removed, at an unmount or at a stop. If the system goes down before that, the
next start uses the old list again. Enter #cmd("F UFSD,REBUILD") again after
such a start.
Then write a damaged file again in the order given above for a failed open.

#idx("removing an open file")
*An open file that was removed.* The upgrade does not repair a file or directory
that an earlier release damaged when an open file was removed. Write it again.

#idx("damaged disk")
*A damaged disk can be refused.* A disk whose superblock names the wrong number
of inodes per block is damaged. Releases up to 1.5.3 mount such a disk. Release
1.5.4 does not: the mount fails with #cmd("UFSD062E") and #cmd("UFSD124E"). If
it is the root file system, UFSD does not start (#cmd("UFSD061E")). If it is
another file system of the configuration member, #cmd("UFSD123W") follows, and
UFSD starts without it. Restore the data set from a copy, or format it again
with #cmd("FORCE"), which destroys its files (@ug-disks). A disk that
#cmd("UFSFMT") or #cmd("ufsd-utils") has formatted has the right number.

#idx("data set too small")
Release 1.5.4 also reads the last block of each file system at its mount. If the
data set is smaller than the file system, or that block is damaged, a read/write
mount that earlier releases accepted is now refused (#cmd("UFSD186E")). The root
and a read-only mount get the warning #cmd("UFSD187W") and are mounted. A data
set with a block size below 512 is refused in any case. After the first start,
look for these messages and check the table with #cmd("F UFSD,MOUNT LIST")
(@ug-ops-mount).

*Programs that use UFSD need no rebuild.* The layout of the requests is the same
as in 1.5.1 to 1.5.3. In a test for this book, the HTTPD 4.3.0 of the TK5 image
with its mvsMF, neither rebuilt, created and listed files on a 1.5.4 server. The
statement about the requests was checked against the source. Compared with these
releases, the client library #cmd("libufs") changes in one function:
#cmd("ufs_fopen") takes the storage for the handle before it sends the request.
A program that has been linked again with it no longer loses a file when it runs
short of memory in an open for writing (the entry of #cmd("ufs_fopen") in the
_UFSD Reference_).

The screen shows the upgrade from 1.5.3. The upgrades from 1.5.0, 1.5.2 and
1.5.3 were run for this book, each on a test container with the previous release
installed from its own package. After the upgrades from 1.5.0 and 1.5.2, with
free lists that the old release had rebuilt, the first start showed
#cmd("UFSD158I") for every file system. After the upgrade from 1.5.3 it showed
none. The upgrade from 1.5.1 was not run for this book.

=== From 1.4.0 <ug-install-from14>

1.4.0 (#cmd("TUFS140")) installs into #cmd("UFSD.*") like this release, so
there is nothing to allocate and no #cmd("STEPLIB") to change. But this
release deletes only #cmd("TUFS150") to #cmd("TUFS153"), and a system that
went from 1.4.0 to 1.5.4 never had them. #cmd("TUFS140")
still owns #cmd("MOD(UFSD)"):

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

A plain install then changes nothing, and says so only where it is easy to
overlook. This is the #cmd("APPLY") step of the install job on such a system.
It ends with RC 00, there is no #cmd("HMA2380") and no #cmd("HMA2240"), and
every module reads #cmd("NOT SEL"):

#screen(raw(read("../ex/ug-install/apply-wall.txt")))

The server that is started afterwards is still 1.4.0: #cmd("UFSD000I") names
that version. Either install 1.5.0 first and this release after it (two
ordinary upgrades), or release the inventory by hand:

+ Stop UFSD with #cmd("/P UFSD").
+ Run the UCLIN job of the fallback in the removal chapter
  (@ug-remove-uclin) and nothing else. Do not run the dummy function
  (@ug-remove-dummy) and do not scratch the libraries (@ug-remove-scratch).
+ Run the steps in @ug-install-upload and @ug-install-job. Start UFSD and read
  #cmd("UFSD000I"): it must name the version and the commit you just
  installed.

*Run the UCLIN job before the install job.* If you ran the install job first,
as shown above, the SYSMOD stays received in SMP, and the fallback removes only
its entry in the target zone. The install job that you run after the fallback
then ends with RC 08 in the step #cmd("RECV"), because SMP says
#cmd("HMA3862 ** SYSMOD TUFS154 ALREADY RECEIVED"). The steps #cmd("APPLYCHK")
and #cmd("APPLY") do not run, and nothing is copied. Take the SYSMOD out of the
SMPPTS first, as the header of the install job says:

#screen(```
//UFSDRJ   JOB (SYS),'REJECT',CLASS=A,MSGCLASS=H
//REJECT  EXEC SMPAPP
//SMPCNTL  DD  *
 REJECT S(TUFS154) .
/*
```)

#cmd("HMA4081 SYSMOD TUFS154 NOT APPLIED OR NOT ACCEPTED") is what the
#cmd("REJECT") says, with RC 04, before
#cmd("HMA2270 REJECT PROCESSING SUCCESSFULLY COMPLETED").
The install job after it ends with #cmd("COND CODE 0000") and copies the four
modules.

Both orders were run on a throwaway system that had 1.4.0 installed under SMP
and its server running. The install job came first and did nothing, as shown
above. The fallback ended with RC 08, because of the ids that the system never
had (see the removal chapter). In the first system, the second install job ended
with RC 08 as described, the #cmd("REJECT") and a third install job followed,
and the server came up as 1.5.4. In the second system, the fallback came first,
the install job ended with #cmd("COND CODE 0000"), and the server came up as
1.5.4. In both, the first start rebuilt the free list of each file system
(#cmd("UFSD158I")).

=== From 1.3.0 <ug-install-from13>

1.3.0 (#cmd("TUFS130")) installs into #cmd("UFSD.*") already, so no name
changes, and there is nothing to allocate and no #cmd("STEPLIB") to change.
But this release deletes only #cmd("TUFS150") to #cmd("TUFS153"), so
#cmd("TUFS130") still owns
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

The hand route has not been run from 1.3.0 to 1.5.4. The UCLIN it relies on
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
  installed and not the data set behind it, so it resolves #cmd("LINKLIB") in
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
not been run from 1.2.x to 1.5.4. The alternative is to walk through the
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
one of these names, stop first. The allocation job fails on an existing
#cmd("UFSD.LINKLIB") or #cmd("UFSD.AUFSDLOD"), and the step #cmd("DELOLD") of
the install job scratches #cmd("UFSD.UFSDLOAD") and #cmd("UFSD.SAMPLIB").
Copy what you want out of them, or move the old library to another name.
That case has not been run.

== When Something Goes Wrong <ug-install-trouble>

#idx("troubleshooting", "installation")
#tab(caption: [Problems during installation and the first start])[
  #table(columns: (2.2in, 1fr),
    [Symptom], [Likely cause],
    [The allocation job fails because the data set exists.], [It was
      run before. Do not force it (@ug-install-alloc).],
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
      name the library that the #cmd("APPLY") wrote to.],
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
      it could not be read to the end. This is a medium or DCB problem, not a
      question of configuration.],
    [#cmd("UFSD105W PARMLIB: ROOT STATEMENT MISSING") and #cmd("UFSD061E").], [The member has
      no #cmd("ROOT") statement.],
    [#cmd("UFSD120E") for the root or a mount.], [The data set cannot be
      allocated. It does not exist, or it is in use. Create it first
      (@ug-disks).],
    [#cmd("UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx)").], [The data
      set exists, but its first block is not that of a UFS file system.
      It was not formatted with UFSFMT.],
    [#cmd("UFSD186E") or #cmd("UFSD187W").], [The data set is smaller than
      the file system, or its last block is damaged (@ug-ops-mount).],
    [#cmd("UFSD062E") or #cmd("UFSD124E").], [A check of the superblock
      failed. The data set was not formatted with UFSFMT, or it is damaged.],
    [S106 at the start on a new library.], [The XMIT was sent in text mode.
      Send it again in binary and run the install job again.],
  )
]

The meaning of every message, with the action, is in the appendix of the
_UFSD Reference_.
