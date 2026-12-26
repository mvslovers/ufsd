# Proposal S4: take the stdio block out of UFSD (#331)

Status: **proposal, nothing is built.** The code that produced the numbers below
was a throwaway change in a local worktree; none of it is in this PR. The
proposal is for the maintainer to read before any work starts.

**Built in #339**, with four differences to what follows: a record longer than
511 characters is not cut but read in pieces, as `fgets()` did (a comment that
ends past column 511 would otherwise hide every statement after it); the loader
refuses a task without a `STEPLIB`, because `LOAD` with no DCB would search the
link list; the build check reads the RLD records of the object as well,
because `ld370 --xref` lists external address constants only; and a
concatenated `UFSDPRM` does not work as before but better: the stdio reader
stopped at the end of the first data set, the BSAM reader reads them all.

## 1. What hangs on what

The UFSD load module is 242,224 bytes on `main` (ce9f17f); 93,372 of them are
libc370. About 42 KB of that is one block: `fopen()` with the stdio layer, the
dynamic allocation text-unit builders, the environment (`getenv`, `setenv`) and
`strtol`. UFSD does not use any of it for its own purposes. `ld370 --map --xref`
names exactly **two** callers of `fopen`:

| Caller | Why |
|---|---|
| `ufsd#cfg.o` | `ufsd_cfg_read()` reads `DD:UFSDPRM` with `fopen`/`fgets`/`ferror`/`fclose` |
| libc370 `@@loadhi.o` | `__loadhi()` reads the load module `UFSDSVC` from STEPLIB with `fopen` to get its relocation records, after copying the module into CSA |

Both have to go: while one of them stays, the whole block stays.

## 2. The saving, measured on a placeholder

Method as in `tools/mem-budget.py`: the length of the UFSD load module from
`ld370 --map`, `main` ce9f17f, cc370 1.6.3, the libc370 of the build host's
sysroot (2.29.2; the project pins 2.24.1, the build does not use the pin).

| Build | UFSD | Change | Note |
|---|---:|---:|---|
| `main` | 242,224 | | libc370 93,372, own objects 148,444 |
| **placeholder**: a file that defines `fopen`, `fgets`, `fclose`, `__loadhi` as empty functions (328 bytes) | **200,544** | **-41,680** | links, does not run; libc370 -41,898 |
| placeholder for `__loadhi` only | 239,392 | -2,832 | `cfg` still calls `fopen`: the block stays |
| the replacement of section 3, written and linked | 204,360 | -37,864 | libc370 54,360 (-39,012), own objects +1,240 |

The last row is the number to plan with. The replacement costs about 3,800
bytes more than the placeholder: the reader and loader themselves (`ufsd#cfg.o`
+1,144, `ufsd#svc.o` +96) and the library routines they call that stdio no
longer supplies (`osbdcb`, `osbopen`, `osbclose`, `osread`, `@@osfill`, `__load`,
`__bldl`, `__delete`, `__steplb`: 2,886 bytes together). `UFSDCLNP`, `UFSDSVC`,
`UFSFMT`, `UFSFSCK` and libufs do not change; `tools/mem-budget.py --check`
passes on that build.

For scale: the code limit of UFSD is 233,472. Measured, S4 leaves 29,112 bytes
under it.

## 3. What would be built

### 3.1 The parmlib reader

`ufsd_cfg_read()` is two things: a parser (statements, keywords, messages) and a
line source (`fgets`). Only the second changes.

- The parser takes a function that returns the next record as a NUL-terminated
  line. Its logic, every message (`UFSD100W` to `UFSD107E`, `UFSD162W`,
  `UFSD164W`, `UFSD172E`, `UFSD174E`) and the rule "a parmlib read in part is not
  a parmlib" stay as they are.
- The line source is BSAM through the public `<mvs/osio.h>` of libc370, which
  UFSFMT and the BDAM code already use: `osbdcb("UFSDPRM")`, `osbopen(..,
  "read")`, `osread()` + `oscheck()` per block, `osbclose()`. `oscheck()` gives
  `OSIO_EOD` at the end of data (normal) and `OSIO_IOERR` on an I/O error (the
  start is refused with `UFSD106E`, as now).
