# Removing UFSD

This is the supported way to take UFSD back off an MVS 3.8j system and free
its FMID for a re-install. The same procedure is chapter 9, "Removing UFSD",
of the _UFSD User's Guide_ (ML05-0001).

The main way lets SMP do the work: a dummy function, `TUFSDEL`, deletes every
release of UFSD, and the load modules leave both libraries with it. A way that
uses `UCLIN` alone stays as the [fallback](#the-fallback-uclin-alone); the
upgrade routes use it too.

> **If you are holding a 1.2.0 archive, its removal instructions are wrong.**
> Its `docs/installation.md` says to run `RESTORE` and then `REJECT`. Both are
> refused once the FMID has been accepted, which the install job of that archive
> does in the same run as the APPLY. Every archive from 1.2.1 on points here
> instead. From 1.5.3 on the accept is a job of its own, and what that changes
> is described [at the end of this document](#why-restore-and-reject-do-not-work).

> **Did you install a development build?** If its FMID is not one of the ids
> in the list [below](#what-this-release-put-on-the-system) (a build of the
> source tree that was 1.6.0-dev carries `TUFS160`), none of the jobs below
> names it. Go to
> [the section on development builds](#you-installed-a-development-build-with-a-later-fmid)
> first.

> **If you are upgrading rather than removing, you are in the wrong document.**
> A release deletes its predecessor as part of its own install, and the
> scratch step below would delete the libraries the new release installs into.
> See
> [Upgrading](https://github.com/mvslovers/ufsd/blob/main/docs/installation.md#10-upgrading-from-an-earlier-release).

## What this release put on the system

| | |
|---|---|
| FMID | `TUFS210` |
| Load modules | `UFSD`, `UFSDSVC`, `UFSDCLNP`, `UFSFMT`, `UFSFSCK`, `UFSMIGR` |
| Target library | `UFSD.LINKLIB` |
| DD name SMP knows the target library by | `UFSLINK` (releases 1.x: `LINKLIB`) |
| Distribution library | `UFSD.AUFSDLOD` |
| Sample library | `UFSD.SAMPLIB` |

Release 2.0.0 (`TUFS200`) and the two release candidates of 2.0.0, `TUFS2R1`
(2.0.0-rc1) and `TUFS2R2` (2.0.0-rc2), install through `UFSLINK` as well. The
install of 2.1.0 over any of them deletes its FMID. The jobs below name all of
these ids, so they also remove a system that has one of them.

**The screens in this document were taken with release 2.0.0** and the lists as
they were then. With 2.1.0 the installed release is `TUFS210` where a screen
shows `TUFS200`, and the lists of the jobs hold `TUFS210` as well.

The data set names carry no version (issue #71), so there is only one UFSD
installation on a system, whichever release put it there. Releases before 1.3.0
put the version into the names (`UFSD.V1R2M2.LINKLIB` and so on). If you find
data sets of this kind, add the qualifier to every name below, and the FMID is
the one of that release (`TUFS120` for 1.2.x).

The staging library `UFSD.UFSDLOAD` is not on the list, because the accept job
(`ufsd-<version>-accept.jcl`) scratches it in its last step. **If the accept
job never ran** (you installed, tried the product, and want it gone), the
library is still there, and step 5 scratches it with the others.

**Earlier releases left their FMIDs behind.** Each upgrade deletes the release
before it and leaves its id in the inventory as a mark, in both zones:

```
TUFS153   TYPE            = FUNCTION
          DELBY           = TUFS200
```

Release 2.1.0 leaves such a mark for every id of its `DELETE` list (`TUFS150` to
`TUFS154`, `TUFS2R1` and `TUFS2R2` of the release candidates, and `TUFS200`),
also on a system that never had them. A system that went from 1.2.x through 1.3.0, 1.4.0,
1.5.0, 1.5.1,
1.5.2, 1.5.3, 1.5.4 and 2.0.0 to 2.1.0 carries one mark for every step. Deleting the
id of the
current release and of its predecessor clears only the newest of them. Both ways
below therefore name **every id UFSD has ever used** (`TUFS110`, `TUFS120`,
`TUFS130`, `TUFS140`, `TUFS150`, `TUFS151`, `TUFS152`, `TUFS153`, `TUFS154`,
`TUFS2R1`, `TUFS2R2`, `TUFS200` and `TUFS210`), and you need not know which
releases the system has seen. The jobs are written for releases up to 2.1.0. If
a later release adds an id, it is added to every list here.

---

## 1. Stop the server

```
/P UFSD
```

The stop gives the SVC number back (`UFSD169I`) and frees the common storage.
If it says `UFSD097E`, `UFSD098W` or `UFSD170W`, it has kept the storage. In
that case, or if the server ended in another way and common storage is still
held, run `/S UFSDCLNP` before you go on; it gives back an SVC number that the
dead server still held. See chapter 8, "Recovery After a Failure", of the _UFSD
User's Guide_.

## 2. Delete the release with the dummy function

SMP deletes a function when a later function names it in a `DELETE` operand,
and it removes the load modules of the deleted function from the libraries on
the way. The job below receives, applies and accepts such a function.
`TUFSDEL` has no elements. It deletes all UFSD ids up to 2.1.0 in one `DELETE`
statement.

**`TUFSDEL` is not a release FMID.** No release of UFSD ships it, the job
brings it in by itself, and step 3 frees it again in the same flow. Do not use
it for anything else, and do not keep it on the system.

Three things in the job matter:

- The `APPLY` and the `ACCEPT` step each carry a `HMASMP.LINKLIB`, a
  `HMASMP.UFSLINK` and a `HMASMP.AUFSDLOD` statement. SMP deletes a module
  through the DD name it recorded when it installed it: `UFSLINK` for the
  releases from 2.0.0 on and for the release candidates, `LINKLIB` for every
  release before them.
  Submit the job with all three; one that the installed release does not use
  does no harm. The statements come
  after the `EXEC` statement and before `SMPCNTL`, in this order, as in the
  install job: `HMASMP.LINKLIB` overrides a statement of the procedure and has
  to stand first. What happens without one of them:
  - `HMASMP.LINKLIB`, on release 1.x: the `APPLY` still ends with return code 04
    and prints the same `HMA2240` lines, but it deletes from the library that
    the procedure names itself (`SYS1.LINKLIB` on the systems measured), and
    `UFSD.LINKLIB` keeps its members. The member list of the last step is the
    only proof. (Measured with release 1.5.2.)
  - `HMASMP.UFSLINK`, on release 2.0.0: the `APPLY` ends with return code 12
    and `HMA2833 ** UFSLINK DDCARD MISSING`, and nothing is deleted. Do not
    just correct the job and submit it again;
    [see below](#if-the-apply-ends-with-hma2833).
  - `HMASMP.AUFSDLOD`: the `ACCEPT` ends with return code 12 and
    `HMA2833 ** AUFSDLOD DDCARD MISSING`.
- The later steps run only on `COND=(4,LT,...)`. The `RECEIVE` ends with return
  code 04, because a function without elements raises `HMA3971`. With the usual
  `COND=(0,NE,...)` the job would stop right after the receive. The `ACCEPT`
  names the `RECEIVE` as well as the `APPLY`: when the `RECEIVE` fails, the
  `APPLY` is not run, and a condition on a step that was not run holds nothing
  back.
- The `++VER` statement is on two lines, and it has to stay so. SMP reads
  columns 1 to 72 of a card and nothing after them. With all ids on one line the
  card is far longer: measured with twelve ids, 117 characters, the `RECEIVE`
  ends with return code
  08 and the messages `HMA2032 ** SYNTAX ERROR IN CONTROL STATEMENT AT COL 68`
  and `HMA3962 ** SYSMOD TUFSDEL HAS NO ++VER MODIFICATION CONTROL STATEMENT`.
  The `APPLY` and the `ACCEPT` step are then not run, and nothing is removed.
  The first line of the job below is 59 characters long, the second 69.

Submit this job:

```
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
```

Read the three SMP steps one by one. The receive ends with return code 04:

```
 RECEIVE SELECT(TUFSDEL) .
----------++FUNCTION(TUFSDEL) .
----------++VER(Z038) DELETE(TUFS110,TUFS120,TUFS130,TUFS140,TUFS150,
----------   TUFS151,TUFS152,TUFS153,TUFS154,TUFS2R1,TUFS2R2,TUFS200) .
HMA3971    SYSMOD TUFSDEL HAS NO ELEMENTS
HMA3930    SYSMOD TUFSDEL SUCCESSFULLY RECEIVED
HMA2050    RECEIVE PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

The apply deletes the six load modules from the target library. After the accept
job it also ends with return code 04, because SMP does not find `TUFS200` in the
restore data set (`HMA2461`). On a system with a release candidate the line
names the id of that candidate, `TUFS2R1` or `TUFS2R2`:

```
 APPLY S(TUFSDEL) DIS(WRITE) .
HMA2240    SUCCESSFULLY DELETED LMOD UFSD ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDCLNP ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDSVC ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFMT ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFSCK ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSMIGR ON UFSLINK LIBRARY
HMA2270    APPLY PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFSDEL
HMA2461    SYSMOD TUFS200 NOT FOUND ON SMPSCDS LIBRARY
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

On a system with a release 1.x the same lines name `LINKLIB`, and the modules
are those of that release.

The accept deletes the six copies from the distribution library and ends with
return code 00:

```
 ACCEPT S(TUFSDEL) DIS(WRITE) .
HMA2240    SUCCESSFULLY DELETED MODULE UFSD ON AUFSDLOD LIBRARY
HMA2240    SUCCESSFULLY DELETED MODULE UFSDCLNP ON AUFSDLOD LIBRARY
HMA2240    SUCCESSFULLY DELETED MODULE UFSDSVC ON AUFSDLOD LIBRARY
HMA2240    SUCCESSFULLY DELETED MODULE UFSFMT ON AUFSDLOD LIBRARY
HMA2240    SUCCESSFULLY DELETED MODULE UFSFSCK ON AUFSDLOD LIBRARY
HMA2240    SUCCESSFULLY DELETED MODULE UFSMIGR ON AUFSDLOD LIBRARY
HMA2270    ACCEPT PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFSDEL
HMA2050    ACCEPT PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
```

**The result is in the last step, not in the return codes.** Both libraries
must list no member. Everything else is the proof that the job ran, not that the
work happened:

```
 LISTDS 'UFSD.LINKLIB' MEMBERS
UFSD.LINKLIB
--RECFM-LRECL-BLKSIZE-DSORG
  U     **    15040   PO
--VOLUMES--
  TK5RES
--MEMBERS--
 LISTDS 'UFSD.AUFSDLOD' MEMBERS
UFSD.AUFSDLOD
--RECFM-LRECL-BLKSIZE-DSORG
  U     **    15040   PO
--VOLUMES--
  TK5DLB
--MEMBERS--
```

If a step ends higher than 04, the following `APPLY` or `ACCEPT` step does not
run; the last step does, and shows what is still there. Read the output of the
failed step; do not repeat the job before you know what it did.

### If the APPLY ends with HMA2833

This is the case of release 2.0.0 and a job without `HMASMP.UFSLINK`, such as
the one of an earlier release of this document:

```
 APPLY S(TUFSDEL) DIS(WRITE) .
HMA2833 ** UFSLINK DDCARD MISSING
HMA3020    APPLY PROCESSING TERMINATED FOR SYSMOD TUFS200 - REASON = DELETE PROCESSING FAILURE
```

No load module was deleted, but the failed `APPLY` has already removed the
module entries of `TUFS200` from the target zone. A corrected job submitted
again cannot delete the load modules any more: its `RECEIVE` ends with return
code 08 (`TUFSDEL ALREADY RECEIVED`), and after a `REJECT` its `APPLY` ends
with return code 04 and deletes nothing from `UFSD.LINKLIB`, while its `ACCEPT`
empties `UFSD.AUFSDLOD`. Leave the dummy function and take the other way:

1. Take `TUFSDEL` out of the `SMPPTS` again:

   ```
   //UFSDREJ  JOB (SYS),'UFSD REJECT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
   //REJECT  EXEC SMPAPP
   //SMPCNTL  DD  *
    REJECT S(TUFSDEL) .
   /*
   //
   ```

2. Submit the job of [the fallback](#the-fallback-uclin-alone). It ends with
   return code 08, because the module entries that the failed `APPLY` removed
   are reported as not existing. Its `LIST` is the result.
3. [Scratch the libraries](#5-scratch-the-libraries). The load modules go with
   them.

**One member can be left over.** On a system that was moved to 2.0.0 by the
`UCLIN` [fallback](#the-fallback-uclin-alone) (from 1.4.0 or older), the member
`UFSDSSIR` of the old release is still in both libraries after this step. The
fallback took it out of SMP's inventory without touching the libraries, and
release 2.0.0 has no module of that name that SMP could replace. Nothing in
release 2.0.0 loads it. The last step then lists it:

```
 LISTDS 'UFSD.LINKLIB' MEMBERS
UFSD.LINKLIB
--RECFM-LRECL-BLKSIZE-DSORG
  U     **    15040   PO
--VOLUMES--
  TSO001
--MEMBERS--
  UFSDSSIR
 LISTDS 'UFSD.AUFSDLOD' MEMBERS
UFSD.AUFSDLOD
--RECFM-LRECL-BLKSIZE-DSORG
  U     **    15040   PO
--VOLUMES--
  TSO001
--MEMBERS--
  UFSDSSIR
```

Step 5 scratches both libraries and the member with them. If the libraries stay
(the section on development builds below), so does the member.

**What has been measured.** This job was run on TK5 test systems with a package
of release 2.0.0 built from this source tree: with a fresh installation of
release 2.0.0 (the screens of this step, taken again with `TUFS2R2` in the
list), with the release candidate 2.0.0-rc1
alone, on a system that went from 1.5.3 over 2.0.0-rc1 to 2.0.0, on one with
release 1.4.0 alone and on one that was moved from 1.4.0 by the fallback (the
leftover member above). Both libraries listed no member afterwards, apart from
that one. With `TUFS154` in the list, the job was run again on TK5 test
systems, after a
first install and an upgrade from 2.0.0-rc1, both accepted, and after an upgrade
from 1.5.4 before the accept job. An earlier form of the job, without
`TUFS2R1`, was also run on MVS/CE
and TK5 with a fresh installation, with an upgrade from 1.5.3 and with release
1.5.3 alone, and on an MVS/CE where the install job had run and the accept job
had not. In the state before the accept job the `APPLY` ends with return code 00
and prints no `HMA2461` line, and `UFSD.UFSDLOAD` is still there. A system with
more than one product in the same zones, and a dummy function with a `++MAC`
element instead of none have not been measured. With `TUFS2R2` in the lists,
the jobs of steps 2 and 3 were run on a TK5 test system on which 2.0.0-rc2 had
been installed over 2.0.0-rc1 and accepted: both libraries listed no member and
the `LIST` found none of the ids. The [fallback](#the-fallback-uclin-alone) was
run on MVS/CE with 2.0.0-rc2 installed over 1.5.4 and accepted: its `LIST` found
none of the ids either, and again on TK5 with 1.4.0 and a plain install of 2.0.0
(the output shown there). With `TUFS200` and `TUFS210` in the lists, the jobs of
steps 2 and 3 were run on a TK5 test system on which a package of 2.1.0 under a
throwaway id (named in the jobs in place of `TUFS210`) had been installed over
2.0.0 and accepted: both libraries listed no member and the `LIST` found none of
the ids. The fallback was then run on the same system after a new installation of
that package: its `LIST` found none of the ids either. Whatever the system, the
`LIST` in step 4 is the proof.

## 3. Free the ids

The dummy function has not made the ids free. It has left `TUFSDEL` itself in
both zones, with the status `REC APP ACC`, and a mark `DELBY = TUFSDEL` on every
id it deleted that no release had deleted before. This job removes the fourteen
entries from the CDS (what is applied)
and the ACDS (what is accepted). It changes the two SMP data bases and no
library:

```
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
```

Every `DEL` finds its entry, because the dummy function left a mark for every id
it named, also for those that the system never had. Both `UCLIN` steps end with
return code 00, and each `DEL` reports `HMA2550 UPDATE COMPLETE`. This is the
output of step `UCLCDS`:

```
 UCLIN CDS .
  DEL SYSMOD(TUFSDEL) .
HMA2550    UPDATE COMPLETE FOR TUFSDEL
  DEL SYSMOD(TUFS200) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS2R2) .
HMA2550    UPDATE COMPLETE FOR TUFS2R2
  DEL SYSMOD(TUFS2R1) .
HMA2550    UPDATE COMPLETE FOR TUFS2R1
  DEL SYSMOD(TUFS154) .
HMA2550    UPDATE COMPLETE FOR TUFS154
  DEL SYSMOD(TUFS153) .
HMA2550    UPDATE COMPLETE FOR TUFS153
  DEL SYSMOD(TUFS152) .
HMA2550    UPDATE COMPLETE FOR TUFS152
  DEL SYSMOD(TUFS151) .
HMA2550    UPDATE COMPLETE FOR TUFS151
  DEL SYSMOD(TUFS150) .
HMA2550    UPDATE COMPLETE FOR TUFS150
  DEL SYSMOD(TUFS140) .
HMA2550    UPDATE COMPLETE FOR TUFS140
  DEL SYSMOD(TUFS130) .
HMA2550    UPDATE COMPLETE FOR TUFS130
  DEL SYSMOD(TUFS120) .
HMA2550    UPDATE COMPLETE FOR TUFS120
  DEL SYSMOD(TUFS110) .
HMA2550    UPDATE COMPLETE FOR TUFS110
 ENDUCL .
HMA2050    UCLIN PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
```

Step `UCLACDS` gives the same. Any other message is not expected.

## 4. Read the LIST — this is the actual result

The last step of the job is the result. For every id, in both zones, it must
answer that the entry was not found. These are the first two of the twenty-eight
statements, as the step printed them:

```
 RESETRC .
 LIST CDS  SYSMOD(TUFSDEL) .
LIST     SELECT SUMMARY REPORT FOR SMPCDS
THE FOLLOWING SELECTED ENTRIES WERE NOT FOUND OR WERE NOT ELIGIBLE FOR PROCESSING
 TYPE        NAME
 SYSMOD      TUFSDEL
 LIST ACDS SYSMOD(TUFSDEL) .
LIST     SELECT SUMMARY REPORT FOR SMPACDS
THE FOLLOWING SELECTED ENTRIES WERE NOT FOUND OR WERE NOT ELIGIBLE FOR PROCESSING
 TYPE        NAME
 SYSMOD      TUFSDEL
```

The step must end with the highest return code 04. **Return code 04 together
with this answer means that the FMID is free**, and `TUFSDEL` with it. Both
zones count: an id gone from one and still in the other is not free. The
allocation job and the install job of the release run again after step 5, with
return code 00 in every step (measured after the removal of a fresh
installation).

**Read the stanzas, not the return code of the step.** A mark that is still
there answers with return code 00, so it does not raise the return code of the
step above the 04 that you expect. The job has twenty-eight `LIST` statements,
and all twenty-eight must show the id as not found. A stanza that names
`TYPE = FUNCTION` is an entry that is still there, whether it shows the status
`REC APP ACC` or only a `DELBY` of its successor. This is what the statements
`LIST CDS SYSMOD(TUFS200)` and `LIST CDS SYSMOD(TUFSDEL)` print after step 2,
before step 3 has run:

```
 LIST CDS  SYSMOD(TUFS200) .
SMPCDS   SYSMOD ENTRIES
  NAME
TUFS200   TYPE            = FUNCTION
          DELBY           = TUFSDEL

 LIST CDS  SYSMOD(TUFSDEL) .
SMPCDS   SYSMOD ENTRIES
  NAME
TUFSDEL   TYPE            = FUNCTION
          STATUS          = REC  APP  ACC
          FMID            = TUFSDEL
          DATE/TIME REC   = 26.363  10:14:14
                    APP   = 26.363  10:16:24
                    ACC   = 26.363  10:17:12
          DELETE VER(001) = TUFS110   TUFS120   TUFS130   TUFS140   TUFS150   TUFS151   TUFS152   TUFS153   TUFS154
                            TUFS2R1   TUFS2R2   TUFS200
```

## 5. Scratch the libraries

After step 2 the two libraries are empty, but they still exist. The allocation
job of the installation looks for both in the catalog first, in its step
`CHECK`: when one of them is cataloged, `CHECK` ends with return code 8, the
step `ALLOC` does not run, and nothing is allocated. Delete the libraries in a
job of your own:

```
  DELETE UFSD.LINKLIB  NONVSAM SCRATCH PURGE
  DELETE UFSD.AUFSDLOD NONVSAM SCRATCH PURGE
```

The server must be stopped (step 1). A library that a running UFSD has in its
`STEPLIB` is allocated to that job, and the `DELETE` of it ends with return
code 8:

```
IKJ56225I DATA SET UFSD.LINKLIB ALREADY IN USE, TRY LATER
IDC0551I **ENTRY UFSD.LINKLIB NOT DELETED
```

**If the accept job never ran,** the staging library `UFSD.UFSDLOAD` is still on
the system (the accept job scratches it in its last step). Add a third
statement for it:

```
  DELETE UFSD.UFSDLOAD NONVSAM SCRATCH PURGE
```

Leave that line out when the accept job did run: `IDCAMS` ends with return code
8 on a data set that is not there. Whether the library exists, you see in
ISPF 3.4 or in the job log of the accept job.

**Do this only when you remove UFSD for good.** After an upgrade, these are the
data sets that the next release installs into; leave them. `UFSD.SAMPLIB` may
stay. The install job scratches it itself the next time, as it does the
staging library.

## The fallback: UCLIN alone

Use this way when the dummy function cannot be used, and in the upgrade routes
of the installation guide, where the libraries must stay. After step 1, submit
this job instead of steps 2 and 3. It changes the two SMP data bases and no
library:

```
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
```

Every `DEL` that finds its entry reports `HMA2550 UPDATE COMPLETE`. An id that
was never in the zone is reported as `HMA2532` and `HMA2560`, and the step ends
with return code 08. That is expected for the ids your system never had; the
statements after it are still processed. It is no sign that a line did what you
wanted, and a step that ends with return code 08 can also hide a statement that
failed for another reason. Read every message, and take the `LIST` of step 4 as
the only proof. The statements for `UFSDSSIR` are there for a system that comes
from 1.5.4 or older; no release from 2.0.0 on has such a module.

The `DEL SYSMOD(...) MOD(...)` statements name both `TUFS210` and `TUFS200`,
because either release may own the modules. The set for the one that does not
reports `HMA2532` or `HMA3572` (`MOD ... TO BE DELETED FROM ENTRY DOES NOT
EXIST`), each followed by `HMA2560`. That is expected.

This is the
output of step `UCLCDS` on a system that had 1.4.0 installed and on which the
plain install job of 2.0.0 had run once (the wall that the installation guide
describes), so that `TUFS120` and `TUFS110` were never in its zone, and
`TUFS200` was applied and not accepted:

```
 UCLIN CDS .
  DEL SYSMOD(TUFS200) MOD(UFSD) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS200) MOD(UFSDSVC) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS200) MOD(UFSDCLNP) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS200) MOD(UFSFMT) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS200) MOD(UFSFSCK) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS200) MOD(UFSMIGR) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL MOD(UFSD) .
HMA2550    UPDATE COMPLETE FOR UFSD
  DEL MOD(UFSDSVC) .
HMA2550    UPDATE COMPLETE FOR UFSDSVC
  DEL MOD(UFSDCLNP) .
HMA2550    UPDATE COMPLETE FOR UFSDCLNP
  DEL MOD(UFSFMT) .
HMA2550    UPDATE COMPLETE FOR UFSFMT
  DEL MOD(UFSFSCK) .
HMA2550    UPDATE COMPLETE FOR UFSFSCK
  DEL MOD(UFSMIGR) .
HMA2550    UPDATE COMPLETE FOR UFSMIGR
  DEL MOD(UFSDSSIR) .
HMA2550    UPDATE COMPLETE FOR UFSDSSIR
  DEL LMOD(UFSD) .
HMA2550    UPDATE COMPLETE FOR UFSD
  DEL LMOD(UFSDSVC) .
HMA2550    UPDATE COMPLETE FOR UFSDSVC
  DEL LMOD(UFSDCLNP) .
HMA2550    UPDATE COMPLETE FOR UFSDCLNP
  DEL LMOD(UFSFMT) .
HMA2550    UPDATE COMPLETE FOR UFSFMT
  DEL LMOD(UFSFSCK) .
HMA2550    UPDATE COMPLETE FOR UFSFSCK
  DEL LMOD(UFSMIGR) .
HMA2550    UPDATE COMPLETE FOR UFSMIGR
  DEL LMOD(UFSDSSIR) .
HMA2550    UPDATE COMPLETE FOR UFSDSSIR
  DEL SYSMOD(TUFS200) .
HMA2550    UPDATE COMPLETE FOR TUFS200
  DEL SYSMOD(TUFS2R2) .
HMA2550    UPDATE COMPLETE FOR TUFS2R2
  DEL SYSMOD(TUFS2R1) .
HMA2550    UPDATE COMPLETE FOR TUFS2R1
  DEL SYSMOD(TUFS154) .
HMA2550    UPDATE COMPLETE FOR TUFS154
  DEL SYSMOD(TUFS153) .
HMA2550    UPDATE COMPLETE FOR TUFS153
  DEL SYSMOD(TUFS152) .
HMA2550    UPDATE COMPLETE FOR TUFS152
  DEL SYSMOD(TUFS151) .
HMA2550    UPDATE COMPLETE FOR TUFS151
  DEL SYSMOD(TUFS150) .
HMA2550    UPDATE COMPLETE FOR TUFS150
  DEL SYSMOD(TUFS140) .
HMA2550    UPDATE COMPLETE FOR TUFS140
  DEL SYSMOD(TUFS130) .
HMA2550    UPDATE COMPLETE FOR TUFS130
  DEL SYSMOD(TUFS120) .
HMA2532 ** SYSMOD ENTRY TUFS120 TO BE DELETED DOES NOT EXIST
HMA2560    UPDATE PROCESSING TERMINATED - UPDATE NOT COMPLETE
  DEL SYSMOD(TUFS110) .
HMA2532 ** SYSMOD ENTRY TUFS110 TO BE DELETED DOES NOT EXIST
HMA2560    UPDATE PROCESSING TERMINATED - UPDATE NOT COMPLETE
 ENDUCL .
HMA2050    UCLIN PROCESSING COMPLETED - HIGHEST RETURN CODE IS 08
HMA2050    HMASMP PROCESSING COMPLETED - HIGHEST RETURN CODE IS 08
```

Step `UCLACDS` gives the same, without the `LMOD` statements. In it, the
statements that name `TUFS200`, `UFSDSVC`, `UFSFSCK`, `UFSMIGR` and the ids that
this zone never had end with `HMA2532` and `HMA2560`, because nothing of 2.0.0
had been accepted there. Any other message is not expected.

**The two zones have a step each for a reason.** After a step has ended with
return code 08, SMP does not execute the next `UCLIN` of the same step: it
answers `HMA2293 ** CONTROL STATEMENT IGNORED DUE TO PREVIOUS ERROR` and does
nothing. With both blocks in one step, the ids that the system never had would
leave the ACDS untouched.

Then read the `LIST` as in step 4, here twenty-six statements without `TUFSDEL`,
and, if you remove UFSD for good, scratch the libraries as in step 5. `UCLIN`
changes only the inventory: until you scratch them, the load modules are still
in the target library, and the copies that SMP accepted are in the distribution
library.

**If the install job of the release ran before the fallback,** its received
function (`TUFS210` with 2.1.0) is still in the `SMPPTS`, and the fallback does
not touch that data set. The next install job then ends in its `RECV` step with
return code 08, and no later step runs. These are the lines of 2.0.0
(`TUFS200`):

```
 RECEIVE SELECT(TUFS200) .
----------++FUNCTION(TUFS200) .
HMA3862 ** SYSMOD TUFS200 ALREADY RECEIVED
HMA3902 ** SYSMOD TUFS200 SELECTED BUT COULD NOT BE RECEIVED
HMA3920    SYSMOD TUFS200 NOT RECEIVED
HMA2481    THE RECEIVE FUNCTION WAS REQUESTED - NO SYSMODS MEET SPECIFICATIONS
HMA2050    RECEIVE PROCESSING COMPLETED - HIGHEST RETURN CODE IS 08
```

Take it out of the `SMPPTS` first. The id in the job is the one of the release
whose install job ran: `TUFS210` for 2.1.0, `TUFS200` for 2.0.0. Put that id
into the `REJECT` and into the `LIST PTS` after it. This step takes the function
out of the `SMPPTS`, and nothing else:

```
//UFSDREJ  JOB (SYS),'UFSD REJECT',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//REJECT  EXEC SMPAPP
//SMPCNTL  DD  *
 REJECT S(TUFS210) .
/*
//
```

The `REJECT` ends with return code 04, as the fallback has already removed the
function from both zones. Again from 2.0.0:

```
 REJECT S(TUFS200) .
HMA4081    SYSMOD TUFS200 NOT APPLIED OR NOT ACCEPTED
HMA2270    REJECT PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFS200
HMA2050    REJECT PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

A `LIST PTS SYSMOD(TUFS210) .` (for 2.0.0: `TUFS200`) then does not find it,
and the install job runs with return code 00 in every step.

## You installed a development build with a later FMID

A development build is packaged under an id of its own. A current `mbt`
refuses to package a pre-release without one (`[smp] fmid` in `mbt.toml`), and
builds of the source tree that was 1.6.0-dev carry `TUFS160`. (A build of
2.0.0-dev from an older `mbt` is packaged under the id that `mbt` derives for
2.0.0, which is `TUFS200`: the main way names it. That case has not been run.)
The examples below were run with a package of this tree under the throwaway id
`TUFS160`. If you installed such a package by SMP, the system holds an id that
no release of this document knows. Neither the dummy function of step 2 nor the
lists of step 3 name it, so it stays in both zones, and it still owns the load
modules. Install a release only after you have cleaned it up as described here.

A package that was built with a throwaway id of your own is the same case with
another name. Wherever this section says `TUFS160`, read your id, and name it
in the same places.

Ask SMP which id owns the load module. This job lists the module in both zones:

```
//UFSDLST  JOB (SYS),'UFSD LIST',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 LIST CDS  MOD(UFSD) .
 LIST ACDS MOD(UFSD) .
/*
//
```

Read the `FMID` line of the stanza (the stanzas are shown in [step
6](#6-check-the-result)). UFSD has used these ids, and no others: `TUFS110`,
`TUFS120`, `TUFS130`, `TUFS140`, `TUFS150`, `TUFS151`, `TUFS152`, `TUFS153`,
`TUFS154`, `TUFS2R1` (2.0.0-rc1), `TUFS2R2` (2.0.0-rc2), `TUFS200` and
`TUFS210`. If the `FMID` is one of them, the system belongs to the main way above and this section is not for
you. If it is any other id, such as `TUFS160`, you are in the right section.

The steps are those of the main way, with two differences. `TUFS160` is named in
every list, and the libraries stay.

### 1. Stop the server

```
/P UFSD
```

If common storage is still held afterwards, run `/S UFSDCLNP` before you go on,
as in step 1 above.

### 2. Delete the development build with the dummy function

Submit the job of [step 2](#2-delete-the-release-with-the-dummy-function) with
one change: `TUFS160` is added to the `DELETE` operand, on a third line of the
`++VER` card. Everything else, the three `HMASMP` statements, the `COND` on the
later steps and the member list at the end, stays as it is there.

The card needs the third line: with `TUFS160` on it, the second line would be 77
characters long, and SMP reads columns 1 to 72 and nothing after them (see the
third point of step 2). A `RECEIVE` of the card on three lines ended with return
code 04 on TK5; the rest of this section was run with the lists of 2.0.0.

```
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
```

Read the three SMP steps as in step 2. The receive ends with return code 04 and
echoes the card. This is the echo of the run with the lists of 2.0.0, which held
`TUFS160` on the second line:

```
 RECEIVE SELECT(TUFSDEL) .
----------++FUNCTION(TUFSDEL) .
----------++VER(Z038) DELETE(TUFS110,TUFS120,TUFS130,TUFS140,TUFS150,
----------   TUFS151,TUFS152,TUFS153,TUFS154,TUFS160,TUFS2R1,TUFS2R2,TUFS200) .
HMA3971    SYSMOD TUFSDEL HAS NO ELEMENTS
HMA3930    SYSMOD TUFSDEL SUCCESSFULLY RECEIVED
HMA2050    RECEIVE PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

The apply deletes the six load modules of the development build and ends with
return code 04. The `HMA2461` line names `TUFS160`, the id that the system had
applied, and not `TUFS200` as in step 2. A build that was packaged before
release 2.0.0 changed the DD name of the target library was installed through
`LINKLIB`, and its lines name `LINKLIB`; the job has the statements for both.

```
 APPLY S(TUFSDEL) DIS(WRITE) .
HMA2240    SUCCESSFULLY DELETED LMOD UFSD ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDCLNP ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDSVC ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFMT ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFSCK ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSMIGR ON UFSLINK LIBRARY
HMA2270    APPLY PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFSDEL
HMA2461    SYSMOD TUFS160 NOT FOUND ON SMPSCDS LIBRARY
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

The accept prints the six `HMA2240` lines for `AUFSDLOD` of the development
build, as step 2 does for the modules of the release, and ends with return code 00.
Both member lists must be empty, as there.

**Check this step before you go on.** If the `RECEIVE` ended with 08, the job
removed nothing: the member lists of its last step still name the load
modules in both libraries. Do not run step 3 then, because `UCLIN` changes only
the inventory and leaves the load modules where they are. Fix the card and run
this step again. Go on when the `APPLY` and the `ACCEPT` have printed their
`HMA2240` lines and both member lists are empty.

### 3. Free the ids, with `TUFS160` in the lists

Submit the job of [step 3](#3-free-the-ids) with `TUFS160` added to the `DEL`
statements of both `UCLIN` blocks and to the `LIST` statements. In the job that
was run, with the lists of 2.0.0, `TUFS160` is the second `DEL` statement of each
block, right after `TUFSDEL` and ahead of `TUFS200`. In the `LIST` step it follows `TUFSDEL` in the
same way (`LIST CDS` for `TUFSDEL` and `TUFS160`, then `LIST ACDS` for both),
and the thirteen pairs for `TUFS210` down to `TUFS110` come after. Each zone now
takes fifteen `DEL` statements, `TUFSDEL` and the fourteen ids, and the `LIST`
step has thirty statements.

Both `UCLIN` steps end with return code 00, and all fifteen `DEL` statements of
each report `HMA2550 UPDATE COMPLETE`. The second zone needs no statement
beyond these. The step `UCLCDS` begins like this:

```
 UCLIN CDS .
  DEL SYSMOD(TUFSDEL) .
HMA2550    UPDATE COMPLETE FOR TUFSDEL
  DEL SYSMOD(TUFS160) .
HMA2550    UPDATE COMPLETE FOR TUFS160
  DEL SYSMOD(TUFS200) .
HMA2550    UPDATE COMPLETE FOR TUFS200
```

Step `UCLACDS` gives the same. Any other message is not expected.

Read the `LIST` as in [step 4](#4-read-the-list--this-is-the-actual-result):
all thirty statements must show their id as not found, and the step ends
with return code 04. A stanza with `TYPE = FUNCTION` for `TUFS160` is an entry
that is still there, in whichever zone it shows.

### 4. Do not scratch the libraries

Leave out step 5. The release installs into `UFSD.LINKLIB` and
`UFSD.AUFSDLOD`, which are empty now.

### 5. Install the release

Run step 5 of [installation.md](installation.md) with the install job of the
release package, which you upload as in step 3 there. **Do not run the
allocation job of step 4.** Both libraries exist, and it would end with return
code 8 and allocate nothing.

The steps of the install job end with return code 00. The `APPLY` copies each of
the modules of the release into `UFSD.LINKLIB`, and there is no `HMA2461` line.
These are the lines of the `APPLY` of release 2.0.0:

```
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSDCLNP - LMOD=UFSDCLNP - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSDSVC - LMOD=UFSDSVC - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSFMT - LMOD=UFSFMT - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSFSCK - LMOD=UFSFSCK - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSMIGR - LMOD=UFSMIGR - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
```

Then submit the
[accept job](installation.md#the-accept-job). It copies the modules into
`UFSD.AUFSDLOD`, with the same lines and `LIBRARY=AUFSDLOD`.

### 6. Check the result

List the members of both libraries: `UFSD`, `UFSDCLNP`, `UFSDSVC`, `UFSFMT`,
`UFSFSCK` and `UFSMIGR` must be in `UFSD.LINKLIB` and in `UFSD.AUFSDLOD`. Then
`LIST CDS MOD(UFSD) .` must show the `FMID` of the release you installed, and
not `TUFS160`. Start UFSD and read the banner; it must name the release, and
must not end in `-DEV`:

```
UFSD000I UFSD 2.0.0 (xxxxxxx) STARTING
```

A banner with `-DEV` after a clean install means that the server was loaded from
another library. A development build is deployed to `UFSD.DEV.LINKLIB`. If the
`STEPLIB` of your procedure names that library ahead of `UFSD.LINKLIB` (the
sample procedure of the release names `UFSD.LINKLIB` alone, so this is a change
you made), the server loads the copy there. The SMP steps above act on
`UFSD.LINKLIB` alone, so they leave that copy where it is. Delete the library,
or take it out of the `STEPLIB`, and start the server again. This has not been
measured for UFSD; it was measured on another product built the same way.

The two `LIST` statements show the release, in both zones, as the owner of the
module:

```
 LIST CDS MOD(UFSD) .
SMPCDS  MODULE ENTRIES
  NAME
UFSD      LASTUPD         = TUFS200  TYPE=ADD
          LIBRARIES       = DISTLIB=AUFSDLOD
          FMID            = TUFS200
          RMID            = TUFS200
          LMOD            = UFSD
 LIST ACDS MOD(UFSD) .
SMPACDS MODULE ENTRIES
  NAME
UFSD      LASTUPD         = TUFS200  TYPE=ADD
          LIBRARIES       = DISTLIB=AUFSDLOD
          FMID            = TUFS200
          RMID            = TUFS200
```

`TUFS160` and `TUFSDEL` are not found in either zone, and `TUFS140` is not found
in the target zone. `TUFS150`, `TUFS151`, `TUFS152`, `TUFS153`, `TUFS154`,
`TUFS2R1` and `TUFS2R2` are there, in both zones, with `DELBY = TUFS200`: that
is the mark which the release
leaves for the ids of its `DELETE` list, as described at the top of this
document, and not a rest of the development build.

**What happens without this section.** The 2.0.0 install job ends with return
code 00 in all its steps, and prints no warning. The accept job does the same.
In the `APPLY CHECK`, the `APPLY` and the `ACCEPT`, each of the six modules of
the development build is `NOT SEL`:
`TUFS160` still owns it, and `TUFS200` is installed but owns none of them. Their copies in both libraries are the old ones, `LIST CDS MOD(UFSD)` and
`LIST ACDS MOD(UFSD)` still show `TUFS160` as `FMID` and `RMID`, and the server
starts as the development build. A module that the development build does not
have has no owner, and SMP copies it (installation.md, "Coming from 1.4.0"):

```
UFSD000I UFSD 2.0.0-DEV (xxxxxxx) STARTING
```

The return codes do not tell you this. The banner and the `FMID` do.

**What has been measured.** The section was followed on a TK5 test system with
the jobs shown here: the development build (this source tree, packaged under the
throwaway id `TUFS160`) was installed and accepted by SMP first, and release
2.0.0 was then installed and accepted. The server was not started. The control
run without the section, and the banner above, are from an earlier run whose
jobs did not yet name `TUFS2R1`; its server was started only to read the banner,
and the start ended there, because the disks of that system were of format 1.

**What has not been measured.** A system that really went through the earlier
releases, a second development build installed over the first (`TUFS160`, then
a later id), a throwaway id of your own instead of `TUFS160`, a development
build installed over a system that already holds release 2.0.0, MVS/CE, the
removal without a release afterwards (see below), and a copy in
`UFSD.DEV.LINKLIB`.

### If you want to remove UFSD and not install a release

Steps 1 to 3 above clear the development build from both zones and both
libraries. UFSD is then gone from SMP, apart from the two empty libraries, which
step 5 of the main way [scratches](#5-scratch-the-libraries). That combination,
steps 1 to 3 of this section followed by step 5 of the main way, has not been
run. Check it as you check the main way: the libraries are gone, and `LIST CDS
MOD(UFSD)` and `LIST ACDS MOD(UFSD)` find nothing.

## What is not removed, because SMP never owned it

- The procedures and the member of the configuration that you copied into the
  procedure library and the parameter library of the system. The member holds the
  `SVC` statement, if you named an SVC number.
- The entry for `UFSD.LINKLIB` in the APF list, if you made one.
- **`UFSD.DEV.LINKLIB`**, if you deployed a development build there. SMP never
  wrote it, and neither the steps above nor the install of a release clear it.
- **Your file systems.** The data sets that `ROOT` and `MOUNT` name in the
  member hold your files. None of the steps above touches them.

Those are yours to delete.

---

## Why `RESTORE` and `REJECT` do not work

Worth knowing, because the messages point away from the cause. Since 1.5.3 the
install job ends after the `APPLY`, and the `ACCEPT` is the accept job's step.
So the answer depends on which of the two jobs has run.

**After the accept job** neither way back is open. `RESTORE` refuses a SYSMOD
that has been accepted. On a first install, where the function deletes nothing,
the messages are:

```
HMA2452 ** SYSMOD TUFS200 SELECTED FOR RESTORE HAS BEEN ACCEPTED
HMA2462 ** SYSMOD TUFS200 NOT FOUND ON SMPPTS LIBRARY
```

`HMA2452` is the `RESTORE` (return code 12). The `REJECT` that follows fails for
a reason that looks unrelated: `HMA2462` says that the SYSMOD is not on the
`SMPPTS` data set, although the job received it from there. After an upgrade the
`RESTORE` is refused with `HMA2452 … DELETES SYSMODS` instead, see below.

The cause of the `HMA2462`, on the system where this was measured, is the option
`PURGE=YES` in the system entry of the `SMPPTS`. With it, SMP deletes a SYSMOD
from the PTS as soon as it has accepted it. The entry shows with `LIST PTS .`:

```
SMPPTS  SYSTEM ENTRY

SYSTEM    OPTIONS         = PAGELEN=0061  PEMAX=9999  PURGE=YES  REJECT=YES
```

**Before the accept job**, after the install job alone, the function is applied
and not accepted. What `RESTORE` does then depends on what the function
replaced:

- **First install.** `RESTORE` works. It deletes the six load modules from
  `UFSD.LINKLIB` (with the three `HMASMP` statements of step 2 in the job) and
  takes the function out of the target zone, and it ends RC 00. Without the
  `HMASMP.UFSLINK` statement it ends RC 12 with `HMA2832 ** UFSLINK DDCARD
  MISSING FOR LOAD MODULE UFSD IN SYSMOD TUFS200` and deletes nothing; the same
  job with the statement then works. These are the lines of the job with the
  statements:

  ```
 RESTORE S(TUFS200) .
HMA2240    SUCCESSFULLY DELETED LMOD UFSD ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDCLNP ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDSVC ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFMT ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFSCK ON UFSLINK LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSMIGR ON UFSLINK LIBRARY
HMA2270    RESTORE PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFS200
HMA2050    RESTORE PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
  ```

  It also takes the function out of the `SMPPTS`, so a `REJECT` after it finds
  nothing (`HMA2462`). Run the install job again to start over. The accept job
  does not run after a `RESTORE`: its `GUARD` step ends RC 04, because the
  function is no longer in the target zone, and the `NOTAPPL` step ends RC 08,
  so that the `ACCEPT` step does not run. **The marks stay.** The `RESTORE`
  leaves the marks of the ids of the `DELETE` list (`DELBY = TUFS200`) in the
  target zone. SMP then sees an install
  over entries that exist, and a `RESTORE` of the install job that follows is
  refused as in an upgrade (`DELETES SYSMODS`). Take that second install out
  with the dummy function and the `UCLIN` of this document.
- **Upgrade.** `RESTORE` is refused, before the accept job just as after it,
  because the function deletes the entry of its predecessor:

  ```
 RESTORE S(TUFS200) .
HMA2452 ** SYSMOD TUFS200 SELECTED FOR RESTORE DELETES SYSMODS
HMA3703 ** RESTORE PROCESSING TERMINATED BECAUSE FUNCTION SYSMOD TUFS200 FAILED
HMA2050    RESTORE PROCESSING COMPLETED - HIGHEST RETURN CODE IS 12
  ```

  `REJECT` is no way back either: on an applied function it prints
  `HMA4081 … NOT APPLIED OR NOT ACCEPTED`, ends RC 04, and takes the function
  out of the `SMPPTS` only. The target zone still holds it as applied (`REC
  APP`), the modules stay the owner's, and nothing was removed.

**Do not `REJECT` between the two jobs after an `APPLY` that succeeded.** An
`APPLY` that failed in an upgrade and left `UFSD.LINKLIB` empty is a different
case: there `REJECT` is the first step of the way back, see
[If the `APPLY` failed and `UFSD.LINKLIB` is empty](installation.md#if-the-apply-failed-and-ufsdlinklib-is-empty)
in the installation guide. After a successful `APPLY`, the `REJECT` takes the
function out of the `SMPPTS` and leaves it applied, so the accept job has nothing
to accept. Its `GUARD` step ends RC 00, because the function is in the target
zone, and its `ACCEPT` ends RC 12:

```
HMA4012 ** SYSMOD TUFS200 SELECTED FOR ACCEPT NOT FOUND ON SMPPTS LIBRARY
```

This was measured on a first install. To go on, submit the install job again,
which receives and applies the function once more (measured over an upgrade:
return code 00 in every step), and then the accept job.

So the one case that the accept job's separate step opens is the first install
that you want to take back before you accept it. Everything else ends in the
dummy function `TUFSDEL` and the `UCLIN` of step 3, as described above. They
work in both states: the function is applied, accepted or not. Before the accept
job the distribution library is still empty (first install), and the `ACCEPT`
of `TUFSDEL` has nothing to delete there and ends RC 00. The staging library
stays, which is why step 5 has a statement for it.

Two things have not been measured: a system with `PURGE=NO`, and a `REJECT`
after the `ACCEPT` there. No `UCLIN` statement was found that changes the system
entry, so this document does not change it. It removes the FMID in ways that do
not need the PTS.

**What this was measured with.** The statements about the two states were
measured on a TK5 test container (HMASMP LVL 04.48) with a package of release
2.0.0 built locally with mbt 3.0.1 (`FMID TUFS200`, `DELETE(TUFS153,TUFS152,
TUFS151,TUFS150)`). The `HMA2452` and `HMA2462` lines above and the `PURGE=YES`
entry are from this system. The refusal on an upgrade was measured over an
accepted 1.5.3 that had been installed from its published package.

## Why the accept job exists

The `ACCEPT` fills the distribution library, which is the base a later
`RESTORE` of a **PTF** returns to. Without it, a `RESTORE` would delete the
module rather than revert it, because there would be no previous level to go
back to. The price is what this document is about: once the FMID has been
accepted, `RESTORE` refuses it and `REJECT` fails (on the system where this was
measured). Since 1.5.3 you take that step yourself, after you have tried the
product, with the accept job. The dummy function `TUFSDEL` and the `UCLIN` of
step 3, as described above, are what take it out again, accepted or not.
