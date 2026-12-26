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
| `<version>` | the release, e.g. `1.5.4` — it appears in every shipped file name |

It is already filled in inside the shipped jobs; you only need it to recognise
which file is which.

The **dataset names carry no version**. `UFSD.LINKLIB` is `UFSD.LINKLIB` in
every release, so the `STEPLIB` in your procedure, any client JCL naming it,
and an APF entry for it are written once and never again (issue #71). The
trade is that there is no side-by-side install: an upgrade replaces what is
there. There is no way back to the previous release: a release deletes its
predecessor, and SMP refuses a `RESTORE` of a function that deletes others (see
[section 11](#11-removing-ufsd)). Only an installation on a system that held no
earlier release can be taken out again with `RESTORE`, and only until you submit
the accept job (see [step 5](#5-install)). To take UFSD out of the system,
follow section 11.

---

## 1. What is in the archive

| File | What it is |
|------|------------|
| `README.md` | this guide |
| `ufsd-<version>-load.xmit` | the four load modules, as a TSO RECEIVE-ready XMIT |
| `ufsd-<version>-samplib.xmit` | the sample library: procedures, config pattern, format job |
| `ufsd-<version>-alloc.jcl` | allocates the datasets SMP installs into — **run once** |
| `ufsd-<version>-inst.jcl` | receives everything and applies it; ends after the `APPLY` — repeatable |
| `ufsd-<version>-accept.jcl` | accepts the function once you have tried it, and scratches the staging library — submit **after** the install job, once |

The load modules are `UFSD` (the server), `UFSDSSIR` (the SSI router),
`UFSDCLNP` (recovery utility) and `UFSFMT` (disk format utility).

The separate release asset `ufsd-<version>-lib.tar.gz` is **not** part of this
archive and is not needed to install UFSD — it is for building client programs
against `libufs`, see [Building clients](#12-building-clients).

Where everything ends up:

```
UFSD.LINKLIB     the load modules -- point STEPLIB here
UFSD.SAMPLIB     the patterns you copy from in step 6
UFSD.AUFSDLOD    SMP's distribution library (not a way back to the previous release)
```

---

## 2. Prerequisites

- **MVS 3.8j** on Hercules, up and IPLed, with SMP 4 usable (the `SMPREC` and
  `SMPAPP` procedures and the `SYS1.SMP*` datasets — present on TK4-/TK5 and
  MVS/CE as shipped).
- A userid authorised to submit jobs, to update a PROCLIB in the started-task
  concatenation, and to update a PARMLIB.
- A way to upload a **binary** file to the host — see step 3.
- Roughly 15 cylinders of DASD for the product datasets.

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

Submit `ufsd-<version>-alloc.jcl` after you have named the volumes. The job
allocates every library on a volume that you name, and it names the volumes of
an MVS/CE system by default: `TGTVOL=MVSRES` for the target library and
`DLBVOL=SMP000` for the distribution library. **On TK5** write
`TGTVOL=TK5RES,DLBVOL=TK5DLB` on the `EXEC ALLOC` statement at the end of the
job. With the defaults the job waits on TK5 with `IEF238D ... REPLY DEVICE NAME
OR 'CANCEL'`, because the volume is not mounted: reply `CANCEL`, correct the
volumes and submit the job again. The libraries are on the volumes that you name.
The space is in cylinders.

It creates `UFSD.LINKLIB` and `UFSD.AUFSDLOD` and nothing else. The libraries
the next step receives into are deliberately **not** allocated here: TSO
RECEIVE creates its own target and refuses to merge into an existing dataset.
The step `CHECK` looks into the catalog first. On a first run it prints
`IDC3012I ENTRY UFSD.LINKLIB NOT FOUND` and the same for `UFSD.AUFSDLOD`, and
ends RC 00: that is the answer wanted.

Expect `COND CODE 0000`.

> **Run this once ever — not once per release.** Since the names carry no
> version, a later upgrade finds both datasets already there and must skip
> this step; running it again ends `COND CODE 0008`: `CHECK` lists the two libraries and ends
> RC 08, `ALLOC` does not run, and nothing is allocated.
>
> **While UFSD is running,** the job does not get that far. The started task holds
> `UFSD.LINKLIB` in its `STEPLIB`, so the job waits with `IEF099I ... WAITING FOR
> DATA SETS` before `CHECK` runs. It ends `COND CODE 0008` only after `/P UFSD`.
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

The job runs six steps, each conditional on the one before, so it stops at
the first failure rather than building on it. **It ends after the `APPLY`**:
the function is applied, not accepted. The accept is a job of its own,
`ufsd-<version>-accept.jcl`, which you submit when you have tried the product
(see [The accept job](#the-accept-job) below). The packages of the releases up
to 1.5.2 had five files and one job with eight steps, whose last two were
`ACCEPT` and `CLEANUP`.

| Step | What it does |
|------|--------------|
| `DELOLD` | scratches the RECEIVE targets, so the job can be re-run |
| `RECV1` | load XMIT → `UFSD.UFSDLOAD` (a staging library) |
| `RECV2` | samplib XMIT → `UFSD.SAMPLIB` |
| `RECV` | receives the SYSMOD into the SMP inventory |
| `APPLYCHK` | dry run — `APPLY` only proceeds if this ends RC 0 |
| `APPLY` | copies the load modules into `UFSD.LINKLIB` |

The SYSMOD travels inline in the job — there is no third file to upload.

**Submitted again.** An install job that is submitted while the SYSMOD is already
received ends RC 08: the step `RECV` says `HMA3862 ** SYSMOD <fmid> ALREADY
RECEIVED`, the steps `APPLYCHK` and `APPLY` do not run, and nothing is copied.
Take the SYSMOD out first — `REJECT` if it is only received, `RESTORE` if it is
applied (the header of the job says so) — and submit the job again.

**What a good run looks like.** On a fresh install, every step `COND CODE 0000`,
and in the SMP output:

```
HMA3930    SYSMOD <fmid> SUCCESSFULLY RECEIVED
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=LINKLIB
           - RETURN CODE=00                          (and one per module)
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
```

The status report that follows lists the four releases that this one deletes
as `DELETED` even on a fresh install, because the SYSMOD names them in its
`DELETE` operand:

```
SYSMOD   STATUS    TYPE      FMID     REQUISITE AND SUPEDBY SYSMODS
TUFS150  DELETED   FUNCTION
TUFS151  DELETED   FUNCTION
TUFS152  DELETED   FUNCTION
TUFS153  DELETED   FUNCTION
TUFS154  APPLIED   FUNCTION  TUFS154
```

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

`UFSD`, `UFSDSSIR`, `UFSDCLNP` and `UFSFMT` must all be there.

If the listing is empty while the job log said success, the `APPLY` printed
`NOT SEL` instead of `HMA2380`: some other SYSMOD owns those module names in
the SMP inventory. Release 1.5.4 deletes 1.5.0 to 1.5.3 and nothing
older, so the owner is cleared as part of the install only when you come from one
of them. The usual cause is an older release: a system still on 1.4.0
(`TUFS140`), 1.3.0 (`TUFS130`) or 1.2.x (`TUFS120`)
installing 1.5.4 -- see section 10, which starts with the check that tells the cases apart. Otherwise the names were
claimed by something this release does not know about: a test install under a
throwaway id, or ufsd 1.1.x, which was never released but was applied on at
least one system under `TUFS110`. `LIST CDS MOD(UFSD) .` names the owner;
the `UCLIN` job in the fallback of
[uninstall.md](https://github.com/mvslovers/ufsd/blob/v1.5.4/docs/uninstall.md#the-fallback-uclin-alone)
removes it.

SMP **copies** these modules rather than re-binding them, which is why the
authorisation code and the link attributes are exactly what the build produced.

### The accept job

`ufsd-<version>-accept.jcl` (job `UFSDACC`) has four steps. Nothing in it needs
editing, because it names the same data sets as the install job.

| Step | What it does |
|------|--------------|
| `GUARD` | `LIST CDS SYSMOD(<fmid>)`: ends RC 00 when the function is applied, RC 04 when it is not. Only RC 00 goes on |
| `NOTAPPL` | runs only when `GUARD` ended RC 04: prints `<fmid> IS NOT APPLIED: NOTHING ACCEPTED, NOTHING SCRATCHED` and ends the job RC 08 |
| `ACCEPT` | copies the four modules into `UFSD.AUFSDLOD`, the distribution library, and makes this level the base that the `RESTORE` of a later PTF returns to |
| `CLEANUP` | scratches the staging library `UFSD.UFSDLOAD`, only when `GUARD` and `ACCEPT` both ended RC 00 |

**Why it is a job of its own.** `ACCEPT` is the point without a way back: SMP
refuses `RESTORE` and `REJECT` for an accepted function. The install job does
not make that decision for you. Start the server, try it (step 8), then submit
the accept job. The header of the job says the same.

The gate is the entry of `<fmid>` in the target zone, not the return code of the
install job: after an upgrade the install job ends CC 0004, and the accept job
runs through all the same. Submit it after an install job whose `APPLYCHK` and
`APPLY` ended RC 00, or RC 04 for `HMA2461` alone. Do not submit it after RC 08
or RC 12.

What the two jobs leave behind:

| | After `UFSDINS` | After `UFSDACC` |
|---|---|---|
| Job end | first install: CC 0000, every step RC 00. Upgrade: CC 0004, `APPLY` RC 04 (`HMA2461`) | CC 0000 |
| `<fmid>` in the target zone (CDS) | `REC APP` | `REC APP ACC` |
| `<fmid>` in the distribution zone (ACDS) | not found | `REC APP ACC RGN` |
| the previous release (upgrade) | CDS: mark only (`DELBY = <fmid>`). ACDS: still `REC APP ACC RGN` | mark only, in both zones |
| `UFSD.LINKLIB` | the new modules | the new modules |
| `UFSD.AUFSDLOD` | first install: empty. Upgrade: the previous release's modules | the new modules, the same as in `UFSD.LINKLIB` |
| `UFSD.UFSDLOAD` (staging library) | present | scratched |

The entry of the function in the target zone, after the install job and after
the accept job. The `DELETE VER` line names the four releases that the function
deletes:

```
 LIST CDS  SYSMOD(TUFS154) .
SMPCDS   SYSMOD ENTRIES
  NAME
TUFS154   TYPE            = FUNCTION
          STATUS          = REC  APP
          FMID            = TUFS154
          JCLIN           = YES
          DATE/TIME REC   = 26.359  13:39:18
                    APP   = 26.359  13:39:57
          DELETE VER(001) = TUFS153   TUFS152   TUFS151   TUFS150
          MOD             = UFSD      UFSDCLNP  UFSDSSIR  UFSFMT
```

After the accept job the `STATUS` line reads `REC  APP  ACC`, and `LIST ACDS`
shows `REC  APP  ACC  RGN`.

Until the accept job has run, the function is `REC APP` and the staging library
is there. `RESTORE` worked **on a first install** in the test: it deleted the
four modules from `UFSD.LINKLIB` and took `<fmid>` out of the target zone. It
does not work after an upgrade, because SMP refuses to restore a function that
deletes others, and it is refused after the accept job (see
[section 11](#11-removing-ufsd)). After a `RESTORE` the accept job does not run:
`GUARD` ends RC 04, the step `NOTAPPL` ends RC 08, and nothing is accepted or
scratched. Run the install job again first.

The `ACCEPT` step prints one `HMA2380` for each module, this time for the
library `AUFSDLOD`:

```
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=AUFSDLOD
           - SYSMOD=<fmid> - RETURN CODE=00          (and one per module)
```

**Submitting the accept job a second time** ends it with `JCL ERROR`: the first
run scratched the staging library, and the `ACCEPT` step names it
(`IEF212I UFSDACC HMASMP ACCEPT UFSDLOAD - DATA SET NOT FOUND`). `GUARD` ends RC
00, no step after it runs, so the second run changes nothing.

After the accept job, check three more things: `UFSD.AUFSDLOD` lists the four
members, `UFSD.UFSDLOAD` is gone, and `LIST CDS SYSMOD(<fmid>)` and
`LIST ACDS SYSMOD(<fmid>)` show the function as `REC APP ACC` (the ACDS adds
`RGN`).

**What has been measured, and with what.** These statements, and the two tables
above, were measured on TK5 test containers with a package of 1.5.4 that was
built from the sources of the release with the toolchain that the release
workflow pins (mbt 3.0.1, cc370 1.6.3, libc370 2.25.1; `FMID TUFS154`,
`DELETE(TUFS153,TUFS152,TUFS151,TUFS150)`): a first install and the accept job
after it, a second submit of the accept job, the accept job after a `RESTORE`, a
`RESTORE` before and after the accept, and upgrades from 1.5.0, 1.5.2 and 1.5.3,
the accept job after the last of them. Not measured: the accept job on MVS/CE,
on a system with more than one SMP product in the zones, and the package that the
tagged release builds.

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
`MOUNT` for `UFSD.ARCHIVE`, and comments.

`HTTPD.WEBROOT.UFS` is the web content disk that HTTPD's own installation guide
creates, mounted read-only on HTTPD's default `DOCROOT`, `/www`. If you do not
run HTTPD, delete that line.

- `ROOT` is required and is mounted on `/`.
- `MOUNT` mode is `RO` or `RW`; `OWNER(userid)` restricts writes to one user.
- Delete or comment out every `MOUNT` you are not going to create. A `#` in the
  first non-blank column comments a line out — it has to be first, because a
  `#` anywhere else is data (dataset names may contain one).

The statements are described in the _UFSD User's Guide_, chapter 4,
"Configuring UFSD", and in full in the _UFSD Reference_, chapter 2, "The
UFSDPRM Statements".

---

## 7. Create the UFS disks

Each mounted filesystem is one dataset holding a formatted UFS image. At
minimum you need the `ROOT` dataset before the first start.

Use `UFSD.SAMPLIB(UFSFMT)`. It is a complete job that allocates the
dataset and formats it in two steps, on MVS, with nothing to install and
nothing to upload. Edit the dataset name, the `SPACE` and the `OWNER`, then
submit it once per filesystem.

The member carries a space-planning table in its comments. At `BLKSIZE=4096`,
256 blocks is about 1 MB. The number of inodes is fixed when the disk is
formatted and follows the block count, but the inode list is never shorter than
two blocks: at the defaults a disk of up to 799 blocks (3.1 MB) holds at most
62 files, however much space is free. Subdirectories consume an inode too.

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
  difference fails the mount with `UFSD062E` and `UFSD124E`.

It reports what it actually did as `UFSFMT26I` — MVS rounds an allocation up to
a track boundary, so the disk is often slightly larger than you asked for.

Planning, the control statements and the report are described in the _UFSD
User's Guide_, chapter 3, "Creating Disks", and in the _UFSD Reference_,
chapter 3, "The UFSFMT Utility".

---

## 8. Start and verify

```
/S UFSD                      default member (UFSDPRM0)
/S UFSD,M=UFSDPRM1           alternate member
/S UFSD,D='SYS1.PARMLIB'     alternate PARMLIB -- TK5, see step 6
```

A healthy start ends in `UFSD001I … READY`. The set of lines depends on your
configuration; this is the console of a 1.5.4 system with three filesystems.
The version, the build stamps and the addresses are those of that system. The
hash in `UFSD000I` is the commit of the build the screen was taken from; your
console shows the commit of your build:

```
UFSD000I UFSD 1.5.4 (061E23F) STARTING
UFSD005I LIBC370 2.25.1 (FCDE4E8)
UFSD007I AUTHORIZED BY SVC (MODULE KEY 8)
UFSD030I CSA ALLOCATED: ANCHOR=009D6F48
UFSD031I   REQUEST POOL: 32 BLOCKS, 9K
UFSD032I   BUFFER POOL:  16 BLOCKS, 64K
UFSD033I   TRACE BUFFER: 256 ENTRIES, 4K
UFSD034I SSCT REGISTERED, SUBSYSTEM NAME=UFS1
UFSD035I SSI ROUTER LOADED AT 00ACC188
UFSD045I SESSION TABLE: 64 SLOTS
UFSD047I GLOBAL FILE TABLE: 256 SLOTS
UFSD060I MOUNTED UFSD.ROOT ON / (ROOT)
UFSD060I MOUNTED UFSD.SCRATCH ON /tmp (RW)
UFSD060I MOUNTED HERC01.UFSHOME ON /u/herc01 (RW, OWNER=HERC01)
UFSD040I 3 FILESYSTEM(S) MOUNTED
UFSD001I UFSD 1.5.4 READY -- 3 DISKS, 78K CSA, 64 SESSIONS, 256 FILES
```

The first start after an upgrade from 1.5.2 or earlier has the messages of the
scan between `UFSD047I` and the `UFSD060I` of each file system, see
[section 10](#10-upgrading-from-an-earlier-release).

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

The commands are described in the _UFSD User's Guide_, chapter 5, "Running
UFSD", and in full in the _UFSD Reference_, chapter 1, "Operator Commands".

**When you have tried it, submit `ufsd-<version>-accept.jcl`.** Until then the
function is only applied, and the staging library is still there (step 5,
[The accept job](#the-accept-job)).

---

## 9. Recovery

A clean `/P UFSD` frees all CSA. After a cancel (`/C UFSD`), an abend, or a
stop that found clients still at work, the CSA is deliberately **retained**,
so that a dump still has something to describe. The console shows `UFSD098W`
for the stop with clients, and `UFSD098E` and then `UFSD097W` for a cancel or
an abend.

You do not normally have to do anything about it: `/S UFSD` reclaims the
retained CSA and the stale SSCT before it registers. Just start it again.

The start refuses to reclaim when the server it finds is still running
(`UFSD155W`, `UFSD002E`), and when it cannot check that (`UFSD156W`).
`UFSDCLNP` frees the same storage without starting a server. Use it when the
start refuses with `UFSD156W` and you know that no server runs:

```
/S UFSDCLNP                  (or submit it as a batch job, PGM=UFSDCLNP)
/S UFSD
```

It is safe to run when UFSD is not registered; it reports that there is nothing
to do and ends RC 0. When the server is running it refuses with `UFSD157W` and
RC 8.

Recovery is described in the _UFSD User's Guide_, chapter 7, "Recovery After a
Failure"; the messages are in the _UFSD Reference_, appendix A.

---

## 10. Upgrading from an earlier release

**First ask SMP which FMID owns the modules**, because a release deletes only
the releases that its SYSMOD names. Release 1.5.4 names 1.5.0 to 1.5.3, as 1.5.3
named 1.5.0 to 1.5.2. The releases before 1.5.3 named only the one just before
them:

```
//LIST    EXEC SMPAPP
//SMPCNTL  DD  *
 LIST CDS  MOD(UFSD) .
 LIST ACDS MOD(UFSD) .
/*
```

- **`TUFS153`, `TUFS152`, `TUFS151` or `TUFS150`:** an upgrade from 1.5.0 to
  1.5.3. Run `/P UFSD`, the install job, then `/S UFSD`. See
  [Coming from 1.5.0 to 1.5.3](#coming-from-150-to-153).
- **`TUFS140`:** 1.4.0 — not deleted by this release. See
  [Coming from 1.4.0](#coming-from-140).
- **`TUFS130`:** 1.3.0 — likewise not deleted by this release.
  See [Coming from 1.3.0](#coming-from-130).
- **`TUFS120`:** 1.2.x. See [Coming from 1.2.x](#coming-from-12x).
- **not found:** a fresh install, or a system that never had UFSD under SMP —
  see [Coming from a non-SMP install](#coming-from-a-non-smp-install) for the
  latter. Run the allocation job, then the install job.

Every release has an FMID of its own. `TUFS154` is the FMID of this release. It
deletes `TUFS153`, `TUFS152`, `TUFS151` and `TUFS150`. An older owner of `MOD(UFSD)` is left
in place, and then SMP installs nothing.

**Do not run `F UFSD,REBUILD` on 1.5.0, 1.5.1 or 1.5.2. Upgrade instead.** After
a `REBUILD`, or after a write that found the list of free blocks empty, those
releases can give a block that files use to a second file. Nothing is reported,
and the next writes overwrite the first file. The test that shows it fails on
release 1.4.0 as well; it was not run on older releases. The list that release
1.5.3 and later build ends with an end mark, which prevents that.

**The first read/write mount after an upgrade from 1.5.2 or earlier scans the
file system, and you do not enter `F UFSD,REBUILD`.** A disk that release 1.5.3
has mounted read/write has the end mark already, so the upgrade from 1.5.3 does
not scan it. UFSD rebuilds a list without the end
mark by itself, once, at the first read/write mount, which is the start of UFSD
for the file systems of the configuration member. Each such file system shows the
messages of the scan and then `UFSD158I FREE BLOCK LIST OF DSN=dsn HAD NO END MARK,
REBUILT (FREEBLK=n)` at the start, and the next start is silent. This is the
first start after an upgrade from 1.5.2 on a system with three file systems:

```
UFSD070I FREE BLOCK SCAN: FOUND 50 BLOCKS (CACHE REFILLED TO 51)
UFSD076I FREE INODE SCAN: FOUND 59 INODES (CACHE REFILLED TO 59)
UFSD158I FREE BLOCK LIST OF DSN=UFSD.ROOT HAD NO END MARK, REBUILT (FREEBLK=51)
UFSD060I MOUNTED UFSD.ROOT ON / (ROOT)
UFSD070I FREE BLOCK SCAN: FOUND 50 BLOCKS (CACHE REFILLED TO 51)
UFSD076I FREE INODE SCAN: FOUND 126 INODES (CACHE REFILLED TO 64)
UFSD158I FREE BLOCK LIST OF DSN=UFSD.SCRATCH HAD NO END MARK, REBUILT (FREEBLK=51)
UFSD060I MOUNTED UFSD.SCRATCH ON /tmp (RW)
UFSD070I FREE BLOCK SCAN: FOUND 50 BLOCKS (CACHE REFILLED TO 51)
UFSD076I FREE INODE SCAN: FOUND 126 INODES (CACHE REFILLED TO 64)
UFSD158I FREE BLOCK LIST OF DSN=HERC01.UFSHOME HAD NO END MARK, REBUILT (FREEBLK=51)
UFSD060I MOUNTED HERC01.UFSHOME ON /u/herc01 (RW, OWNER=HERC01)
UFSD040I 3 FILESYSTEM(S) MOUNTED
```

The lines between `UFSD047I` and `UFSD040I` are shown; the lists had been built
by a `REBUILD` of release 1.5.2. The scan takes as long as a `REBUILD` of that
file system, so the first start can take longer on a large disk, and clients wait
until it is over. The scan was not timed in the tests, which used small disks. A read-only mount neither scans nor writes. If the scan fails,
`UFSD159W` says so and the file system is mounted all the same. If the scan
itself failed, nothing has been written. If only the write of the superblock
failed, the list in memory is complete, but the disk may not carry the mark.
Remove the cause and enter `F UFSD,REBUILD`. From release 1.5.4, a scan also
fails when it cannot read an inode, and the file system then has no new blocks
to give: after a failed scan, and once the list of free blocks is used up,
`mkdir` and writes that need a new block get 44 (no space). Only blocks that are
freed afterwards can be used again. Files whose inodes can be read can still be
read. A disk that `UFSFMT` has formatted gets the scan at its first
read/write mount, too, because the utility does not write the mark.

**Files that already share a block stay damaged** (see 1.5.2 in `CHANGELOG.md`).
Neither the mount nor `REBUILD` repairs them.

**There is no way back to 1.5.2 on a disk that 1.5.3 or later has written.** 1.5.2 mounts
the disk and reads it. It reads the end mark as a block number, and a write can
then be lost: in tests, one of 40 files of 32 KB came back shorter than written,
although the client had been told that the write worked. After that 1.5.2 builds
its list without the mark again. In one test the disk could no longer be mounted
by 1.5.3 afterwards (`UFSD044E ... NOT A VALID UFS DISK`), because 1.5.2 had
given block 0, the boot block, to a file. That was seen once, and it was not
tested whether it happens every time. If you must go back, format the file
systems again or restore them from a copy. The tests were made on test
containers.

### Coming from 1.5.0 to 1.5.3

An upgrade from one of these releases is **step 3 and step 5, and then the accept
job** (step 5, [The accept job](#the-accept-job)), and nothing else. The dataset
names do not change between releases, and the SYSMOD removes its predecessors on
its own — there is no inventory work for you to do first. One install job takes a
system on 1.5.0, 1.5.1, 1.5.2 or 1.5.3 to this release, whichever of the four it
is on.

**Skip step 4.** `UFSD.LINKLIB` and `UFSD.AUFSDLOD` are already there. The
alloc job would end at step `CHECK` with RC 08 and `ALLOC` would not run
(step 4) — harmlessly, but it has nothing to do.

**There is no `UCLIN` step any more.** Each release carries its own FMID and
deletes the releases before it — 1.5.4 is `TUFS154` and its `++VER` reads
`DELETE(TUFS153,TUFS152,TUFS151,TUFS150)`. SMP deletes their load modules from the target
library and copies the new ones in, and the module entries in its inventory
become this release's. The removal in
[uninstall.md](https://github.com/mvslovers/ufsd/blob/v1.5.4/docs/uninstall.md)
is for **removing** UFSD, not for replacing it — its dummy function would empty
and its last step would scratch the datasets you are installing into.

**Install `UFSD`, `UFSDSSIR` and `UFSDCLNP` together.** Since 1.5.1 the free
request and buffer pools of the server are changed with a double-word
compare-and-swap, and the anchor the server keeps in common storage is 152
bytes long instead of 132 (anchor version 2). Releases 1.5.2 to 1.5.4 leave that
layout as it is; the rule below stays all the same. The router `UFSDSSIR` and the
cleanup utility `UFSDCLNP` use that layout, so all three modules must come from
the same release; a router of 1.5.0 would work on a pool head word that the 1.5.1
server no longer maintains. The request queue is also shared by a new rule: the
router adds a request to one chain with a compare-and-swap, and the server takes
the whole chain and keeps the requests in a list of its own. The anchor word that
a 1.5.0 router uses as the tail of the queue is that list in 1.5.1, so a router
and a server from different releases do not agree on where the queue ends. The
install job cannot get this wrong, because one
SYSMOD carries all of them. It matters if you copy modules by hand or keep a
second library with an older `UFSDCLNP` or `UFSDSSIR` in a `STEPLIB`.

**Stop the server.** `/P UFSD` before the install job, `/S UFSD` after. A
running STC holds its own copy of the load module in storage and would go on
using it, so an upgrade that skips this looks like it did nothing.

**Expect RC 04 from the APPLY, and let it stand.** A deleted FMID has no
backup entry in `SYS1.SMPSCDS` and never will, so the step reports success and
*then* a 4. This is the `APPLY` of an upgrade from 1.5.3:

```
 APPLY S(TUFS154) DIS(WRITE) .
HMA4140    SMPCDS DIRECTORY SUCCESSFULLY LOADED FOR IN-STORAGE UPDATE OPERATIONS
HMA2240    SUCCESSFULLY DELETED LMOD UFSD ON LINKLIB LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDCLNP ON LINKLIB LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSDSSIR ON LINKLIB LIBRARY
HMA2240    SUCCESSFULLY DELETED LMOD UFSFMT ON LINKLIB LIBRARY
HMA4180    INLINE JCLIN PROCESSING SUCCESSFUL FOR SYSMOD=TUFS154
HMA2380    COPY SUCCESSFUL - MOD=UFSD - LMOD=UFSD - LIBRARY=LINKLIB - SYSMOD=TUFS154 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSDCLNP - LMOD=UFSDCLNP - LIBRARY=LINKLIB - SYSMOD=TUFS154 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSDSSIR - LMOD=UFSDSSIR - LIBRARY=LINKLIB - SYSMOD=TUFS154 - RETURN CODE=00
HMA2380    COPY SUCCESSFUL - MOD=UFSFMT - LMOD=UFSFMT - LIBRARY=LINKLIB - SYSMOD=TUFS154 - RETURN CODE=00
HMA2270    APPLY PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFS154
HMA2461    SYSMOD TUFS153 NOT FOUND ON SMPSCDS LIBRARY
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 04
```

That is the expected result of a replacement. The install job ends `COND CODE
0004`, and the accept job does not look at that code.

**Check the members, not the condition codes.** The messages that prove the
upgrade happened are, per module, `HMA2240` (the old module is deleted) and
`HMA2380` (the new one is copied), as above. In an upgrade, the element reports
that follow can show `NOT SEL` next to the deleted predecessor, for instance
`TUFS153 DELETED`. That is normal; what shows that the upgrade happened is the
pair `HMA2240` and `HMA2380` for each module, and the member list of
`UFSD.LINKLIB` from step 5, which must show all four modules. A `NOT SEL` *in place of*
`HMA2380` is the failure described next.

If SMP meets an element it does not own it prints `NOT SEL` instead, copies
nothing, and still ends RC 00 with `HMA2270 ... SUCCESSFULLY COMPLETED` — an
install that reports success and changes nothing. Read `UFSD000I` after the
restart as the final word: it names the version and the commit the running
module was built from. (`UFSD005I` reports the libc370 it was linked against,
not the UFSD build -- it will not tell you whether the upgrade took.)

**Files that an earlier release changed stay changed.** Releases up to 1.5.3 did
not refuse a name below a regular file. `mkdir /dir/file/name`, or an open for
writing of it, wrote the new entry into `file` as if it were a directory, which
changed the file without a message. A mount point configured below a regular file
did the same. The upgrade does not repair such a file: write it again. Names that
were created below it are no longer found. Their inodes and blocks stay
allocated.

**A data set is mounted only once if one of the mounts writes.** Releases up to
1.5.3 mounted a data set a second time on another path. Before the upgrade,
check the configuration member: if it names a data set twice and one of the two
is `MODE(RW)`, or names the root data set again, the second mount is gone after
the next start (`UFSD184E`, then `UFSD123W`). The mounts are made in the order of
the depth of their paths, then in the order of the member; the one made first
stays. The upgrade does not repair a file system that two mounts have damaged.

**The upgrade does not repair a directory that an earlier release damaged.**
Before release 1.5.4, `ufs_rmdir` of a path that ends in `.` returns 0 for an
empty directory: it frees the directory and leaves its name in the parent, and
the next new directory can get the same place on disk, so that two names show
one directory. If a file system that is mounted read/write is empty, the path of
its mount point with `/.` or `/..` at the end, such as `/tmp/.`, frees its root
directory. Release 1.5.4 refuses both endings.

**A directory that could not be read.** Before release 1.5.4, UFSD took a
directory that it could not read for one without the name: `mkdir` and an open
for writing could add a name a second time, and `rmdir` could remove a directory
that was not empty. The upgrade does not repair a directory that holds a name
twice, and it does not bring back entries that were lost this way. From release
1.5.4, such a request ends with the code 52 (IO).

**A file that was overwritten after a failed open.** Before release 1.5.4, an
open for writing that failed with the code 52 (IO) could leave the blocks of the
file free while the file still named them. Files written later got these blocks
and overwrote it. The upgrade does not repair such a file. It must be written
again, and in this order, because it names blocks that belong to other files:

1. Make sure that no program has the file open, not even for reading. The blocks
   of a removed file that is open are released at its last close, which must not
   happen after `REBUILD`.
2. Remove the file.
3. Enter `F UFSD,REBUILD`.
4. Write the file again only when `REBUILD` has answered `UFSD074I` for this file
   system. Let no program write to the file system between the removal and that
   answer.

Do not open the damaged file for writing: the new text could overwrite the other
files. After these steps, the second number of `FREEBLK=` in `UFSD018I` can be
too high, because the removal also counts blocks as free that other files use.
`REBUILD` does not correct it.

**A file whose indirect block could not be read.** A file of more than 16 blocks
(64 KB at a block size of 4096) keeps the addresses of its further blocks in an
indirect block. Before release 1.5.4, when UFSD could not read that block, a
read ended after the 16th block as at the end of the file, without an error. A
write could report success although it had put an empty block in the place of
one that held data. The upgrade does not repair a file that was changed this
way, or a copy that was cut short: write it again. If the indirect block still
cannot be read, restore the data set from a copy first. From release 1.5.4,
such a read or write ends with the code 52 (IO).

**A write that did not reach the inode.** Before release 1.5.4, a write reported
success although UFSD could not store the new length and the new blocks of the
file. The file on the disk can be shorter than what was written, or empty. The
upgrade does not repair it: write it again. From release 1.5.4, such a write
ends with the code 52 (IO). Both changes are in the server: a program does not
have to be linked again for them.

**A scan over an inode that could not be read.** Up to release 1.5.3, a scan
for free blocks skipped an inode that it could not read and counted the blocks of
that file as free. `REBUILD` and the mount reported success, and files written
later could overwrite the file. The upgrade does not repair files that already
share a block. A list of free blocks that such a scan wrote stays on the disk,
and 1.5.4 hands out its blocks without a new scan. They can include blocks of
that file. If `UFSD063E` has named a disk, or if in doubt, enter
`F UFSD,REBUILD` right after the upgrade, before programs write. If the inode
still cannot be read, `REBUILD` fails, nothing is handed out from the old
list, and writes that need a new block can end with 44 (no space). Such a
`REBUILD` does not write the list of free blocks: the old list stays on the disk
until UFSD writes the superblock again, for instance when a file is removed, at
an unmount or at a stop. If the system goes down before that, the next start
uses the old list again. Enter `F UFSD,REBUILD` again after such a start. Then
write a damaged file again in the order given above for a failed open.

**An open file that was removed.** The upgrade does not repair a file or
directory that an earlier release damaged when an open file was removed. Write
it again.

**A damaged disk can be refused.** A disk whose superblock names the wrong number
of inodes per block is damaged. Releases up to 1.5.3 mount such a disk. Release
1.5.4 does not: the mount fails with `UFSD062E` and `UFSD124E`. If it is the root
file system, UFSD does not start (`UFSD061E`). If it is another file system of
the configuration member, `UFSD123W` follows, and UFSD starts without it.
Restore the data set from a copy, or format it again with `FORCE`, which destroys
its files. A disk that `UFSFMT` or `ufsd-utils` has formatted has the right
number.

**Programs that use UFSD need no rebuild.** The layout of the requests is the
same as in 1.5.1 to 1.5.3. Compared with these releases, the client library
`libufs` changes in one function: `ufs_fopen` takes the storage for the handle
before it sends the request. A program that has been linked again with it no
longer loses a file when it runs short of memory in an open for writing. In a
test for this release, the HTTPD 4.3.0 of the TK5 image with its mvsMF, neither
rebuilt, created and listed files on a 1.5.4 server. The statement about the
requests was checked against the source.

The upgrades from 1.5.0, 1.5.2 and 1.5.3 were run for this guide, each on a test
container with the previous release installed from its own package. After the
upgrades from 1.5.0 and 1.5.2, with free lists that the old release had rebuilt,
the first start showed `UFSD158I` for every file system. After the upgrade from
1.5.3 it showed none. The upgrade from 1.5.1 was not run for this guide.

### Coming from 1.2.x

1.2.0, 1.2.1 and 1.2.2 put their datasets in `UFSD.V1R2M0.*`, `UFSD.V1R2M1.*`
or `UFSD.V1R2M2.*`, and all three shipped under the same FMID `TUFS120`. Later
releases install into `UFSD.*` instead, so the first upgrade across the rename
is a **move**: the old datasets are not written to, and you scratch them
yourself once the new server is up.

**Only 1.3.0 deletes `TUFS120`.** The releases up to 1.5.2 delete the one
immediately before them, 1.5.3 deletes the three before it and 1.5.4 the four
before it, and nothing older, so this release (`TUFS154`,
`DELETE(TUFS153,TUFS152,TUFS151,TUFS150)`) leaves `TUFS120` owning `MOD(UFSD)`. SMP then prints `NOT SEL` for every
module, copies nothing and ends `RC 00`: the trap described under section 5 of this guide.
Release the inventory by hand first, in step 2.

1. `/P UFSD`.
2. **The fallback in [uninstall.md](https://github.com/mvslovers/ufsd/blob/v1.5.4/docs/uninstall.md#the-fallback-uclin-alone)
   only** -- the `UCLIN` job, which edits the CDS and the ACDS and touches no
   library. Read its `LIST` as step 4 there says. **Do not run its step 2**
   (the dummy function empties the libraries) **or its step 5**, which scratches
   them.
3. **Step 4 of this guide** — the alloc job creates `UFSD.LINKLIB` and
   `UFSD.AUFSDLOD` beside the old ones. This is the one upgrade that runs it.
4. **Steps 3 and 5**, unchanged. After step 2, this is a fresh install as far
   as SMP is concerned. **It does not touch the old datasets.** SMP records the
   *ddname* an element was installed through and never the dataset behind it,
   so it resolves `LINKLIB` in this job — where it names the new library — and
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

### Coming from 1.4.0

1.4.0 (`TUFS140`) installs into `UFSD.*` like this release, so there is nothing
to allocate and no `STEPLIB` to re-point. This release deletes `TUFS150` to
`TUFS153` only, and a system that went from 1.4.0 to 1.5.4 never had them. `TUFS140` still owns `MOD(UFSD)`:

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

A plain install then does nothing, and says so only in a place that is easy to
overlook. This is the `APPLY` step of the install job on such a system. It ends
with return code 00, there is no `HMA2380` and no `HMA2240`, and every module
reads `NOT SEL`:

```
 APPLY S(TUFS154) DIS(WRITE) .
HMA4140    SMPCDS DIRECTORY SUCCESSFULLY LOADED FOR IN-STORAGE UPDATE OPERATIONS
HMA4180    INLINE JCLIN PROCESSING SUCCESSFUL FOR SYSMOD=TUFS154
HMA2270    APPLY PROCESSING SUCCESSFULLY COMPLETED FOR SYSMOD TUFS154
HMA3680    SMPCDS IN STORAGE DIRECTORY SUCCESSFULLY REWRITTEN
HMA2050    APPLY PROCESSING COMPLETED - HIGHEST RETURN CODE IS 00
ELEM   ELEMENT   ELEM      CURRENT  CURRENT  MAC/SRC   DISTSRC   ASSEM    LOAD MOD  ---LMOD SYSLIB---  SYSMOD   SYSMOD
TYPE   NAME      STATUS    FMID     RMID     SYSLIB    LIBRARY   NAMES                                 NAME     STATUS
MOD    UFSD      NOT SEL                                                                               TUFS154  APPLIED
MOD    UFSDCLNP  NOT SEL                                                                               TUFS154  APPLIED
MOD    UFSDSSIR  NOT SEL                                                                               TUFS154  APPLIED
MOD    UFSFMT    NOT SEL                                                                               TUFS154  APPLIED
```

The server that is started afterwards is still 1.4.0: `UFSD000I` names that
version. Either install 1.5.0 first and then this release (two ordinary
upgrades), or release the inventory by hand:

1. `/P UFSD`.
2. **The fallback in [uninstall.md](https://github.com/mvslovers/ufsd/blob/v1.5.4/docs/uninstall.md#the-fallback-uclin-alone)
   only**, as in the routes above; do not run its step 2 or its step 5.
3. **Steps 3 and 5**, then `/S UFSD` and read `UFSD000I` (step 8): it must name
   the version and commit you just installed.

**Run the `UCLIN` job before the install job.** If you ran the install job first,
as shown above, the SYSMOD stays received in SMP, and the fallback removes only
its entry in the target zone. The install job that you run after the fallback
then ends RC 08 in the step `RECV`, because SMP says `HMA3862 ** SYSMOD TUFS154
ALREADY RECEIVED`. The steps `APPLYCHK` and `APPLY` do not run, and nothing is
copied. Take the SYSMOD out of the `SMPPTS` first, as the header of the install
job says:

```
//UFSDRJ   JOB (SYS),'REJECT',CLASS=A,MSGCLASS=H
//REJECT  EXEC SMPAPP
//SMPCNTL  DD  *
 REJECT S(TUFS154) .
/*
```

The `REJECT` ends RC 04 with `HMA4081 SYSMOD TUFS154 NOT APPLIED OR NOT
ACCEPTED`, then `HMA2270 REJECT PROCESSING SUCCESSFULLY COMPLETED`. The install
job after it ends `COND CODE 0000` and copies the four modules.

Both orders were run on a throwaway system that had 1.4.0 installed under SMP and
its server running. The install job came first and did nothing, as shown above.
The fallback ended RC 08 for the ids that system never had (see uninstall.md). In
the first system, the second install job ended RC 08 as described, the `REJECT`
and a third install job followed, and the server came up as 1.5.4. In the second
system, the fallback came first, the install job ended `COND CODE 0000`, and the
server came up as 1.5.4. In both, the first start rebuilt the free list of each
file system (`UFSD158I`).

### Coming from 1.3.0

1.3.0 (`TUFS130`) already installs into `UFSD.*`, so there is no rename to
cross: nothing to allocate and no `STEPLIB` to re-point. What it shares with
1.2.x is the inventory wall — this release deletes `TUFS150` to `TUFS153`
only, so `TUFS130` still owns `MOD(UFSD)` and a plain install prints
`NOT SEL` and ends `RC 00` with nothing copied.

Either install 1.4.0 and 1.5.0 first and then this release (three ordinary
upgrades), or release the inventory by hand:

1. `/P UFSD`.
2. **The fallback in [uninstall.md](https://github.com/mvslovers/ufsd/blob/v1.5.4/docs/uninstall.md#the-fallback-uclin-alone)
   only**, as in the 1.2.x route above; do not run its step 2 or its step 5.
3. **Steps 3 and 5**, then `/S UFSD` and read `UFSD000I` (step 8): it must name
   the version and commit you just installed.

The hand route has not been run from 1.3.0 to this release; the `UCLIN` it
relies on has been measured on its own.

### Coming from a non-SMP install

Before 1.2.0, UFSD was installed with a plain TSO `RECEIVE` into a load
library of the site's choosing (`UFSD.V1R0M0.LINKLIB` in the 1.1.0 guide), with
no SMP involved. SMP has no record of such an install, so the check at the top of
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
to expect. Both are refused once the accept job has run. On a first install, in
the order install job, accept job, `RESTORE`, SMP answers `HMA2452 ** SYSMOD
TUFS154 SELECTED FOR RESTORE HAS BEEN ACCEPTED` (return code 12), and a `REJECT`
fails because the SYSMOD is no longer in the `SMPPTS` data set (`HMA2462`). On
the system where this was measured, the cause of the second is `PURGE=YES` in
the system entry of the `SMPPTS`; a system with `PURGE=NO` has not been
measured.

Before the accept job the install job has only applied the function. `RESTORE`
worked **on a first install** in the test. It is refused after an upgrade, with
`HMA2452 … DELETES SYSMODS` because the function deletes others, and it was
refused with the same message on a first install that had been restored once,
applied again and accepted. A `RESTORE` also takes the function out of the
`SMPPTS`, so the install job could receive it again. `REJECT` is no way back for
a function that is applied: after an upgrade it printed `HMA4081 … NOT APPLIED
OR NOT ACCEPTED` and ended RC 04, and it took the function out of the `SMPPTS`
and left the entry in the target zone as `REC APP`. The accept job then ended RC
12 (`HMA4012 … NOT FOUND ON SMPPTS LIBRARY`), and a new install job received the
function again. The way back that holds in every case is the next one.

The way back is a **dummy function**, `TUFSDEL`, that deletes every release of
UFSD up to 1.5.4 and takes the load modules out of both libraries. It carries
no elements and is not a release FMID; the same procedure frees it again. Then
a `UCLIN` job removes the entries from the two SMP zones, and you read the
`LIST` and scratch the libraries. A way with `UCLIN` alone is the fallback.

The full procedure, with the jobs to submit and the messages to check, is in
[uninstall.md](https://github.com/mvslovers/ufsd/blob/v1.5.4/docs/uninstall.md).

What SMP does **not** remove, because it never owned them: the copies you made
in step 6, and your UFS disks. Those are yours to delete.

---

## 12. Building clients

To build a client (HTTPD, FTPD, or your own program) against UFSD, unpack the
separate `ufsd-<version>-lib.tar.gz` release asset — it provides `include/` and
`lib/libufs.a` for the cc370 host build. The `libufs` C API and the assembler
linkage convention are documented in the _UFSD User's Guide_ (ML05-0001),
chapter 6, "Programming with libufs", and in the _UFSD Reference_ (ML05-0002),
chapter 5, "The Client Library libufs".

Two of the fixes in 1.5.1 are in `libufs` itself, not in the server: paths of
256 or more characters are refused, and `ufs_fread` no longer reports
end-of-file too early (see `CHANGELOG.md`). A client picks them up only when it
is rebuilt against the `libufs.a` of 1.5.1 or later; installing the server does
not change a client that is already linked. Releases 1.5.2 and 1.5.3 do not change
the library. Release 1.5.4 changes it in one function, `ufs_fopen`: a client that
is linked again with the `libufs.a` of 1.5.4 no longer loses a file when it runs
short of memory in an open for writing. A client built against the `libufs.a` of
1.5.1 needs no rebuild to work with a 1.5.4 server.

---

## Troubleshooting

| Symptom | Likely cause |
|---------|--------------|
| Allocation job fails, dataset already exists | It was already run. Do not force it — see the warning in step 4 |
| `RECV1`/`RECV2` fails, target exists | Something else allocated it. RECEIVE refuses to merge; scratch it and re-run |
| `APPLYCHK` ends non-zero, `APPLY` skipped | Read the SMP output — the check exists to stop before anything is written. A missing DD is the usual cause |
| SMP reports success, but the module is not where you expected | A ddname says nothing about the dataset behind it. Check the JCL, then look at the library itself |
| `S806` (module not found) at `/S UFSD` | `STEPLIB` in the procedure does not name the LINKLIB the APPLY wrote to |
| `/S UFSD` rejected — procedure not found | Procedure not copied into a PROCLIB in the started-task concatenation |
| `UFSD091E APF SETUP FAILED` | No RAKF (so no SVC 244) and no APF entry — see step 2 |
| `S0C4` right after `UFSD047I`, only with an APF-authorized LINKLIB | Release 1.2.0 or earlier. Upgrade, or drop the APF entry and let SVC 244 do it |
| `UFSD100W`, then `UFSD061E PARMLIB (DD:UFSDPRM) UNUSABLE -- SHUTTING DOWN` | The member cannot be opened: `D=` or `M=` is wrong, or the member is in a PARMLIB the procedure does not name. On TK5 this is usually `SYS2.PARMLIB` not existing — step 6. The text of `UFSD100W` says `USING DEFAULTS`, but there are none: the start ends with RC 8 |
| `UFSD106E` instead of `UFSD100W` | The member was found but could not be read to the end — a medium or DCB problem, not a configuration one |
| `UFSD105W PARMLIB: ROOT STATEMENT MISSING` and `UFSD061E` | The member has no `ROOT` statement |
| `UFSD120E` for the root or a mount | The data set cannot be allocated: it does not exist, or it is in use. Create it first — step 7 |
| `UFSD044E ddname: NOT A VALID UFS DISK (TYPE=xxxx)` | The data set exists, but its first block is not that of a UFS file system. It was not formatted with UFSFMT — step 7 |
| `UFSD062E` or `UFSD124E` | A check of the superblock failed. The data set was not formatted with UFSFMT, or it is damaged |
| `S106` at start on a freshly installed library | The XMIT was uploaded in text mode. Re-upload in **binary** and re-run the install job |

The meaning of every message, with the action to take, is in the _UFSD
Reference_, appendix A, "Messages". For what to do after a failure, see
step 9 and the _UFSD User's Guide_, chapter 7, "Recovery After a Failure".