- Record formats: `F`/`FB` (cut the block into `LRECL` pieces), `V`/`VB` (block
  descriptor word, record descriptor words, both checked against the block
  length), `U` (the block is one record). The buffer is filled with blanks before
  each read, so a short last block ends in blank records, which the parser skips
  anyway. A record longer than 511 characters is cut to 511; the Reference
  (chapter 2) says a record is up to 511 characters, so this is outside what is
  documented. What stdio does with a longer record has not been checked.
- Concatenated data sets work as before: the system does the concatenation.

New file `src/ufsd#cfi.c` (the line source, BSAM); `ufsd#cfg.c` keeps the parser.
The block-to-record logic is separate from `osread()` so that the host test can
drive it.

### 3.2 The SVC routine

`ufsd_svc_load()` calls `__loadhi("UFSDSVC", ...)`, which does `LOAD` from STEPLIB
into private storage, `GETMAIN` in subpool 241 (CSA), a copy, and a relocation of
the address constants by the records of the load module on disk (the `fopen`).
UFSDSVC has nothing to relocate, so the replacement is the first half only:

```
low = __load(__steplb(), "UFSDSVC", &size, NULL);   /* STEPLIB only, as now */
lpa = getmain(size, 241);                           /* CSA, key 0, as now   */
memcpy(lpa, low, size);  epa = lpa;
__delete("UFSDSVC");
```

Why no relocation is needed, and what makes sure it stays so:

- `asm/ufsdsvc.asm` has one data constant, `SVCANCH DC A(0)`, which UFSD stores
  into after the copy. Every `=A(...)` literal names an `EQU` (`DATAMAX`, `BUFMAX`,
  `PIECE`, `ANCV`, `FFREAD`, `FFWRITE`, `SDONE`): absolute values. The base
  register is the entry point the SVC first-level handler passes in, and branches
  are relative. `ld370 --xref` lists no address constant for the module.
- The entry point is offset 0 (`ENTRY UFSDSVC 000000` in the map), so the entry
  address of the copy is its start. The module length, 0x620 bytes, is a multiple
  of 8, the unit `LOAD` reports.
- A **build-time check** keeps it so (about 20 lines in
  `tools/check-svc-mirror.py`, which already guards the same file): it fails when
  `ufsdsvc.asm` defines an address constant other than `SVCANCH`, a `V(` or `Y(`,
  or an `A(` literal whose operand is not an `EQU` of the file, and when the map
  shows the entry point away from 0. The routine is hand-written assembler that
  CLAUDE.md already holds to "no C runtime, no writable static, one word of data".

What does not change: the module is looked for in STEPLIB only (a copy in the link
list is not used), it is loaded in key 0 inside the same `__super()` window, the
anchor fields `svc_lpa`/`svc_epa`/`svc_size` are the same, `ufsd_svc_unload()` is
untouched, and a failure ends the start with `UFSD027E` and the normal stop.

## 4. What it costs and what it risks

**Effort**: about two days for one person. Reader and loader 0.5 day, the host
tests 0.5 day, the container tests 0.5 day, the check, `mem-budget.py` rows and
the books (one sentence in the Reference about record formats) 0.5 day.

**Risk**: medium. The two places are the first thing the server does, so a mistake
shows at once and not as a rare failure, and neither writes a disk. What is at
stake:

| Risk | What stops it |
|---|---|
| a parmlib format that stdio read and the reader does not | F, FB, V, VB, U are handled and tested (section 5); a DCB that names no record format is read as U |
| a short or damaged block read as data | a read error ends the start (`UFSD106E`); a damaged V block is an error, not a short read |
| an address constant added to UFSDSVC later and not relocated: S0C4 in key 0 in a caller's address space | the check of section 3.2 fails the build; and every STC test calls through the copy |
| the copy is taken from somewhere other than STEPLIB | the same `__load(__steplb(), ...)`; a test with the module only in the link list |
| libc370 interface | only public, documented calls (`osio.h`, `link.h`, `apf.h`); `OSIO_EOD`/`OSIO_IOERR` need libc370 2.24.0, the pin is 2.24.1 |

