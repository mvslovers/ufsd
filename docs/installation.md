# UFSD Installation Guide

This guide installs UFSD on an MVS 3.8j system (TK4-, TK5, MVS/CE, or a custom
Hercules build) from the release distribution archive.

The installation is managed by **SMP Release 4** — the SMP that ships with
MVS 3.8j, not SMP/E. That means the system keeps a record of what was
installed, and there is a supported way back out (see
[Removing UFSD](#11-removing-ufsd)).

## Getting help

**Report problems as a GitHub issue:**
<https://github.com/mvslovers/ufsd/issues>

That is the only place bug reports are tracked. Please include the two build
stamps UFSD writes at startup (`UFSD000I` and `UFSD005I`, see
[step 8](#8-start-and-verify)) — they identify the exact build — plus the
console messages and, for an install problem, the job output.

**Questions and general support** are on Discord:
<https://discord.gg/gaUAFKGCR>

## The manuals

This guide is complete for installing, upgrading and removing UFSD. For
everything else there are two manuals: the _UFSD User's Guide_ (ML05-0001) and
the _UFSD Reference_ (ML05-0002). They are attached to each release from 1.5.0
on as `ml05-0001-<edition>.pdf` and `ml05-0002-<edition>.pdf` (the copy that
came with 1.5.0 is an early draft), and their
sources are in `docs/books` in the repository. Where this guide sends you to a
chapter, it means one of these.

---

One placeholder is used throughout:

| | |
|---|---|
| `<version>` | the release, e.g. `2.0.0` — it appears in every shipped file name |

It is already filled in inside the shipped jobs; you only need it to recognise
which file is which.

The **dataset names carry no version**. `UFSD.LINKLIB` is `UFSD.LINKLIB` in
every release, so the `STEPLIB` in your procedure, any client JCL naming it,
and an APF entry for it are written once and never again (issue #71). The
trade is that there is no side-by-side install: an upgrade replaces what is
there. There is no way back to the previous release: a release deletes its
predecessor, and SMP refuses a `RESTORE` of a function that deletes another one,
before the accept job has run and after it. Only a first install, which deletes
nothing, can be taken out again with `RESTORE`, until you submit the accept job
(see [step 5](#5-install) and [section 11](#11-removing-ufsd)). To take UFSD out
of the system, follow section 11.

---

## 1. What is in the archive

| File | What it is |
|------|------------|
| `README.md` | this guide |
| `ufsd-<version>-load.xmit` | the load modules (six from release 2.0.0), as a TSO RECEIVE-ready XMIT |
| `ufsd-<version>-samplib.xmit` | the sample library: procedures, config pattern, format job, check job, conversion job |
| `ufsd-<version>-alloc.jcl` | allocates the datasets SMP installs into — **run once** |
| `ufsd-<version>-inst.jcl` | receives everything and applies it; ends after the `APPLY` — repeatable |
| `ufsd-<version>-accept.jcl` | accepts the function once you have tried it, and scratches the staging library — submit **after** the install job, once |

The load modules are `UFSD` (the server), `UFSDSVC` (the SVC routine, which
UFSD loads into common storage), `UFSDCLNP` (recovery utility), `UFSFMT` (disk
format utility), `UFSFSCK` (consistency check and repair of a disk of
format 2) and `UFSMIGR` (conversion of a disk of format 1 to format 2).
`UFSDSVC`, `UFSFSCK` and `UFSMIGR` come with release 2.0.0. `UFSDSVC` replaces
`UFSDSSIR`, the SSI router of the earlier releases, which is not part of the
product any more.

The separate release asset `ufsd-<version>-lib.tar.gz` is **not** part of this
archive and is not needed to install UFSD — it is for building client programs
against `libufs`, see [Building clients](#12-building-clients).

Where everything ends up:

```
UFSD.LINKLIB     the load modules -- point STEPLIB here
UFSD.SAMPLIB     the patterns you copy from in step 6
UFSD.AUFSDLOD    SMP's distribution library (not a way back to the previous release)
```

SMP does not record data set names, only the DD name it installed a module
through. For `UFSD.LINKLIB` that name is **`UFSLINK`** from release 2.0.0 on,
and it is what the messages show (`LIBRARY=UFSLINK`). Releases 1.x used
`LINKLIB`, the name the SMP procedures use for `SYS1.LINKLIB`: an SMP run with
those procedures and no statement of its own acted on the system library. An
SMP job of your own that changes the installed modules of release 2.0.0, a
`RESTORE` for example, needs
`//HMASMP.UFSLINK DD DISP=SHR,DSN=UFSD.LINKLIB`; without it SMP stops with
`UFSLINK DDCARD MISSING`.

---

## 2. Prerequisites

- **MVS 3.8j** on Hercules, up and IPLed, with SMP 4 usable (the `SMPREC` and
  `SMPAPP` procedures and the `SYS1.SMP*` datasets — present on TK4-/TK5 and
  MVS/CE as shipped).
- A userid authorised to submit jobs, to update a PROCLIB in the started-task
  concatenation, and to update a PARMLIB.
- A way to upload a **binary** file to the host — see step 3.
- Roughly 15 cylinders of DASD for the product datasets.
- One free SVC number. Clients reach UFSD through an SVC, number 238 unless you
  name another in step 6. UFSD takes the number at the end of its start and
  gives it back when it stops. If the number is held by something else, UFSD
  does not start (`UFSD168E`).

### Authorisation

UFSD enters supervisor state and works in key-0 CSA, so it has to run
authorised. It obtains that itself at startup (`clib_apf_setup()`), which is
why it runs on a stock TK4-/TK5 with no APF entry — but that path goes through
**SVC 244, which comes from RAKF**. The start then shows
`UFSD007I AUTHORIZED BY SVC (MODULE KEY 8)`. On a system without RAKF the SVC
is not available and the start ends with:

```
UFSD091E APF SETUP FAILED RC=n (STEPLIB NOT APF AUTHORIZED?)
```

The clean alternative is to add `UFSD.LINKLIB` to the APF list in
`SYS1.PARMLIB(IEAAPF00)`. On MVS 3.8j the APF list is only read at IPL, so the
entry costs one IPL — once. The library name does not change between releases,
so no later upgrade asks for another one. The start then shows
`UFSD007I AUTHORIZED BY LIBRARY (MODULE KEY 0)`.

Release 1.5.0 was tested on the RAKF route. A start from an APF-authorized
library was not run for that release, and neither was changing the APF list on
MVS/CE.

The two routes are not quite the same underneath. UFSD is link-edited AC(1),
so from an APF-authorized library the job step is already authorized when
program fetch runs, and MVS obtains the job pack area in **key 0** — the
module's own storage is then read-only for the STC, which runs key 8. Via
SVC 244 the module is fetched key 8 and `JSCBAUTH` is set afterwards, which
does not relabel storage already allocated. UFSD therefore keeps no writable
data in module storage; releases up to 1.2.0 did, and abend S0C4 during
startup on the APF route (issue #64).

If neither applies to your system, resolve it before step 5: an install that
completes cleanly will still not start.

---

## 3. Upload the two XMIT files

Both `.xmit` files are EBCDIC NETDATA streams. Upload them **in binary** — no
ASCII/EBCDIC translation, no CRLF conversion — into sequential datasets with
`RECFM=FB LRECL=80 BLKSIZE=3120`.

**The dataset names are yours to choose.** The install job names them on its
own `RECEIVE` commands, so nothing depends on what you call them; you will
enter them once in step 5. This guide uses `IBMUSER.UFSD.LOAD.XMIT` and
`IBMUSER.UFSD.SAMP.XMIT`.

Whether you have to allocate them first depends on the upload path: the
mvslovers **ftpd** and **IND$FILE** create the dataset from the attributes you
supply, mvsMF and most other FTP servers need it to exist. Where a method says
*pre-allocate*, allocate both as `DSORG=PS, RECFM=FB, LRECL=80, BLKSIZE=3120`,
primary ~50 tracks, secondary 20 (TSO or ISPF 3.2).

Pick **one** method:

### a) FTP — mvslovers/ftpd (no pre-allocation)

If the system runs the mvslovers **ftpd** (default port 2121), log in, switch
to binary, and `put` — it creates the datasets:

```
ftp -P 2121 your-mvs-host
> binary
> put ufsd-<version>-load.xmit    'IBMUSER.UFSD.LOAD.XMIT'
> put ufsd-<version>-samplib.xmit 'IBMUSER.UFSD.SAMP.XMIT'
> quit
```

(A `quote site …` is accepted but its parameters are ignored — you do not need
it.)

### b) mvsMF (z/OSMF-compatible REST API), via zowe

If mvsMF is installed (e.g. you also run HTTPD/mvsMF). It requires the datasets
to **exist first**, so *pre-allocate*, then:

```
zowe zos-files upload file-to-data-set ufsd-<version>-load.xmit \
     "IBMUSER.UFSD.LOAD.XMIT" --binary
zowe zos-files upload file-to-data-set ufsd-<version>-samplib.xmit \
     "IBMUSER.UFSD.SAMP.XMIT" --binary
```

### c) Another FTP server (pre-allocate)

*Pre-allocate* both datasets, then transfer **binary** into them — a plain
`binary` + `put`. Any `SITE` keywords for dataset attributes vary between
MVS 3.8j TCP/IP stacks (they are **not** the z/OS syntax); pre-allocating makes
them unnecessary.

### d) IND$FILE (3270 emulator)

No pre-allocation needed. Use your emulator's file transfer in **binary** mode
(no ASCII/CRLF translation) with `RECFM=FB LRECL=80 BLKSIZE=3120`. The exact
option syntax is client-dependent — consult its file-transfer documentation.

---

## 4. Allocate the product datasets

**On TK5 Update 6 `UFSD.LINKLIB` is there already**, and SMP does not know it.
Rename it first: see [TK5 Update 6](#tk5-update-6).

Open `ufsd-<version>-alloc.jcl`. It allocates its two libraries on volumes that
you name, and not on whatever `SYSDA` picks. The two volumes are the parameters
of the procedure on its `PROC` statement:

| Parameter | Volume of | Default |
|-----------|-----------|---------|
| `TGTVOL` | `UFSD.LINKLIB`, the library that SMP installs into | `MVSRES` |
| `DLBVOL` | `UFSD.AUFSDLOD`, the distribution library that the accept job fills | `SMP000` |

The defaults are the volumes of an MVS/CE system. **On TK5 write
`TGTVOL=TK5RES` and `DLBVOL=TK5DLB`**, either on the `PROC` statement or on the
`EXEC ALLOC` statement. A volume that is not mounted does not fail the job, it
holds it: the console shows `IEF238D … REPLY DEVICE NAME OR 'CANCEL'` and the
job waits. Reply `CANCEL`, correct the volume and submit the job again.

If the system already has an entry in `SYS1.PARMLIB(IEAAPF00)` for a library of
this product, set `TGTVOL` to the volume of that entry: the entry is "dsname
volser", and a library of the same name on another volume holds the modules and
is not APF-authorized. The job does not read the list.

Apart from the volumes and the space (in cylinders, on purpose: a track primary
reaches the 16-extent limit long before the volume is full) there is nothing to
edit. The job has two steps. `CHECK` looks in the catalog first: on a first run
it prints `IDC3012I ENTRY … NOT FOUND` for both libraries, and that is the
answer wanted. `ALLOC` creates `UFSD.LINKLIB` and `UFSD.AUFSDLOD` and nothing
else. The libraries the next step receives into are deliberately **not**
allocated here: TSO RECEIVE creates its own target and refuses to merge into an
existing dataset.

Expect `COND CODE 0000` for both steps.

> **Run this once ever — not once per release.** Since the names carry no
> version, a later upgrade finds both datasets already there and must skip
> this step. If you run it again, `CHECK` lists the libraries and ends
> `COND CODE 0008`, `ALLOC` is not run and nothing is allocated.
>
> There is no DELETE step in it, on purpose. After the accept job,
> `UFSD.AUFSDLOD` holds SMP's accepted copy of every module (and after an
> upgrade it holds the previous release's copy until then); a re-run that
> scratched it would leave the SMP inventory reporting an install that is no
> longer on the system, and nothing would say so. To start over, remove the
> SYSMOD first — see [Removing UFSD](#11-removing-ufsd).

---

## 5. Install

Open `ufsd-<version>-inst.jcl` and replace the two placeholder dataset names
with what you uploaded in step 3:

```
  RECEIVE INDSN('CHANGE.ME.UFSDLOAD') -      <- IBMUSER.UFSD.LOAD.XMIT
  RECEIVE INDSN('CHANGE.ME.SAMPLIB') -       <- IBMUSER.UFSD.SAMP.XMIT
```

On TK5 those are the only lines you have to change. **On MVS/CE, TSO RECEIVE
also needs a volume to allocate on**: add a `VOLUME()` operand to both of these
`RECEIVE` commands (steps `RECV1` and `RECV2`) — `PUB000` on a stock MVS/CE,
or another volume of yours:

```
  RECEIVE INDSN('IBMUSER.UFSD.LOAD.XMIT') -
    DATASET('UFSD.UFSDLOAD') -
    VOLUME('PUB000')
```

Submit it.

The job runs six steps. Each SMP step is conditional on every SMP step before
it, so none runs behind a failed or skipped one. **It ends after the `APPLY`**:
the function is applied, not accepted. The accept is a job of its own,
`ufsd-<version>-accept.jcl`, which you submit when you have tried the product
(see [The accept job](#the-accept-job) below). A package before 1.5.3 had five
files and one job whose last two steps were `ACCEPT` and `CLEANUP`.

| Step | What it does |
|------|--------------|
| `DELOLD` | scratches the RECEIVE targets, so the job can be re-run |
| `RECV1` | load XMIT → `UFSD.UFSDLOAD` (a staging library) |
| `RECV2` | samplib XMIT → `UFSD.SAMPLIB` |
| `RECV` | receives the SYSMOD into the SMP inventory |
| `APPLYCHK` | dry run — `APPLY` only proceeds if this ends RC 0 |
| `APPLY` | copies the load modules into `UFSD.LINKLIB` |

The SYSMOD travels inline in the job — there is no third file to upload.

**What a good run looks like.** On a fresh install, every step `COND CODE 0000`,
and in the SMP output:

```
HMA3930    SYSMOD <fmid> SUCCESSFULLY RECEIVED
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=UFSLINK
           - RETURN CODE=00                          (and one per module)
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
```

The status report that follows lists the predecessors as `DELETED` even on a
fresh install, because the SYSMOD names them in its `DELETE` operand:

```
SYSMOD   STATUS    TYPE      FMID     REQUISITE AND SUPEDBY SYSMODS
TUFS150  DELETED   FUNCTION
TUFS151  DELETED   FUNCTION
TUFS152  DELETED   FUNCTION
TUFS153  DELETED   FUNCTION
TUFS154  DELETED   FUNCTION
TUFS2R1  DELETED   FUNCTION
TUFS2R2  DELETED   FUNCTION
TUFS200  DELETED   FUNCTION
TUFS210  APPLIED   FUNCTION  TUFS210
```

The element report that follows it has one line for each of the six modules:
`APPLIED`, `TUFS210` as FMID and RMID, and `UFSLINK` as the library.

An upgrade ends the `APPLY` with RC 04 (`HMA2461`) instead, and that is also
correct — see [section 10](#10-upgrading-from-an-earlier-release). The job
ends with the `APPLY`: on a fresh install it ends `COND CODE 0000`, after an
upgrade `COND CODE 0004`.

**Then list the members, and treat that as the result.** SMP reports the
library by **ddname**, and a ddname says nothing about which dataset was behind
it — and an install that owns none of its elements ends RC 00 from top to
bottom with an empty library. ISPF 3.4 does it, or submit this:

```
//UFSDLIST JOB (SYS),'UFSD MEMBERS',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//LIST    EXEC PGM=IEHLIST
//SYSPRINT DD  SYSOUT=*
//DD1      DD  DISP=SHR,DSN=UFSD.LINKLIB
//SYSIN    DD  *
 LISTPDS DSNAME=UFSD.LINKLIB,VOL=SYSDA=<volser>
/*
//
```

`UFSD`, `UFSDCLNP`, `UFSDSVC`, `UFSFMT`, `UFSFSCK` and `UFSMIGR` must all be there. On a
system that had an earlier release the library can show more than that: a member
of an older release that SMP does not own stays where it is. After an upgrade
from 1.5.x `UFSDSSIR` is gone, because the SYSMOD deletes it (`HMA2240`, see
[section 10](#10-upgrading-from-an-earlier-release)).

If the listing is empty while the job log said success, the `APPLY` printed
`NOT SEL` instead of `HMA2380`: some other SYSMOD owns those module names in
the SMP inventory. A release deletes **only the FMIDs of its `DELETE` list**
(for 2.1.0: `TUFS200` of release 2.0.0, `TUFS154` to `TUFS150`, and `TUFS2R1` and
`TUFS2R2` of the release candidates 2.0.0-rc1 and 2.0.0-rc2), so the owner is
cleared as part of the install only when you come from one of them. The usual
cause is skipping a release: a
system still on 1.4.0 (`TUFS140`), 1.3.0 (`TUFS130`) or 1.2.x (`TUFS120`)
installing 2.1.0 -- see section 10, which starts with the check that tells the cases apart. Otherwise the names were
claimed by something this release does not know about: a test install under a
throwaway id, or ufsd 1.1.x, which was never released but was applied on at
least one system under `TUFS110`. `LIST CDS MOD(UFSD) .` names the owner;
the `UCLIN` job in the fallback of
[uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md#the-fallback-uclin-alone)
removes it.

On a system that still has an older release installed, the listing is not empty
even then: the members of the old release are in the library, and `UFSDSVC` and
`UFSFSCK` and `UFSMIGR`, which no older release has, are copied all the same (section 10,
"Coming from 1.4.0").

SMP **copies** these modules rather than re-binding them, which is why the
authorisation code and the link attributes are exactly what the build produced.

### If the `APPLY` failed and `UFSD.LINKLIB` is empty

This was measured with release 2.0.0, whose FMID is `TUFS200`, and the messages
below are those of that run. With 2.1.0 the release being installed is `TUFS210`:
read `TUFS210` for `TUFS200` in them. The `REJECT` job names `TUFS210`.

In an upgrade the `APPLY` deletes the modules of the old release before it
copies the new ones. If the copy fails, the step ends with return code 12,
`UFSD.LINKLIB` is empty and the server cannot be started. You recognise the
state by this:

- The step `APPLY` of the install job ends with `COND CODE 0012`. The SMP output
  shows the deletes (`HMA2240`), then for each of the six modules

  ```
  HMA2382 ** COPY FAILED - MOD=UFSD - LMOD=UFSD - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=08
  ```

  and `HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 12`.
- `UFSD.LINKLIB` has no member (the `UFSDLIST` job above).
- `/S UFSD` ends with `IEF450I UFSD UFSD - ABEND S806 U0000`.
- `LIST CDS SYSMOD(TUFS200) .` shows `STATUS = REC  APP  ERR`. The `APP` does
  not mean that anything is installed.

Submitting the install job again does not help: `RECV` ends with RC 08
(`HMA3862 ** SYSMOD TUFS200 ALREADY RECEIVED`) and `APPLY` does not run. It does
no harm either. `RESTORE` is not a way out, although the header of the install
job names it for an applied function: SMP refuses it with `HMA2452`, because the
function deletes others.

> **A defect** ([mbt#407](https://github.com/mvslovers/mbt/issues/407)): **do
> not submit the accept job in this state.** `GUARD` does not stop it, although
> the header of the job says that it stops after an `APPLY` that ended with 8 or
> 12. `ACCEPT` can end with RC 12 after it has deleted the accepted modules of
> the old release from `UFSD.AUFSDLOD`. After a second run of the install job it
> can end with RC 00, and `UFSD.LINKLIB` is still empty.

**The way back** was the same over both predecessors it was run with, 1.5.4 and
2.0.0-rc2. It has not been run over 2.0.0. Leave UFSD stopped. Look for
the cause of the failed copy and remove it: the `IEBCOPY` messages of the
`APPLY` step, under the DD name `COPPRINT`, name it. `UFSD.UFSDLOAD` needs no
repair, because the install job scratches it and receives it again. The two data
sets you uploaded in step 3 must still exist; if not, upload the files again.

1. Take the SYSMOD out of the `SMPPTS`:

   ```
   //UFSDREJ  JOB (SYS),'UFSD REJECT',
   //             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
   //             REGION=4096K
   //REJECT  EXEC SMPAPP
   //SMPCNTL  DD  *
    REJECT SELECT(TUFS210) .
   /*
   //
   ```

   The job ends with `COND CODE 0000` and `HMA2270 REJECT PROCESSING
   SUCCESSFULLY COMPLETED FOR SYSMOD TUFS200`. If it ends with 12 and
   `HMA2462 ** SYSMOD TUFS200 NOT FOUND ON SMPPTS LIBRARY`, the accept job has
   run in this state and accepted the SYSMOD. Go on with the next step.
2. Submit the install job again, with the same changes as the first time. The
   steps up to `APPLYCHK` end with 0. `APPLY` ended with 0 over 2.0.0-rc2, and
   with 4 over 1.5.4 (`HMA2461`, as in any upgrade from it). It prints
   `HMA2380` for each of the six modules.
3. List the members of `UFSD.LINKLIB`. All six modules must be there.

Then go on as after any install job: after an upgrade from 1.x the new disks and
the member, if you have not made them yet (_UFSD User's Guide_, chapter 3,
"Upgrading to UFSD 2.0.0"), the start and, when you have tried the release, the
accept job. Submit the accept job also if it ran in the failed state.

**What was measured.** The way back was run on TK5 test containers with a package
of release 2.0.0, over 1.5.4 (installed and accepted) and over 2.0.0-rc2
(installed, not accepted). The copy was made to fail with a staging library that
`IEBCOPY` could not read. The accept job in the failed state was run over both
after a second run of the install job, and over 1.5.4 also at once. Not measured:
over 2.0.0, MVS/CE, an `APPLY` step that ends with an abend or is cancelled, a
full `UFSD.LINKLIB`, a new installation, and the conversion of old disks after
the way back.

### The accept job

`ufsd-<version>-accept.jcl` (job `UFSDACC`) has three steps. Nothing in it needs
editing, because it names the same data sets as the install job.

| Step | What it does |
|------|--------------|
| `GUARD` | `LIST CDS SYSMOD(<fmid>)`: ends RC 00 when the function is applied, RC 04 when it is not. Only RC 00 goes on |
| `ACCEPT` | copies the load modules into `UFSD.AUFSDLOD`, the distribution library, and makes this level the base that the `RESTORE` of a later PTF returns to |
| `CLEANUP` | scratches the staging library `UFSD.UFSDLOAD`, only when `GUARD` and `ACCEPT` both ended RC 00 |

**Why it is a job of its own.** `ACCEPT` is the point without a way back: SMP
refuses `RESTORE` and `REJECT` for an accepted function. The install job does
not make that decision for you. Start the server, try it (step 8), then submit
the accept job. The header of the job says the same.

What the two jobs leave behind:

| | After `UFSDINS` | After `UFSDACC` |
|---|---|---|
| Job end | first install: CC 0000, every step RC 00. Upgrade: CC 0004, `APPLY` RC 04 (`HMA2461`). Over a release candidate that was never accepted: CC 0000 ([Coming from a release candidate](#coming-from-a-release-candidate)) | CC 0000: `GUARD`, `ACCEPT`, `CLEANUP` RC 00 |
| `<fmid>` in the target zone (CDS) | `REC APP` | `REC APP ACC` |
| `<fmid>` in the distribution zone (ACDS) | not found | `REC APP ACC RGN` |
| the previous release (upgrade) | CDS: mark only (`DELBY = <fmid>`). ACDS: still `REC APP ACC RGN`, but nothing for a release candidate that was never accepted ([Coming from a release candidate](#coming-from-a-release-candidate)) | mark only, in both zones |
| `UFSD.LINKLIB` | the new modules | the new modules |
| `UFSD.AUFSDLOD` | first install: empty. Upgrade: the modules of the last accepted release; empty if there was none | the new modules, the same as in `UFSD.LINKLIB` |
| `UFSD.UFSDLOAD` (staging library) | present | scratched |

Until the accept job has run, the function is `REC APP`, the staging library is
there, and `RESTORE` works **on a first install**: it deletes the load modules
from `UFSD.LINKLIB` and takes `<fmid>` out of the target zone. It does not work
after an upgrade. A function that deletes another one is refused by `RESTORE`
with `HMA2452 ** SYSMOD <fmid> SELECTED FOR RESTORE DELETES SYSMODS`, whether
the accept job has run or not (see [section 11](#11-removing-ufsd)). After a
`RESTORE` the accept job does not run: `GUARD` ends RC 04, the step `NOTAPPL`
ends RC 08, and nothing is accepted or scratched. Run the install job again
first.

The gate is the entry of `<fmid>` in the target zone, not the return code of
the install job: after an upgrade the install job ends CC 0004, and the accept
job runs through all the same. Submit it after an install job whose
`APPLYCHK` and `APPLY` ended RC 00, or RC 04 for `HMA2461` alone. Do not submit
it after RC 08 or RC 12.

**A defect** ([mbt#407](https://github.com/mvslovers/mbt/issues/407)): `GUARD`
does not stop the accept job after an `APPLY` that failed in the copy. List the
members of `UFSD.LINKLIB` first, and see
[If the `APPLY` failed](#if-the-apply-failed-and-ufsdlinklib-is-empty).

The `ACCEPT` step prints one `HMA2380` for each module, this time for the
library `AUFSDLOD`:

```
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=AUFSDLOD
           - SYSMOD=<fmid> - RETURN CODE=00          (and one per module)
```

**Submitting the accept job a second time** ends it with `JCL ERROR` at the step
`ACCEPT`. `GUARD` runs first and ends RC 00, because the function is still in the
target zone. The first run scratched the staging library, and the `ACCEPT` step
names it (`IEF212I UFSDACC HMASMP ACCEPT UFSDLOAD - DATA SET NOT FOUND`).
`ACCEPT` and `CLEANUP` do not run, and `GUARD` only lists, so the second run
changes nothing.

After the accept job, check three more things: `UFSD.AUFSDLOD` lists the six
members, `UFSD.UFSDLOAD` is gone, and `LIST CDS SYSMOD(<fmid>)` and
`LIST ACDS SYSMOD(<fmid>)` show the function as `REC APP ACC` (the ACDS adds
`RGN`).

**What has been measured, and with what.** These statements, and the two tables
above, were measured on TK5 test containers with a package of release 2.0.0
(`FMID TUFS200`, `DELETE(TUFS153,TUFS152,TUFS151,TUFS150)`) built locally with
mbt 3.0.1: a first install, an upgrade from 1.5.3 (installed from its published
package), the accept job after both, a second submit, a `RESTORE` before the
accept on a first install and the accept job after that `RESTORE`, and the
refusal of `RESTORE` before the accept on an upgrade. The UFSD server of the
image (1.4.0) was stopped before the libraries were changed. With the `DELETE`
list of the release, which also names `TUFS154`, `TUFS2R1` and `TUFS2R2`, the
status report of a first install shown above was taken again, and so were the
two `LIST` screens of the FMID in the User's Guide. An upgrade from an accepted
1.5.4 (a package built from the sources of that release) was run with that list
before `TUFS2R2` joined it.

With the `DELETE` list of release 2.1.0, a package of 2.1.0 under a throwaway id
was run on TK5 test containers: a first install, an upgrade over an accepted
2.0.0 and one over an accepted 1.5.4 (both installed from their published
packages), each with the accept job. In the status report above, `TUFS210` stands
for the throwaway id of that first install. Not measured: the
accept job on MVS/CE, and on a system with more than one SMP product in the
zones.

The install job and the accept job were also run over each of 1.5.0, 1.5.1 and
1.5.2 (published packages, section 10), the install job on a system where
`TUFS140` still owned the modules (section 10, "Coming from 1.4.0"), the removal
(`uninstall.md`) and a development build. The start of the server (step 8) was run on
a system on which the release was installed after the cleanup of a development build
(`uninstall.md`).

---

## 6. Install the procedures and the configuration

SMP does not touch your PROCLIB or PARMLIB, and that is deliberate: **the
product owns the patterns, your system owns the copies.** If SMP owned the
running procedure, every change you made to it would be silently replaced by
the next update. So this step is yours, and it is the one place where you have
to read what you are copying.

Copy from `UFSD.SAMPLIB`:

| Member | Copy to | Adjust |
|--------|---------|--------|
| `UFSD` | a PROCLIB in the started-task concatenation | usually nothing — `STEPLIB` already names `UFSD.LINKLIB` |
| `UFSDCLNP` | the same PROCLIB | likewise |
| `UFSDPRM0` | a PARMLIB | **yes — see below** |
| `UFSFMT` | anywhere you keep JCL; it is a job, not a procedure | dataset name and size, step 7 |
| `UFSFSCK` | the same; a job too (release 2.0.0 and later) | dataset name; see the _UFSD User's Guide_, chapter 8, "Checking a Disk of Format 2" |
| `UFSMIGR` | the same; a job too (release 2.0.0 and later) | the data set names, the numbers and names of the owners, the size of the new disk; see the _UFSD User's Guide_, chapter 4, "Converting a Disk of Format 1". Only for an upgrade that has disks of format 1 |

`SYS2.PROCLIB` is the usual home for the two procedures.

### Which PARMLIB

The shipped procedure defaults to `D='SYS2.PARMLIB'`. **On TK5 that dataset
does not exist** — put the member in `SYS1.PARMLIB` and either edit `D=` in
your copy of the procedure, or override it when starting:

```
/S UFSD,D='SYS1.PARMLIB'
```

On MVS/CE `SYS2.PARMLIB` exists, so the default is expected to be right; that
was not checked on a running MVS/CE for this release. `M=` selects the member
(default `UFSDPRM0`), so a second configuration can live alongside the first.

### Editing UFSDPRM0

The shipped member is a **sample**, not a working configuration — it names
datasets from the development system. Every `ROOT` and `MOUNT` dataset must
already exist and be UFS-formatted before UFSD starts; it never allocates or
formats one.

```
ROOT     DSN(UFSD.ROOT)

MOUNT    DSN(HTTPD.WEBROOT.UFS)  PATH(/www)          MODE(RO)
MOUNT    DSN(IBMUSER.UFSHOME)    PATH(/u/ibmuser)    MODE(RW) OWNER(IBMUSER)
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)
```

This copy is abridged. The member in `UFSD.SAMPLIB` also has two more `MOUNT`
statements, for the home directories of `MVSCE01` and `MVSCE02`, a commented-out
`SVC` statement, a commented-out `MOUNT` for `UFSD.ARCHIVE`, and comments.

`HTTPD.WEBROOT.UFS` is the web content disk that HTTPD's own installation guide
creates, mounted read-only on HTTPD's default `DOCROOT`, `/www`. If you do not
run HTTPD, delete that line.

- `ROOT` is required and is mounted on `/`.
- `MOUNT` mode is `RO` or `RW`; `OWNER(userid)` restricts writes to one user.
- Delete or comment out every `MOUNT` you are not going to create. A `#` in the
  first non-blank column comments a line out — it has to be first, because a
  `#` anywhere else is data (dataset names may contain one).
- `SVC NUMBER(n)` is optional. It names the SVC number that clients use to reach
  UFSD, from 200 to 255. Without the statement UFSD uses 238, and the sample has
  it commented out. UFSD takes the number at the end of its start and gives it
  back when it stops. A number that something else holds ends the start with
  `UFSD168E` (see the troubleshooting table), and UFSD touches nothing. Name a
  free number in the member and start again.

The statements, the `SVC` statement among them, are described in the _UFSD User's
Guide_, chapter 5, "Configuring UFSD", and in full in the _UFSD Reference_,
chapter 2, "The UFSDPRM Statements".

---

## 7. Create the UFS disks

Each mounted filesystem is one dataset holding a formatted UFS image. At
minimum you need the `ROOT` dataset before the first start.

Use `UFSD.SAMPLIB(UFSFMT)`. It is a complete job that allocates the
dataset and formats it in two steps, on MVS, with nothing to install and
nothing to upload. Edit the dataset name, the `SPACE` and the `UID` and `GID`,
then submit it once per filesystem.

UFSD 2.0.0 mounts disks of **format 2** (4.4BSD UFS1) only, and so does the
root. `UFSFMT` writes format 2 when `SYSIN` has no `FORMAT` statement. A disk
of format 1, which the releases before 2.0.0 wrote, is refused with `UFSD041E`
and never written; as the root it ends the start (see section 10).

The job of the sample library has `BLKSIZE`, `UID` and `GID` in its `SYSIN`
and no `FORMAT`, so it makes a disk of format 2; give other `UID` and `GID`
if the root directory of the disk is to belong to other numbers than 0 and 0.
On format 2, `OWNER` and `GROUP` no longer name the owner of the root directory
(`UID` and `GID` give its numbers): they name the user and the group in the files
`/etc/passwd` and `/etc/group` that `UFSFMT` writes on every disk of format 2, and
the user gets the numbers `UID` and `GID`, 0 and 0 when not given.

A `MOUNT` with `MODE(RW)` of a disk of format 2 that `UFSFMT` wrote is mounted
read/write; the `UFSFMT91I` line of the report says `MODE(RO)`, so change it
for a disk that is to be written. A disk that UFSD cannot write (block size
8192, groups with cluster maps) is mounted read only with `UFSD164I`.

The comments of the job carry a space-planning table for format 2. At
`BLKSIZE=4096`, 256 blocks is 1 MB, the smallest disk: `UFSFMT` refuses a
smaller one with `UFSFMT27E`. The planning of a disk of format 2 is in the _UFSD
User's Guide_, chapter 4, "Creating Disks".

Two constraints the job explains and it is worth repeating:

- **Allocate a primary extent only.** UFSFMT formats the primary extent and
  ignores secondary allocations, so blocks in a secondary would never be
  formatted and never be reachable.
- **The dataset must be `DISP=OLD`.** UFSFMT refuses a `DISP=SHR` allocation
  rather than wipe a dataset someone else may be reading, and it will not
  overwrite an existing UFS filesystem unless `FORCE` is given. That check is
  skipped when the `BLKSIZE` of the dataset is outside 512 to 8192 (for
  instance 0 or 32760): then an existing filesystem is overwritten without
  `FORCE`. Give the same `BLKSIZE` in the allocation as in the format step.
  UFSD takes the block size from the data set label when it mounts, so a
  difference fails the mount with `UFSD124E`.

It reports what it actually did as `UFSFMT26I` — MVS rounds an allocation up to
a track boundary, so the disk is often slightly larger than you asked for.

### RAKF: let UFSD update the disks

UFSD opens every dataset that it mounts for update, also one that it mounts read
only, so the user under which UFSD runs needs `UPDATE` access to each of them.
Without it the mount fails and the server starts without that filesystem (a root
that cannot be mounted ends the start):

```
RAKF0005 INVALID ATTEMPT TO ACCESS RESOURCE
RAKF000A  UFSD    ,UFSD    ,DATASET ,HERC01.HOME2
IEC150I 913-38,IFG0194C,UFSD,UFSD,UFD00003,290,WORK01,HERC01.HOME2
UFSD043E CANNOT OPEN UFD00003
UFSD123W CANNOT MOUNT DSN=HERC01.HOME2 ON /u/two
```

If RAKF's user table has no user with the name of the procedure, UFSD runs under
the default started-task account and the start shows `RAKF0010I STC name STARTED
USING DEFAULT STC ACCOUNT`. On the system that was tried, a UFSD under that
account needed no rule for its disks, because RAKF gives that account the
OPERATIONS authority. The account reaches more datasets than the user `UFSD`, so
it is not a setup to prefer.

**TK5 Update 6 has a user `UFSD`**, so UFSD runs under it. Of the datasets that
hold disks, its tables let that user update those under `UFSD.*` (the user's own
datasets) and `HTTPD.*` (a rule of TK5). Every other disk needs a rule, for
example a home disk `HERC01.UFSHOME`. Make the rule with the RAKF commands, not
by editing `SYS1.SECURE.CNTL(PROFILES)` (RAKF 2.0.0 and later; TK5 Update 6 has
2.1.1). Run them in a TSO batch job (`PGM=IKJEFT01`, each command from column 1)
of a user with the SPECIAL authority in the group `RAKFADM`, on TK5 for example
`HERC01`:

```
ADDSD HERC01.UFSHOME UACC(NONE)
PERMIT HERC01.UFSHOME ID(ADMIN) ACCESS(ALTER)
PERMIT HERC01.UFSHOME ID(UFSD) ACCESS(UPDATE)
```

Then `S RAKFPROF`, `P UFSD`, `S UFSD`. After the reload `LISTP HERC01` shows the
rule (it is an authorized command and ends with `ABEND S047` where it is not in
the table of authorized TSO commands, see the RAKF documentation);
`RDELETE HERC01.UFSHOME CLASS(DATASET)` removes it. The table then has these
lines (user or group in column 53, access in column 61):

```
DATASET HERC01.UFSHOME                                      NONE
DATASET HERC01.UFSHOME                              ADMIN   ALTER
DATASET HERC01.UFSHOME                              UFSD    UPDATE
```

The rule takes the place of `DATASET *` for the datasets it covers. The third
line is the one for UFSD, and the second gives the group `ADMIN` what
`DATASET *` gives it on TK5.

**The first line is stricter than `DATASET *`**, which gives everybody `READ` on
TK5. Whoever may read the dataset can read every file on it with a batch job,
whatever the permission bits of the files say, because such a job does not go
through UFSD. UFSD needs no `READ` for everybody. The disks under `UFSD.*` and
`HTTPD.*` need no new rule, but on TK5 Update 6 everybody may read them, and
with them every file on them.

On an older RAKF, TK5 before Update 6 for example, there are no such commands:
write the lines into the member yourself, then run `S RAKFPROF` and read the
console before the next IPL.

On TK5 Update 6, a name without `*` covers every dataset whose name begins with
it: the rule above also covers `HERC01.UFSHOME2`, but not `HERC01.HOME2`. A
longer name wins: with a second rule, for `HERC01.UFSHOME2`, that has no line
for `UFSD`, UFSD is refused on that disk.

Planning, the control statements and the report are described in the _UFSD
User's Guide_, chapter 4, "Creating Disks", and in the _UFSD Reference_,
chapter 3, "The UFSFMT Utility".

---

## 8. Start and verify

```
/S UFSD                      default member (UFSDPRM0)
/S UFSD,M=UFSDPRM1           alternate member
/S UFSD,D='SYS1.PARMLIB'     alternate PARMLIB -- TK5, see step 6
```

A healthy start ends in `UFSD001I … READY`. The set of lines depends on your
configuration; this is the console of a system with six filesystems, from a
build of the source tree before release 2.0.0 (the version reads `2.0.0-RC1`
there). The version, the build stamps and the addresses are those of that
system:

```
UFSD000I UFSD 2.0.0-RC1 (CC95651) STARTING
UFSD005I LIBC370 2.30.0 (5522140)
UFSD007I AUTHORIZED BY SVC (MODULE KEY 8)
UFSD030I CSA ALLOCATED: ANCHOR=00A80338
UFSD031I   REQUEST POOL: 32 BLOCKS, 10K
UFSD032I   BUFFER POOL:  16 BLOCKS, 64K
UFSD033I   TRACE BUFFER: 256 ENTRIES, 4K
UFSD034I SSCT REGISTERED, SUBSYSTEM NAME=UFS2
UFSD035I SVC ROUTINE LOADED AT 00A80648, 2488 BYTES
UFSD045I SESSION TABLE: 64 SLOTS
UFSD047I GLOBAL FILE TABLE: 256 SLOTS
UFSD060I MOUNTED UFSD.ROOT ON / (ROOT)
UFSD060I MOUNTED HTTPD.WEBROOT ON /www (RO)
UFSD060I MOUNTED UFSD.SCRATCH ON /tmp (RW)
UFSD060I MOUNTED IBMUSER.UFSHOME ON /u/ibmuser (RW, OWNER=IBMUSER)
UFSD060I MOUNTED MVSCE01.UFSHOME ON /u/mvsce01 (RW, OWNER=MVSCE01)
UFSD060I MOUNTED MVSCE02.UFSHOME ON /u/mvsce02 (RW, OWNER=MVSCE02)
UFSD040I 6 FILESYSTEM(S) MOUNTED
UFSD176I IDENTITY: 3 USERS 3 GROUPS 2 MEMBERS 92 BYTES
UFSD167I SVC 238 TAKEN, ENTRY WAS 0000CCC8 80000000, ROUTINE AT 00A80648
UFSD001I UFSD 2.0.0-RC1 READY -- 6 DISKS, 79K CSA, 64 SESSIONS, 256 FILES
```

The registration is the name `UFS2` (`UFSD034I`; releases before 2.0.0 say
`UFS1`). `UFSD035I` names the SVC routine that UFSD loaded into common storage
and its size. The SVC itself is taken last, when the filesystems are mounted:
`UFSD167I` names the number, the entry that the slot held before, and the
address of the routine. A stop puts the entry back and says so with `UFSD169I`.

The two build stamps identify exactly what is running: `UFSD000I` gives the
version and the commit it was built from, `UFSD005I` the libc370 it was linked
against — quote both in a bug report. A build made from a modified working tree
marks its hash `-DIRTY` and adds `UFSD006W`; a released build never does.

Root reports as `(ROOT)`, not `RW`/`RO`: it is mounted read-write only long
enough to create the mount-point directories, then switched to read-only before
the first client can reach it. `UFSD040I` is a count — use `/F UFSD,MOUNT LIST`
for the live per-filesystem detail.

Operator commands:

```
/F UFSD,STATS                status, mounts, request/error counters, IN FLIGHT
/F UFSD,SESSIONS             active client sessions
/F UFSD,MOUNT LIST           per-filesystem detail
/F UFSD,HELP                 every MODIFY command
/P UFSD                      orderly stop
```

The commands are described in the _UFSD User's Guide_, chapter 6, "Running
UFSD", and in full in the _UFSD Reference_, chapter 1, "Operator Commands".

**When you have tried it, submit `ufsd-<version>-accept.jcl`.** Until then the
function is only applied, and the staging library is still there (step 5,
[The accept job](#the-accept-job)).

---

## 9. Recovery

A clean `/P UFSD` frees all CSA. After a cancel (`/C UFSD`), an abend, a stop
that could not let every client go, or a stop that could not give the SVC number
back (`UFSD170W`), the CSA is deliberately **retained**, so that a dump still
has something to describe. A stop cannot let a client go when, after about 10
seconds, the client is still at work, or the answer to a caller that has been
cancelled, detached or abended has not arrived. It also keeps the storage when,
0.2 seconds after it has given the SVC number back, a client is still in the SVC
routine. The console shows `UFSD098W` for such a stop, and `UFSD098E` and then
`UFSD097W` for a cancel or an abend. The
SVC number is given back first, and a message says so: in `UFSD097W` the text is
"SVC n GIVEN BACK" or "SVC n NOT GIVEN BACK", or it names no SVC when the abend
came before UFSD took the SVC, and for a stop with clients `UFSD169I` comes
before `UFSD098W`. A start that finds the storage of a server that ended without
giving the number back gives it back (`UFSD144I`). It leaves the entry alone,
and says `UFSD175W`, if the entry no longer names the routine of that server.

You do not normally have to do anything about it: `/S UFSD` reclaims the
retained CSA and the stale SSCT before it registers. Just start it again.

Wait for a stop to end (`UFSD099I UFSD SHUTDOWN COMPLETE`) before you start
UFSD again or run `UFSDCLNP`. A stop can take some seconds while it waits for
clients. A start or `UFSDCLNP` in that time frees nothing and says
`UFSD189W RECLAIM: UFSD IS STOPPING -- WAIT FOR UFSD099I`, followed by
`UFSD002E` or `UFSD157W`. A stop that does not end, because you cancelled it or
it abended, gives the SVC number back; there is no `UFSD099I` to wait for, start
UFSD again as after any abend.

The start also refuses to reclaim when the server it finds is still running
(`UFSD155W`, `UFSD002E`), and when it cannot check that (`UFSD156W`).
`UFSDCLNP` frees the same storage without starting a server. Use it when the
start refuses with `UFSD156W` and you know that no server runs:

```
/S UFSDCLNP                  (or submit it as a batch job, PGM=UFSDCLNP)
/S UFSD
```

It is safe to run when UFSD is not registered; it reports that there is nothing
to do and ends RC 0. When the server is running or stopping it refuses with
`UFSD157W` and RC 8.

Recovery is described in the _UFSD User's Guide_, chapter 8, "Recovery After a
Failure"; the messages are in the _UFSD Reference_, appendix A.

---

## 10. Upgrading from an earlier release

The job output in this section was taken with release 2.0.0 where it names
`TUFS200` as the release being installed. With 2.1.0 that release is `TUFS210`.

The whole upgrade to release 2.0.0 from 1.5.3, with the new disks, the conversion,
the member and the way back, is a walk-through with real output in the _UFSD User's
Guide_ (ML05-0001), chapter 3, "Upgrading to UFSD 2.0.0". This section is the
SMP part of it, for every starting point.

**RAKF and the new disks.** The disks of 2.0.0 are new datasets with new names.
Where UFSD runs under a user ID of its own, check that a rule lets it update each
of them before the first start of 2.0.0: see [RAKF: let UFSD update the
disks](#rakf-let-ufsd-update-the-disks).

**If the DD statement `UFSDPRM` of your procedure is a concatenation, check it
before you upgrade.** Release 1.5.3 and the release candidate 2.0.0-rc1 read
only its first data set and say nothing about the others. 2.0.0 reads them all,
so statements that were appended there are now carried out. The data sets must
all have the same record format and record length, and the one with the largest
block size comes first; UFSD does not report every violation of this rule. A
member in a data set with spanned records (`VS`, `VBS`) ends the start with
`UFSD106E`. The _UFSD Reference_ (ML05-0002), "The Member", has the details.

**First ask SMP which FMID owns the modules**, because a release deletes only
the FMIDs named in its `DELETE` list. This one, 2.1.0, names release 2.0.0, the
whole 1.5.x line and the release candidates 2.0.0-rc1 and 2.0.0-rc2:

```
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 LIST CDS  MOD(UFSD) .
 LIST ACDS MOD(UFSD) .
/*
```

- **`TUFS200`:** an upgrade from 2.0.0. Run `/P UFSD`, the install job, then
  `/S UFSD`. The disks are of format 2 already, so there is nothing to convert.
- **`TUFS2R2`, `TUFS2R1`:** the release candidates 2.0.0-rc2 and 2.0.0-rc1. See
  [Coming from a release candidate](#coming-from-a-release-candidate).
- **`TUFS154`, `TUFS153`:** an upgrade from 1.5.4 or 1.5.3. Run `/P UFSD`, the
  install job, then `/S UFSD`.
- **`TUFS152`, `TUFS151`, `TUFS150`:** 1.5.2, 1.5.1 and 1.5.0 — this release
  deletes them as well, so the upgrade is direct: no 1.5.3 or 1.5.4 first. Run
  `/P UFSD`,
  the install job, then `/S UFSD`. See [Coming from 1.5.0, 1.5.1 or
  1.5.2](#coming-from-150-151-or-152).
- **`TUFS140`:** 1.4.0 — likewise not deleted by this release. See
  [Coming from 1.4.0](#coming-from-140).
- **`TUFS130`:** 1.3.0 — likewise not deleted by this release.
  See [Coming from 1.3.0](#coming-from-130).
- **`TUFS120`:** 1.2.x. See [Coming from 1.2.x](#coming-from-12x).
- **not found:** a fresh install, or a system that never had UFSD under SMP —
  see [Coming from a non-SMP install](#coming-from-a-non-smp-install) for the
  latter. Run the allocation job, then the install job. **TK5 Update 6** is
  such a system, with UFSD 1.5.2: see [TK5 Update 6](#tk5-update-6).

Each release has an FMID of its own. `TUFS210` (this release, 2.1.0) deletes
`TUFS200` (2.0.0), `TUFS154` (1.5.4), the FMIDs of the releases before it in the
1.5.x line (`TUFS153`, `TUFS152`, `TUFS151` and `TUFS150`), and `TUFS2R1` and
`TUFS2R2`, the FMIDs of the release candidates 2.0.0-rc1 and 2.0.0-rc2. An owner of `MOD(UFSD)` that is not in that list (1.4.0 and older) is
left in place, and then SMP installs nothing.

**Release 2.0.0 mounts disks of format 2 only.** An upgrade changes nothing on the
disks you have, but every disk of a release 1.x is a disk of format 1, and
UFSD 2.0.0 refuses it, as the root and as a mount. It reads such a data set only to
tell what it is, and it never writes it. The root gives

```
UFSD041E UFD00001: FORMAT 1 DISK, CONVERT IT WITH UFSMIGR
UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN
```

and the server ends with return code 8. A `MOUNT` statement of the member gives
`UFSD041E` and `UFSD123W`, and the server starts without that disk; the console
command `MOUNT` gives `UFSD041E` alone. So the disks of the member, the root first,
must be disks of format 2 before you start the server of 2.0.0 on them. The message
names `UFSMIGR`, the program that converts a disk of format 1 to format 2 on MVS
(see "Converting your disks" below). `ufsd-utils` from its release 2.0.0 converts an
image of format 1 into one of format 2 on a host (_UFSD User's Guide_, chapter 4,
"Converting a Disk of Format 1"). `UFSFMT` writes format 2 unless its `SYSIN` says
`FORMAT 1`, so a job of an earlier release that has no `FORMAT` now makes a disk of
format 2. Its `OWNER` and `GROUP` go into `/etc/passwd` and `/etc/group` on the disk,
and `UID` and `GID` give the numbers of the root directory and of that user. The job of
the sample library already uses `UID` and `GID`.

Going back is another matter: a release before 2.0.0 does not know format 2 and
refuses such a data set with `UFSD044E`; as a mount, UFSD goes on with its other
disks, as the root, it ends with `UFSD061E` and return code 8. Take every disk of
format 2 out of the member before you run an earlier release. Only the releases
before 2.0.0 mount a disk of format 1. There is no tool that converts format 2 back
into format 1.

**Converting your disks.** `UFSMIGR` is a member of `UFSD.LINKLIB` from 2.0.0 on, and
`UFSD.SAMPLIB(UFSMIGR)` is a job for it. It runs as an ordinary job step, without UFSD,
and it never writes the old disk, which stays as it is and is your way back. For each
disk of format 1 that the member names:

1. Stop whatever has the old data set mounted (a server of the earlier release), so that
   the job does not wait for it (`IEF099I`).
2. Allocate a new data set (record format `U`, block size 4096) and format it with
   `UFSFMT` as format 2. `OWNER` and `GROUP` of the job go into the new
   `/etc/passwd` and `/etc/group`, with the numbers `UID` and `GID`. The first two steps of
   the sample job do this.
3. Run the third step with `CHECK` in its `SYSIN`. It does everything but the copy and
   changes nothing. A name of an owner or a group of the old disk that the new
   disk does not know ends it with return code 8 and a list of them
   (`UFSMIG120E`, `UFSMIG121E`): add their lines to the `PASSWD` and `GROUP` data sets
   of the job (Unix text, `name:x:uid:gid:comment:home:shell` and `name:x:gid:members`),
   or give `NOBODY`, which maps each of them to 65534.
4. Take `CHECK` out and run it again. Run it without `CHECK` **only with `DISP=OLD` on
   `TARGET`**: the program cannot tell a shared data set that a running server has
   mounted. Return code 0 is converted; 4 is converted with objects that were left out
   or times after January 2038 that were cut (the report says which); 8 is a refusal and
   nothing was written. Return code 12 from the plan (a record of the old disk that
   cannot be read, no storage) leaves the new disk as it was. Only a return code 12 from
   the copy (`UFSMIG152E`, `UFSMIG153E`) needs a new `UFSFMT`: the new disk is
   incomplete, and the old one is untouched.
5. Run `UFSFSCK` on the new disk (`UFSD.SAMPLIB(UFSFSCK)`), name it in the member in
   place of the old one, and start the server.

The statements, the stages and the messages are in the _UFSD Reference_, chapter 8,
"The UFSMIGR Utility", and a session with real output is in the _UFSD User's Guide_,
chapter 4, "Converting a Disk of Format 1".

An upgrade from the immediately preceding release is **step 3 and step 5, and
then the accept job** (step 5, [The accept job](#the-accept-job)), and nothing
else. The dataset names do
not change between releases, and the SYSMOD removes its predecessor on its own
— there is no inventory work for you to do first.

**Skip step 4.** `UFSD.LINKLIB` and `UFSD.AUFSDLOD` are already there. The
alloc job would end `COND CODE 0008` at `CHECK` and allocate nothing —
harmlessly, but it has nothing to do.

**There is no `UCLIN` step any more.** Each release carries its own FMID and
deletes the ones it replaces — 2.1.0 is `TUFS210` and its `++VER` reads
`DELETE(TUFS200,TUFS2R2,TUFS2R1,TUFS154,TUFS153,TUFS152,TUFS151,TUFS150)`. SMP deletes
the predecessor's load modules from the target library and copies the new ones in, and the module
entries in its inventory become this release's. The removal in
[uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md) is
for **removing** UFSD, not for replacing it — its dummy function would empty and
its last step would scratch the datasets you are installing into.

**Install `UFSD`, `UFSDSVC` and `UFSDCLNP` together.** The three modules use
the same layout of the control blocks in common storage, so all three must come
from the same release. The install job cannot get this wrong, because one
SYSMOD carries all of them. It matters if you copy modules by hand or keep a
second library with an older `UFSDCLNP` in a `STEPLIB`.

**The router is gone, and so is the old subsystem name.** Release 2.0.0 has no
`UFSDSSIR`: the SYSMOD deletes it from `UFSD.LINKLIB`, and `UFSDSVC` takes its
place. Clients no longer reach UFSD through the subsystem interface but through
an SVC, and the subsystem entry, now `UFS2`, is only a name that a client looks
up to find UFSD. A server of an earlier release that ended without freeing its
storage left an entry `UFS1`. Neither the start nor `UFSDCLNP` of 2.0.0 looks
for that name, so free it with the `UFSDCLNP` of the old release before you
upgrade.

**Every client is compiled again and linked.** A program that was linked with
the `libufs` of an earlier release does not find UFSD of 2.0.0, and the other way
round. Linking it again is not enough: compile it with the `libufs.h` of 2.0.0
and then link it with the `libufs.a` of 2.0.0, because `UFSDLIST` has changed.
See [Building clients](#12-building-clients).

**Stop the server.** `/P UFSD` before the install job, `/S UFSD` after. A
running STC holds its own copy of the load module in storage and would go on
using it, so an upgrade that skips this looks like it did nothing.

**What the upgrade to 1.5.2 does not do.** Release 1.5.2 fixes the server so
that it no longer gives one block of a disk to two files, but it does not
repair a file system where that has happened already: the files that share a
block stay as they are. Read
"Read this first" in `CHANGELOG.md` before you upgrade a system whose disks
ran an earlier release under load.

**Expect RC 04 from the APPLY, and let it stand.** A deleted FMID that was
accepted has no backup entry in `SYS1.SMPSCDS` and never will, so the step
reports success and *then* a 4:

```
HMA2270    APPLY PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFS200
HMA2461    SYSMOD TUFS153 NOT FOUND ON SMPSCDS LIBRARY
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

This is the `APPLY` over an accepted 1.5.3 that had been installed from its
published package. Over an accepted 1.5.4 the lines are the same, and `HMA2461`
names `TUFS154`. Over an accepted 2.0.0 the `APPLY` of 2.1.0 ends the same way,
with `HMA2461` naming `TUFS200`, and it prints `HMA2240` and `HMA2380` once for
each of the six modules, both on `UFSLINK`. That is the expected result of a
replacement. The install job
ends `COND CODE 0004`, and the accept job runs through it: its gate is the entry of the new FMID
in the target zone, not the return code of the install job.

**Check the members, not the condition codes.** The messages that prove the
upgrade happened are, per module:

```
HMA2240    SUCCESSFULLY DELETED LMOD UFSD ON LINKLIB LIBRARY
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=UFSLINK
```

The two names are one library. The delete goes by the DD name of the old
release, `LINKLIB`, and the copy by the new one, `UFSLINK`. The `APPLY CHECK`,
`APPLY` and `ACCEPT` steps of the shipped jobs carry a statement for each, both
naming `UFSD.LINKLIB`. **Leave `//HMASMP.LINKLIB` in the jobs, and in its place
as the first of them.** Without it the delete goes to the library the SMP
procedure names, `SYS1.LINKLIB`: SMP reports `HMA2240` all the same, and
`UFSDSSIR` stays in `UFSD.LINKLIB`.

From 1.5.3 or 1.5.4 to 2.0.0 the `APPLY` prints `HMA2240` for the four modules
of the old release
(`UFSD`, `UFSDCLNP`, `UFSDSSIR` and `UFSFMT`) and `HMA2380` for the six of
2.0.0 (`UFSD`, `UFSDCLNP`, `UFSDSVC`, `UFSFMT`, `UFSFSCK` and `UFSMIGR`). `UFSDSSIR`
has only the `HMA2240`, and `UFSDSVC`, `UFSFSCK` and `UFSMIGR` only the `HMA2380`.

In an upgrade, the element reports that follow can show `NOT SEL` next to
the deleted FMID (`TUFS153 DELETED` or `TUFS154 DELETED`). That is normal; what
shows that the upgrade happened is the
pair `HMA2240` and `HMA2380` for each module that the two releases share, and
the member list of `UFSD.LINKLIB` from step 5, which must show the six modules
of 2.0.0 and no `UFSDSSIR`. A `NOT SEL` *in place of* `HMA2380` is the failure
described next.

If SMP meets an element it does not own it prints `NOT SEL` instead, copies
nothing, and still ends RC 00 with `HMA2270 ... SUCCESSFULLY COMPLETED` — an
install that reports success and changes nothing. Read `UFSD000I` after the
restart as the final word: it names the version and the commit the running
module was built from. (`UFSD005I` reports the libc370 it was linked against,
not the UFSD build -- it will not tell you whether the upgrade took.)

### TK5 Update 6

TK5 Update 6 comes with UFSD 1.5.2, and SMP did not install it: `LIST CDS` and
`LIST ACDS` find no `MOD(UFSD)` and none of `TUFS150` to `TUFS153`. For SMP it is
a **first installation**, for the disks an **upgrade**.

**Read this first.** HTTPD 4.5.1, mvsMF 1.4.1 and FTPD 1.3.4 of Update 6 are
linked with the `libufs` of UFSD 1.x and do not find UFSD 2.0.0. HTTPD starts, but
a page under `/www` gives the HTTP status 404. mvsMF serves data sets and jobs, but
a file request of UFSD fails: under HTTPD 4.5.1 with 503 (`UFSD subsystem not
available`). FTPD serves data sets and jobs, and answers a `cd` to a UFSD
directory with `550 UFS service not available`.

**For the web server, use HTTPD 4.7.0 or later.** It is built for UFSD 2.0 and
serves the pages of the converted web disk again. Install it when UFSD 2.0.0 runs,
as the [HTTPD installation guide](https://github.com/mvslovers/httpd/blob/main/docs/installation.md#tk5-update-6)
says. mvsMF 1.4.1 runs under it, and data sets and jobs work, but a file request
of UFSD still fails: a directory list gives 404 (`Path not found`), and reading,
writing or deleting a file and making a directory give 500 (`Unknown UFSD error`).
In the run, these requests changed no file on the disk.

FTP on UFSD needs a release of FTPD that is built for UFSD 2.0.0, and the file
services of mvsMF need such a release of mvsMF. Until you have them, only HTTPD
4.7.0 or later and programs that you link with the `libufs` of 2.0.0 reach the
files. If you need FTP on UFSD or the file services of mvsMF, stay on 1.5.2 for
now. The same holds for the web server as long as HTTPD 4.7.0 is not released.

| On the system | What you do |
|---|---|
| `UFSD.LINKLIB` (`UFSD`, `UFSDCLNP`, `UFSDSSIR`, `UFSFMT`) | rename it to `UFSD.OLD.LINKLIB`; it is your way back |
| `UFSD.SAMPLIB` | rename it to `UFSD.OLD.SAMPLIB`; the install job deletes a data set of this name |
| `UFSD.ROOT` (the root) and `HTTPD.WEBROOT.UFS` (`/www`) | convert them |
| `SYS2.PROCLIB(UFSD)` | **keep it**, see point 8 |
| `SYS2.SYSINLIB(UFSDPRM0)` | keep it, change the two disk names |

There is no `UFSD.AUFSDLOD`, and `IEAAPF00` has no entry for a UFSD library. UFSD
runs under the RAKF user `UFSD`.

1. Upload the two XMIT files ([step 3](#3-upload-the-two-xmit-files)) while the
   system runs. The FTPD of Update 6 creates the data sets (`FB`, 80, 3120).
2. `/P HTTPD` and `/P UFSD`. mvsMF goes away with HTTPD. FTPD stays up and takes
   jobs (`quote site filetype=jes`, `ascii`, `put job.jcl`), or submit from TSO.
3. Submit this job. It ends `COND CODE 0000`:

   ```jcl
   //UFSDREN  JOB (SYS),'UFSD RENAME',
   //             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
   //             REGION=4096K
   //RENAME   EXEC PGM=IDCAMS
   //SYSPRINT DD  SYSOUT=*
   //SYSIN    DD  *
     ALTER UFSD.LINKLIB NEWNAME(UFSD.OLD.LINKLIB)
     ALTER UFSD.SAMPLIB NEWNAME(UFSD.OLD.SAMPLIB)
   /*
   //COPYPRM  EXEC PGM=IEBGENER,COND=(0,NE,RENAME)
   //SYSPRINT DD  SYSOUT=*
   //SYSUT1   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM0)
   //SYSUT2   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM1)
   //SYSIN    DD  DUMMY
   ```

4. Submit the allocation job with `TGTVOL=TK5RES` and `DLBVOL=TK5DLB` on the
   `PROC` statement. `CHECK` and `ALLOC` end RC 0.
5. Submit the install job ([step 5](#5-install)); change only the two data set
   names. Every step ends `COND CODE 0000`, the `APPLY` included, with six
   `HMA2380` lines and no `HMA2240`. Check the six members of `UFSD.LINKLIB`. Do
   not submit the accept job yet.
6. Format a new disk for each old one, then convert and check them, as under
   "Converting your disks" above. The run used `UFSD.ROOT2` (1280 blocks) and
   `HTTPD.WEBROOT.UFS2` (256 blocks), the sizes of the old disks, with `OWNER
   HERC01`, `GROUP ADMIN`, `UID 1000` and `GID 100`. UFSD may update both without
   a new RAKF rule (`UFSD.*` is under its user ID, `HTTPD.*` has a rule of TK5).
   Each format step writes `IEC031I D37-04` to the job log and ends with return
   code 0. This is expected.
7. The files of the web disk belong to names that `UFSFMT` did not write.
   `UFSMIGR` with `CHECK` lists them (`A0611`, `IBMUSER`, group `SYSPROG`). Give
   the conversion these DD statements in both steps; the numbers are free numbers
   that the run chose:

   ```
   //PASSWD   DD  *
   IBMUSER:x:1001:100:IBMUSER:/u/ibmuser:
   A0611:x:1002:100:A0611:/u/a0611:
   /*
   //GROUP    DD  *
   SYSPROG:x:101:IBMUSER
   /*
   ```

   **A user who is to keep the files needs the same number.** These lines serve
   the conversion only. UFSD 2.0.0 takes the identity of a user from `/etc/passwd`
   and `/etc/group` of the new root (`UFSD.ROOT2`), which hold `root`, `nobody` and
   `HERC01` only. A user ID without a line there is `nobody`, also for the files
   that it owned before, and UFSD issues no message. Give each such name its line
   with the same numbers: see "Changing the Users on a Running Server" in the
   _UFSD User's Guide_. Files that you mount at `/etc` for this take the place of
   those of the root, so they also need the lines that `UFSFMT` wrote. Do not give
   1001 or 1002 to another user later: that user would own these files. The
   `/etc/passwd` and `/etc/group` that `UFSFMT` wrote on the web disk are not used.

8. Change `UFSD.ROOT` and `HTTPD.WEBROOT.UFS` in `SYS2.SYSINLIB(UFSDPRM0)` to the
   new names. **Do not copy the sample procedure over `SYS2.PROCLIB(UFSD)`**: the
   sample reads `SYS2.PARMLIB`, which TK5 does not have. The procedure that is
   there reads `SYS2.SYSINLIB` and needs no change. `/S UFSD`; `UFSD000I` names
   2.0.0. Start HTTPD again if you want mvsMF. For the web server, then install
   HTTPD 4.7.0 or later (see "Read this first" above).
9. When you have tried it and decided to stay, submit the accept job
   ([The accept job](#the-accept-job)). Later, delete `UFSD.OLD.LINKLIB`,
   `UFSD.OLD.SAMPLIB`, the two old disks and the members `UFSDPRM1` and
   `UFSDPRM2`.

**The way back.** UFSD 1.5.2 comes back with its library and the old disks, which
UFSD 2.0.0 never wrote. HTTPD 4.7.0 gets no session from a UFSD 1.x. So if you have installed it
in the meantime, go back to the HTTPD of Update 6 as well, in step 2.

1. `/P HTTPD` and `/P UFSD`. Wait for `$HASP395 HTTPD ENDED`.
2. **Only if you have installed HTTPD 4.7.0:** rename `HTTPD.LINKLIB` to
   `HTTPD.NEW.LINKLIB` and `HTTPD.OLD.LINKLIB` to `HTTPD.LINKLIB`, as "The way
   back" in the [HTTPD installation guide](https://github.com/mvslovers/httpd/blob/main/docs/installation.md#tk5-update-6)
   says. Without HTTPD 4.7.0, skip this step.
3. Submit this job:

   ```jcl
   //UFSDBACK JOB (SYS),'UFSD BACK',
   //             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
   //             REGION=4096K
   //RENAME   EXEC PGM=IDCAMS
   //SYSPRINT DD  SYSOUT=*
   //SYSIN    DD  *
     ALTER UFSD.LINKLIB NEWNAME(UFSD.NEW.LINKLIB)
     ALTER UFSD.OLD.LINKLIB NEWNAME(UFSD.LINKLIB)
   /*
   //SAVENEW  EXEC PGM=IEBGENER,COND=(0,NE,RENAME)
   //SYSPRINT DD  SYSOUT=*
   //SYSUT1   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM0)
   //SYSUT2   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM2)
   //SYSIN    DD  DUMMY
   //PUTOLD   EXEC PGM=IEBGENER,COND=(0,NE)
   //SYSPRINT DD  SYSOUT=*
   //SYSUT1   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM1)
   //SYSUT2   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM0)
   //SYSIN    DD  DUMMY
   ```

4. `/S UFSD` and `/S HTTPD`.

SMP still records `TUFS200` then, so go forward again before you run another SMP
job for UFSD. If you went back with HTTPD, the same holds for HTTPD: rename its
libraries back before you run another SMP job for it.

**To try 2.0.0 again,** stop HTTPD and UFSD, run this job and start
them; no SMP job is needed. If you went back with HTTPD as well, bring HTTPD 4.7.0
back before you start it. What you wrote on the old disks in between is not on the
new ones.

```jcl
//UFSDAGN  JOB (SYS),'UFSD AGAIN',
//             CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1),
//             REGION=4096K
//RENAME   EXEC PGM=IDCAMS
//SYSPRINT DD  SYSOUT=*
//SYSIN    DD  *
  ALTER UFSD.LINKLIB NEWNAME(UFSD.OLD.LINKLIB)
  ALTER UFSD.NEW.LINKLIB NEWNAME(UFSD.LINKLIB)
/*
//PUTNEW   EXEC PGM=IEBGENER,COND=(0,NE,RENAME)
//SYSPRINT DD  SYSOUT=*
//SYSUT1   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM2)
//SYSUT2   DD  DISP=SHR,DSN=SYS2.SYSINLIB(UFSDPRM0)
//SYSIN    DD  DUMMY
```

These steps, the way back and the second try (both before the accept job) were run
on a throwaway TK5 Update 6 system as delivered (minimal configuration), with a
package built from the source of the release. Under 2.0.0 all 28 files of the web
disk, two of them written under 1.5.2 for the test, were read with the size and
CRC-32 that they had before. The statements about HTTPD 4.7.0 come from a second
run on TK5 Update 6, with packages of HTTPD 4.7.0 and UFSD 2.0.0 built from their
source. Step 2 of the way back was not part of these runs. The full
configuration of TK5 was not tried.

### Coming from 1.2.x

1.2.0, 1.2.1 and 1.2.2 put their datasets in `UFSD.V1R2M0.*`, `UFSD.V1R2M1.*`
or `UFSD.V1R2M2.*`, and all three shipped under the same FMID `TUFS120`. Later
releases install into `UFSD.*` instead, so the first upgrade across the rename
is a **move**: the old datasets are not written to, and you scratch them
yourself once the new server is up.

**Only 1.3.0 deletes `TUFS120`.** A release deletes only the FMIDs of its
`DELETE` list, so this release (`TUFS210`,
`DELETE(TUFS200,TUFS2R2,TUFS2R1,TUFS154,TUFS153,TUFS152,TUFS151,TUFS150)`) leaves
`TUFS120` owning `MOD(UFSD)`. SMP then prints `NOT SEL` for every module that `TUFS120` owns,
does not copy it and ends `RC 00`: the trap described under section 5 of this
guide. Release the inventory by hand first, in step 2.

1. `/P UFSD`.
2. **The fallback in [uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md#the-fallback-uclin-alone)
   only** -- the `UCLIN` job, which edits the CDS and the ACDS and touches no
   library. Read its `LIST` as step 4 there says. **Do not run its step 2**
   (the dummy function empties the libraries) **or its step 5**, which scratches
   them.
3. **Step 4 of this guide** — the alloc job creates `UFSD.LINKLIB` and
   `UFSD.AUFSDLOD` beside the old ones. This is the one upgrade that runs it.
4. **Steps 3 and 5**, unchanged. After step 2, this is a fresh install as far
   as SMP is concerned. **It does not touch the old datasets.** SMP records the
   *ddname* an element was installed through and never the dataset behind it,
   so it resolves `UFSLINK` in this job — where it names the new library — and
   copies the new modules there. `UFSD.V1R2Mx.LINKLIB` is never opened. This is
   SMP's behaviour, not UFSD's.
5. Re-point what names the library: `STEPLIB` in your `UFSD` and `UFSDCLNP`
   procedures, any client JCL, and — if you took the APF route — the entry in
   `SYS1.PARMLIB(IEAAPF00)`. **That is one more IPL, and the last one**: the
   name does not change again.
6. `/S UFSD`, then read `UFSD000I` (step 8). **It must name the version and
   commit you just installed.** If it still names the old build, step 5 did not
   take -- the STC is loading out of a library you did not re-point -- and
   nothing below this line is safe to do yet.
7. Only once `UFSD000I` names the new build, scratch the release you came
   from:
   `DELETE UFSD.V1R2Mx.LINKLIB / .AUFSDLOD / .SAMPLIB NONVSAM SCRATCH PURGE`.
   Copy anything you still want out of the old SAMPLIB first.

> **Steps 5 and 7 are the upgrade, not housekeeping.** The old library survives
> the install untouched — still populated, still a working load module, and
> still APF-authorised if it was before. Nothing in the job log mentions it. A
> `STEPLIB` that was not re-pointed goes on loading the **old** server, an
> install that reported success from top to bottom will look like it did
> nothing, and `UFSD000I` will report the previous build. If you stop after
> step 4 you have not upgraded.

The gate in step 6 is the point of the sequence: **an upgrade is proven by a
positive statement, never by the absence of a failure.** Nothing above it
reports the old server still running, so there is no error to wait for --
`UFSD000I` naming the new commit is the only evidence that exists.

Steps 5 to 7 are therefore a **deliberate rollback window, then a scratch**:
both installations sit on the disk side by side until you end it, so a bad
start at step 6 is one procedure edit away from being undone. Treat it as a
window you chose and then close — not as a state you can leave the system in.

Each step was measured on its own (the `UCLIN`, a fresh install, and 1.3.0's
move across the rename). The sequence as a whole has not been run from 1.2.x to
this release. The alternative is to walk the releases in order — 1.3.0, 1.4.0,
1.5.0, then this one — each an ordinary upgrade after the first.

### Coming from 1.5.0, 1.5.1 or 1.5.2

These releases (`TUFS150`, `TUFS151`, `TUFS152`) install into `UFSD.*` like this
release, so there is nothing to allocate and no `STEPLIB` to re-point. This
release deletes all three, and `TUFS153` and `TUFS154` as well, so the upgrade
is the plain one
described at the start of this section: `/P UFSD`, the install job (steps 3 and 5),
then `/S UFSD`, and read `UFSD000I` (step 8): it must name the version and commit
you just installed. The `APPLY` ends with RC 04 (`HMA2461`) as described above, and
no fallback is needed. Neither 1.5.3 nor 1.5.4 has to be installed in between.

Run `LIST CDS MOD(UFSD)` first, as at the top of this section, and check that the
`FMID` is one of `TUFS150` to `TUFS154`. SMP does not complain when it is not: it
prints `NOT SEL` and ends RC 00.

This direct upgrade was run from each of the three, on throwaway TK5 systems with the
published packages of 1.5.0, 1.5.1 and 1.5.2 (install job with the accept in the same
job, as these releases have it) and the package of 2.0.0: the `APPLY` ended RC 04 with
`HMA2461` naming `TUFS150`, `TUFS151` or `TUFS152` respectively, printed `HMA2240` on
`LINKLIB` for the four modules of the old release (with `UFSDSSIR`) and `HMA2380` on
`UFSLINK` for the six of 2.0.0, the accept job ended RC 00, `LIST CDS MOD(UFSD)` named
`TUFS200` as owner, and both libraries listed the six modules of 2.0.0 and no
`UFSDSSIR`. The server was not started in these runs.

### Coming from a release candidate

The release candidates 2.0.0-rc1 (`TUFS2R1`) and 2.0.0-rc2 (`TUFS2R2`) install
into `UFSD.*` through the DD name `UFSLINK`, like this release, and this release
deletes them. Run `/P UFSD`, the install job (steps 3 and 5) and the accept job,
then `/S UFSD`, and read `UFSD000I` (step 8): it must name the version and
commit you just installed. There is nothing to allocate, and a candidate's disks
are of format 2 already, so there is nothing to convert. The `APPLY` ends with
RC 04, and both the delete and the copy name `UFSLINK`. These are the lines over
2.0.0-rc2:

```
HMA2240    SUCCESSFULLY DELETED LMOD UFSD ON UFSLINK LIBRARY
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2461    SYSMOD TUFS2R2 NOT FOUND ON SMPSCDS LIBRARY
```

The first two lines come once for each of the six modules. Over 2.0.0-rc1,
`HMA2461` names `TUFS2R1`. The element report shows each module as `APPLIED`
under `TUFS200`, with a second line `NOT SEL` for the deleted candidate below it,
which is normal. Afterwards `LIST CDS MOD(UFSD)` names `TUFS200`, and the
candidate's FMID is left as a mark (`DELBY = TUFS200`) in both zones.

If the candidate was installed but never accepted, the upgrade works the same
way, but the `APPLY` ends with RC 00 and prints no `HMA2461`. The accept job of
the candidate is not needed first.

Both cases were run on TK5 test systems over the published packages of
2.0.0-rc1 and 2.0.0-rc2, with a package of 2.0.0 built from its source.
Running the server on its disks after these upgrades was not
part of the runs.

### Coming from 1.4.0

1.4.0 (`TUFS140`) installs into `UFSD.*` like this release, so there is nothing
to allocate and no `STEPLIB` to re-point. This release deletes `TUFS200`, the
1.5.x FMIDs (`TUFS150` to `TUFS154`) and those of the two release candidates
(`TUFS2R1`, `TUFS2R2`) only, and a system that is still on 1.4.0 never had any of
them. `TUFS140` still owns `MOD(UFSD)`:

```
 LIST CDS  MOD(UFSD) .
SMPCDS  MODULE ENTRIES
  NAME
UFSD      LASTUPD         = TUFS140  TYPE=ADD
          LIBRARIES       = DISTLIB=AUFSDLOD
          FMID            = TUFS140
          RMID            = TUFS140
          LMOD            = UFSD
```

A plain install does not install the server, and says so only in a place that is
easy to overlook. This is the `APPLY` step of the install job on such a system.
It ends with return code 00. The modules that 1.4.0 has and 2.0.0 keeps (`UFSD`,
`UFSDCLNP` and `UFSFMT`) read `NOT SEL`: there is no `HMA2240` and they are not
copied. The three modules that 1.4.0 does not have, `UFSDSVC`, `UFSFSCK` and `UFSMIGR`, have no
owner and are copied (`HMA2380`), so the library is not empty afterwards:

```
 APPLY S(TUFS200) DIS(WRITE) .
HMA4140    SMPCDS DIRECTORY SUCCESSFULLY LOADED FOR IN-STORAGE UPDATE OPERATIONS
HMA4180    INLINE JCLIN PROCESSING SUCCESSFUL FOR SYSMOD=TUFS200
HMA2380    COPY SUCCESSFUL - MOD=UFSDSVC - LMOD=UFSDSVC - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSFSCK - LMOD=UFSFSCK - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSMIGR - LMOD=UFSMIGR - LIBRARY=UFSLINK - SYSMOD=TUFS200 - RETURN CODE=00
HMA2270    APPLY PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFS200
HMA3680    SMPCDS IN STORAGE DIRECTORY SUCCESSFULLY REWRITTEN
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
ELEM   ELEMENT   ELEM      CURRENT  CURRENT  MAC/SRC   DISTSRC   ASSEM    LOAD MOD  ---LMOD SYSLIB---  SYSMOD   SYSMOD
TYPE   NAME      STATUS    FMID     RMID     SYSLIB    LIBRARY   NAMES                                 NAME     STATUS
MOD    UFSD      NOT SEL                                                                               TUFS200  APPLIED
MOD    UFSDCLNP  NOT SEL                                                                               TUFS200  APPLIED
MOD    UFSDSVC   APPLIED   TUFS200  TUFS200                               UFSDSVC   UFSLINK            TUFS200  APPLIED
MOD    UFSFMT    NOT SEL                                                                               TUFS200  APPLIED
MOD    UFSFSCK   APPLIED   TUFS200  TUFS200                               UFSFSCK   UFSLINK            TUFS200  APPLIED
MOD    UFSMIGR   APPLIED   TUFS200  TUFS200                               UFSMIGR   UFSLINK            TUFS200  APPLIED
```

The server that is started afterwards is still 1.4.0: `UFSD000I` names that
version. Either install 1.5.0 first and then this release (two
ordinary upgrades), or release the inventory by hand:

1. `/P UFSD`.
2. **The fallback in [uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md#the-fallback-uclin-alone)
   only**, as in the routes above; do not run its step 2 or its step 5.
   If you have already run the plain install once, as above, it has applied
   `TUFS200` and entered `UFSDSVC`, `UFSFSCK` and `UFSMIGR` as its modules. The `UCLIN` job
   of the fallback names `TUFS200` and the six modules, so it removes them
   from the zones again. It does not touch the `SMPPTS`, where the received
   `TUFS200` stays: a second install job ends at `RECV` with return code 08
   (`HMA3862 ** SYSMOD TUFS200 ALREADY RECEIVED`), and the job header says that
   no step after it runs. Take it out first with `REJECT S(TUFS210)`, the job
   that [uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md#the-fallback-uclin-alone)
   shows after the fallback. In the run with 2.0.0, `REJECT S(TUFS200)` ended
   RC 04 (`HMA4081`), and the `SMPPTS` then no longer held `TUFS200`.
3. **Steps 3 and 5**, then `/S UFSD` and read `UFSD000I` (step 8): it must name
   the version and commit you just installed.

This route was run once with release 2.0.0 (`REJECT S(TUFS200)`), on a
throwaway system that had 1.4.0
installed under SMP, after the plain install above had failed in the way shown.
The fallback ended RC 08 for the ids that system never had (see uninstall.md), the
`REJECT` ended RC 04, and steps 3 and 5 then ended RC 00 and copied the six modules
(`HMA2380`, once per module and library). The server was not started in that run.
**`UFSDSSIR` of 1.4.0 stays** in both libraries: SMP no longer owns it, and release
2.0.0 has no module of that name that it could replace. Nothing in 2.0.0 loads it.
The removal of UFSD then lists it once more (uninstall.md, step 2).

### Coming from 1.3.0

1.3.0 (`TUFS130`) already installs into `UFSD.*`, so there is no rename to
cross: nothing to allocate and no `STEPLIB` to re-point. What it shares with
1.2.x is the inventory wall — this release deletes `TUFS200`, the 1.5.x FMIDs,
`TUFS2R1` and `TUFS2R2` only, so `TUFS130` still owns `MOD(UFSD)` and a plain install prints `NOT SEL`
for the modules it owns and ends `RC 00` without installing the server.

Either install 1.4.0 and 1.5.0 first and then this release (three
ordinary upgrades), or release the inventory by hand:

1. `/P UFSD`.
2. **The fallback in [uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md#the-fallback-uclin-alone)
   only**, as in the 1.2.x route above; do not run its step 2 or its step 5.
3. **Steps 3 and 5**, then `/S UFSD` and read `UFSD000I` (step 8): it must name
   the version and commit you just installed.

The hand route has not been run from 1.3.0 to this release; the `UCLIN` it
relies on has been measured on its own.

### Coming from a non-SMP install

Before 1.2.0, UFSD was installed with a plain TSO `RECEIVE` into a load
library of the site's choosing (`UFSD.V1R0M0.LINKLIB` in the 1.1.0 guide), with
no SMP involved. (TK5 Update 6 is a case of its own, [above](#tk5-update-6).) SMP
has no record of such an install, so the check at the top of
this section finds nothing, and there is nothing to release. The route that
worked is a fresh SMP install beside the old one, then a switch-over:

1. Do a fresh install: **steps 3 to 5** of this guide, the allocation job
   included. The old load library stays as it is.
2. Re-point what names the library: `STEPLIB` in your `UFSD` and `UFSDCLNP`
   procedures, any client JCL, and the APF entry if you took the APF route
   (one IPL, as in step 5 of [Coming from 1.2.x](#coming-from-12x)).
3. `/P UFSD`, then `/S UFSD`, and read `UFSD000I` (step 8): it must name the
   version and commit you just installed. If it still names the old build, the
   `STEPLIB` was not re-pointed.
4. Only then scratch the old load library.

Your `ROOT` and `MOUNT` datasets and your PARMLIB member are not touched by any
of this.

The install job writes `UFSD.LINKLIB`, `UFSD.AUFSDLOD`, `UFSD.UFSDLOAD` and
`UFSD.SAMPLIB`. If your old install already uses one of those names, stop
first: the allocation job fails on an existing `UFSD.LINKLIB` or
`UFSD.AUFSDLOD`, and the install job's `DELOLD` step **scratches**
`UFSD.UFSDLOAD` and `UFSD.SAMPLIB`. Copy what you want out of them, or move the
old library to another name. That case has not been run.

---

## 11. Removing UFSD

Because the installation is SMP-managed, there is a defined way back — but it
is **not** the `RESTORE` followed by `REJECT` that SMP documentation leads you
to expect. Both are refused once the accept job has run: `RESTORE` because the
function was accepted, and `REJECT` because the SYSMOD is no longer in the
`SMPPTS` data set. On the system where this was measured, the cause is
`PURGE=YES` in the system entry of the `SMPPTS`; a system with `PURGE=NO` has
not been measured.

Before the accept job the install job has only applied the function, and
`RESTORE` works on a **first install** (with the `HMASMP.UFSLINK` statement, see
[section 1](#1-what-is-in-the-archive)); it is refused after an upgrade, because
SMP refuses to restore a function that deletes another one (`HMA2452 … DELETES
SYSMODS`), accepted or not. A `RESTORE` also takes the function out of the
`SMPPTS`, so a `REJECT` after it finds nothing (`HMA2462`), and a retry starts
with the install job again. `REJECT` is no way back for a function that an
`APPLY` has **successfully** applied: after an upgrade it printed `HMA4081 … NOT APPLIED OR NOT ACCEPTED`
and ended RC 04. It takes the function out of the `SMPPTS` and leaves it applied in
the target zone, so a `REJECT` between the install job and the accept job makes the
accept job end RC 12 (`HMA4012`). The
measurements are described, with the package they were made on, in
[The accept job](#the-accept-job).

An `APPLY` that ended with RC 12 and left `UFSD.LINKLIB` empty is a different
case. There `REJECT` ends with RC 00 and is the first step of the way back to a
complete installation, see
[If the `APPLY` failed](#if-the-apply-failed-and-ufsdlinklib-is-empty).

The way to remove UFSD that holds after a successful `APPLY`, accepted or not,
is the next one.

The way back is a **dummy function**, `TUFSDEL`, that deletes every release of
UFSD up to 2.1.0 and takes the load modules out of both libraries. It carries
no elements and is not a release FMID; the same procedure frees it again. Then
a `UCLIN` job removes the entries from the two SMP zones, and you read the
`LIST` and scratch the libraries. A way with `UCLIN` alone is the fallback.

The full procedure, with the jobs to submit and the messages to check, is in
[uninstall.md](https://github.com/mvslovers/ufsd/blob/main/docs/uninstall.md).

What SMP does **not** remove, because it never owned them: the copies you made
in step 6, and your UFS disks. Those are yours to delete.

---

## 12. Building clients

To build a client (HTTPD, FTPD, or your own program) against UFSD, unpack the
separate `ufsd-<version>-lib.tar.gz` release asset — it provides `include/` and
`lib/libufs.a` for the cc370 host build. The `libufs` C API and the assembler
linkage convention are documented in the _UFSD User's Guide_ (ML05-0001),
chapter 7, "Programming with libufs", and in the _UFSD Reference_ (ML05-0002),
chapter 5, "The Client Library libufs".

**A client is compiled again and linked for release 2.0.0.** Compile every
source of the client with the `libufs.h` of 2.0.0, then link it with the
`libufs.a` of 2.0.0. Linking the object modules of 1.x again is not enough,
because `UFSDLIST` has another layout: `name` holds 256 bytes where it held 60,
so the structure is 200 bytes larger and every field behind `name` has moved.
In an object module compiled with the header of 1.x, `ufs_stat()` returns 0 and
overwrites 200 bytes of the program's storage behind the structure. For this,
the source of the program does not change. A project built with MBT names the
new release as its dependency and runs `mbt deps --update`, `mbt clean` and
`mbt build`; without `mbt clean`, `mbt build` can keep the old objects and the
old load module.

A program that was linked with
the `libufs` of an earlier release looks for the subsystem `UFS1` and finds
nothing, and a program linked with the `libufs` of 2.0.0 finds no `UFS2` in
front of a server of an earlier release. In both cases the first call fails:
`ufsnew()` returns `NULL` and nothing else happens. So stop the clients, stop
UFSD, install the release, start UFSD, and start the clients that were built
again with 2.0.0. A client needs no authority for this
(see the _UFSD User's Guide_, chapter 2, "Installing UFSD", the section "After the
Upgrade to 2.0.0: the SVC and the Clients").

---

## Troubleshooting

| Symptom | Likely cause |
|---------|--------------|
| Allocation job fails, dataset already exists | It was already run. Do not force it — see the warning in step 4 |
| `RECV1`/`RECV2` fails, target exists | Something else allocated it. RECEIVE refuses to merge; scratch it and re-run |
| `APPLYCHK` ends non-zero, `APPLY` skipped | Read the SMP output — the check exists to stop before anything is written. A missing DD is the usual cause |
| SMP reports success, but the module is not where you expected | A ddname says nothing about the dataset behind it. Check the JCL, then look at the library itself |
| `S806` (module not found) at `/S UFSD` | `STEPLIB` in the procedure does not name the LINKLIB the APPLY wrote to, or the library is empty after a failed `APPLY` |
| `APPLY` ends RC 12 and `UFSD.LINKLIB` is empty | The copy failed after the old modules were deleted. Do not submit the accept job; see [If the `APPLY` failed](#if-the-apply-failed-and-ufsdlinklib-is-empty) |
| `/S UFSD` rejected — procedure not found | Procedure not copied into a PROCLIB in the started-task concatenation |
| `UFSD091E APF SETUP FAILED` | No RAKF (so no SVC 244) and no APF entry — see step 2 |
| `S0C4` right after `UFSD047I`, only with an APF-authorized LINKLIB | Release 1.2.0 or earlier. Upgrade, or drop the APF entry and let SVC 244 do it |
| `UFSD100W`, then `UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN` | The member cannot be opened: `D=` or `M=` is wrong, or the member is in a PARMLIB the procedure does not name. On TK5 this is usually `SYS2.PARMLIB` not existing — step 6. The text of `UFSD100W` says `USING DEFAULTS`, but there are none: the start ends with RC 8 |
| `UFSD106E` instead of `UFSD100W` | The member was found but could not be read to the end: an input/output error, a spanned record, a block that is too long or a damaged data set. In a concatenation, the data set with the largest block size must come first. The statements of the member are not the cause |
| `UFSD105W PARMLIB: ROOT STATEMENT MISSING` and `UFSD061E` | The member has no `ROOT` statement |
| `UFSD120E` for the root or a mount | The data set cannot be allocated: it does not exist, or it is in use. Create it first — step 7 |
| `UFSD041E ddname: FORMAT 1 DISK, CONVERT IT WITH UFSMIGR`, and for the root `UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN` | The data set is a disk of format 1, which UFSD 2.0.0 does not mount. Nothing was written to it. As the root it ends the start with RC 8. Convert it with `UFSMIGR` — section 10 |
| `UFSD041E` and `UFSD123W CANNOT MOUNT DSN=dsn ON path` | A `MOUNT` statement of the member names a disk of format 1. The server starts without that disk. The console command `MOUNT` gives `UFSD041E` alone |
| `UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx CHECK=xxxx, NO UFS1 MAGIC: BYTES 9564-9567=xxxxxxxx)` | The data set exists, but it is not a file system that UFSD mounts: its first block is not the boot block of format 1 (that gives `UFSD041E`), and the four bytes at 9564 are not the UFS1 magic `00011954` of format 2. It was not formatted with UFSFMT, or it is not the data set you meant — step 7. The message names what was found. Releases before 2.0.0 print `UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx)` and refuse a data set of format 2 the same way |
| `UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx CHECK=xxxx, BYTES 9564-9567 UNREADABLE)` or `(BOOT BLOCK UNREADABLE)` | UFSD could not read the data set to the end of the word at byte 9564 (the data set is too short), or could not read block 0 at all. Check the allocation of the data set — step 7 |
| `UFSD124E` | The superblock of the disk of format 2 is one that UFSD does not accept, or it could not be read. The data set was not formatted with UFSFMT, or it is damaged |
| `UFSD168E SVC n NOT FREE (EP xxxxxxxx LOCK xx, UNUSED EP xxxxxxxx) -- NOT STARTING` | Something else holds the SVC number, 238 unless the member says otherwise. UFSD touches nothing and the step ends with RC 8. Name a free number with `SVC NUMBER()` in the member — step 6 |
| `UFSD180E CANNOT ALLOCATE LOCK TABLE` | There is no storage for the table of the file locks, a small table that UFSD takes from the region of the step. The start ends with RC 8. Give the step a larger `REGION` |
| A client program cannot reach UFSD after the upgrade, its `ufsnew()` returns `NULL` | The program was linked with the `libufs` of an earlier release (or UFSD is of an earlier release). Compile it again and link it — section 12 |
| `S106` at start on a freshly installed library | The XMIT was uploaded in text mode. Re-upload in **binary** and re-run the install job |

The meaning of every message, with the action to take, is in the _UFSD
Reference_, appendix A, "Messages". For what to do after a failure, see
step 9 and the _UFSD User's Guide_, chapter 8, "Recovery After a Failure".