**No check that protects data is removed or weakened.** The STEPLIB-only load, the
free-slot test of the SVC table, the authorization of the module (AC(1), APF
STEPLIB), every parser rule and every refusal stay; the mount-time checks of the
file systems are not touched. A side effect that helps: the comment in `mbt.toml`
about libc370 2.15.0 to 2.24.0 and a key-8 `fopen` before the key-0 window (S0C4
at start) stops mattering, because UFSD no longer creates stdio structures.

## 5. The test that would prove it

**Host** (`mbt test`):

- `test/host/tstufscf.c` keeps every assertion; it feeds the parser through a line
  source from memory, which replaces the `fopen` redirect it has today.
- a new test of the block-to-record logic: F/FB with a short last block, V/VB
  with several records per block, U, an empty data set, a V block whose length
  word lies, a record of 600 characters (cut to 511).
- `tools/check-svc-mirror.py` with a good and a bad `ufsdsvc.asm`.

**MVS**, in a throwaway MVS/CE container:

- `test/stc/svcslot.sh` unchanged (start, take the slot, stop, cancel, abend,
  orphan reclaim, callers through the copy in CSA) and `test/stc/mount64.sh`
  (a parmlib of 64 statements, every mount used).
- a new `test/stc/parmlib.sh`: the same member read from a data set that is FB 80,
  F 80, VB 255, V 255 and U; each start must say `UFSD040I` with the number of
  mounts and `UFSD104W` for one deliberately unknown statement. Also an empty
  member (`UFSD105W`), and `UFSDSVC` missing from STEPLIB (`UFSD027E`, a clean
  stop, CSA freed).
- `UFSDSVC` present only in the link list: the start must still be refused.

**Size**: `tools/mem-budget.py --check` quoted in the PR; the new row
`code.UFSD` at most 206,000 (the measured 204,360 plus about 1,600 of room for
what a changed parser may add).

### What has been run already

On the throwaway change that produced the 204,360: `svcslot.sh` passed in full,
and a start from each of the five record formats above in a container, each with
the unknown statement reported and `UFSD040I 2 FILESYSTEM(S) MOUNTED`; with
`UFSDSVC` renamed out of the library, the start ended with `UFSD027E ... RC=4`,
`UFSD095I`, `UFSD096I`, `UFSD099I` and no abend. **Not run:** a real I/O error in
the parmlib (none can be provoked in a container), the full host test set, TK5,
`mount64.sh`, and the module in the link list only.

## 6. Alternatives

- **libc370 makes `__loadhi()` read its relocation records without stdio** (BSAM
  through `osbdcb`/`__aread`), and UFSD changes only the parmlib reader. The
  saving is the same minus about 2,000 bytes for the library's relocator; the
  relocation stays correct if UFSDSVC ever gets an address constant, so the check
  of 3.2 is not needed. It costs a libc370 release and a new pin before UFSD can
  use it, and it benefits other users of `__loadhi()`. Nothing in UFSD blocks
  it; it can still be done later, independently of this proposal.
- **UFSDSVC linked into UFSD** and copied from its own storage: no `LOAD` at all,
  and no stale-module problem. It changes the load module list, the install job
  and the package, which is too much for a size measure.
- **Only the parmlib reader replaced**: saves nothing worth the name (the block
  stays through `@@loadhi`, see the row "`__loadhi` only" above, from the other
  side).

## 7. Order

After S1 to S3 and C2 are merged, so that the numbers of each PR are measured on
the previous one and the PRs stay small. Nothing here is needed for the 2.0.0
limit; it is the next lever if the rest of step C is larger than planned, and a
saving of 37,864 bytes on its own.
