# ufsd — Virtual Filesystem Daemon for MVS 3.8j

Cross-address-space filesystem server (STC/subsystem) for MVS 3.8j.  
Derived from [ufs370](https://github.com/mvslovers/ufs370). Runs on Hercules.

Released; the version on `main` is `[project] version` in `mbt.toml`.
Phase history and plan: `internals/concept.md` (changes table, section 14).

## Architecture in 30 Seconds

UFSD is an MVS Started Task (STC) that owns all BDAM disk I/O. Clients
(HTTPD, FTPD, batch, TSO) call it through **one SVC**, 238 unless the
configuration says otherwise (`SVC NUMBER()`), which UFSD installs at start and
gives back at stop, in its ESTAE and at the reclaim of an orphan. The routine
(`asm/ufsdsvc.asm`, module UFSDSVC, 1.8 KB in CSA) runs in the caller's address
space, copies the parameter list and the transfer buffer in and out in the
**caller's** storage key, and never touches caller storage in key 0. It also
tells UFSD who the caller is: authorized or not, and for a caller that is not,
the user id of its ACEE (never the ACEE of an authorized caller: `ASXBSENV` is
swapped by its threads). An
unauthorized program can use it. Requests flow through a lock-free CSA queue
(CS instruction); the request and buffer free pools are CDS-protected (head +
tag, ABA-safe). Cross-AS POST uses `__xmpost` (CVT0PT01), not SVC 2. The
caller's ECB is in its request block in CSA (the routine WAITs on it in
supervisor state). The SSI of 1.x is gone; the SSCT `UFS2` is only a
directory (the client finds the anchor and the SVC number by it), with no SSVT.
Read `internals/svc-transport.md` before you touch any of this.

UFSD reimplements disk I/O directly (not linking ufs370 library) because
`__wsaget()` and DCB management in ufs370 are address-space-local.

## Read when relevant

| Before you … | read |
|---|---|
| answer an architecture question, change a control block or the design | `internals/concept.md` |
| touch the SVC routine, the SVC slot, the stop or the ESTAE | `internals/svc-transport.md` |
| touch cross-AS POST/WAIT/ECB code | `internals/cross-as-reference.md` (1.x history), `internals/svc-transport.md` |
| cut a release, touch `[smp]`, pick an FMID | `internals/releasing.md`, then `~/repos/mvs/.workspace/context/smp.md` |
| change the upgrade or removal path | `docs/installation.md` section 10, `docs/uninstall.md` |

## Critical MVS 3.8j Constraints

These are hard-won from implementation. Violating them causes abends:

1. **Cross-AS POST:** Use `__xmpost(ascb, ecb_ptr, code)` from supervisor state.
   `ecb_post` (SVC 2) → S102 cross-AS. `POST` from supervisor → S202.
2. **Client ECB:** the routine WAITs in supervisor state on the ECB inside the
   request block (`UFSREQ.ecb`, CSA, key 0): that is legal there. A WAIT from
   problem state on a key-0 ECB is X'201', so the WAIT stays in the routine,
   and an ECB the caller names is never waited on (it would be a key-0 store
   at an address the caller picks).
3. **SVC routine entry:** `asm/ufsdsvc.asm` is assembler on purpose: type 3,
   R1 = the caller's parameter list (UFSCALL), supervisor state, key 0, in the
   caller's task. No C runtime, no writable static; its one word of data is the
   anchor address at entry + 4. Any change to UFSD_ANCHOR, UFSREQ, UFSBUF or
   UFSCALL needs the EQUs of the assembler and the asserts of `src/ufsd#svc.c`
   moved with it (`tools/check-svc-mirror.py` checks them).
4. **ESTAE is mandatory.** Without it, abend leaves SSCT registered → blocks restart until IPL.
5. **CSA writes from dispatch functions:** Never. All CSA writes go through
   `ufsd_dispatch`'s key-0 window. Dispatch functions write to stack-local `resp_data[]`.
   The routine WAITs on `UFSREQ.ecb` in CSA, never on an ECB the caller named.
6. **4K buffer pattern:** `do_fread`/`do_fwrite` use heap staging buffers.
   `ufsd_dispatch` copies to/from CSA UFSBUF in key-0. The staging pointer is
   passed via `resp_data[4..7]`.
7. **No writable statics in an AC(1) module.** UFSD and UFSDCLNP are
   link-edited AC(1); from an APF-authorized library program fetch takes the
   job pack area in subpool 252 **key 0**, while the STC runs key 8 — a store
   into a C static or non-const global then abends S0C4 (#64). SVC 244 only
   sets `JSCBAUTH` afterwards and changes nothing about the storage key. Put
   the value in `UFSD_STC` (a `main()` local, key 8, reachable through
   `anchor->server_stc`), on the heap, or in CSA behind the key-0 window.
   `tools/check-module-data.py` enforces this and runs in CI.
8. **Give the SVC slot back first.** A slot nobody gave back is unavailable to
   every program until the next IPL. `ufsd_svc_close()` (ESTAE) and
   `ufsd_svc_restore()` take no lock, issue no message and do no wait; keep it
   so. The order matters and was measured: ACTIVE off, then the slot back, then
   wake the parked callers (`internals/svc-transport.md`).

## Build

mbt 3, driven by `mbt.toml`; the whole build runs on the host with cc370:
```
mbt build --all     # load modules + libufs.a
mbt test            # host tests (TSTUFSAV, TSTUFSG, TSTUFSMP)
mbt package         # dist/: load + lib archives, SMP install package
mbt deploy          # -> UFSD.DEV.LINKLIB (touches MVS)
```
MVS acceptance, in a throwaway container only: `test/stc/f2root.sh` puts its UFS
disks on format 2 (the images carry format 1, which the server no longer mounts),
`test/stc/accept.sh` runs everything from a clean container (`internals/development.md`).
`python3 tools/check-module-data.py` checks constraint 7 against `mbt.toml`.
`python3 tools/check-wtof-formats.py` checks that no `wtof()` format uses a
conversion libc370 does not do there (floating point, `%ll`, `%j`, `%L`, `%n`).
`python3 tools/check-storage-layer.py` checks that the request files reach the
disk only through `include/ufsdfs.h`.
`python3 tools/check-guide-fmids.py` checks that the removal jobs and the APPLY
report in the guides name every FMID of `[smp] delete`.
`python3 tools/check-book-codes.py` checks that the books give each return code
the number of `include/ufsdrc.h`.
`python3 tools/check-svc-mirror.py` checks the EQUs of the SVC routine against
the C structures it reads, and that the routine has nothing to relocate (the
host test TSTUFSOB checks that in the object, so `mbt test` needs `mbt build
--all` first).

**libufs host tests:** `client/libufs.c` builds on the host unchanged; the test
supplies its own `libufs_transport()` (find UFSD, issue the SVC: the only MVS
step) and scripts the answers. To
add a case, extend `test/host/tstlibuf.c` (helpers `s_transport`, `s_refused`,
`s_rc`, `s_resp`, ...); the libc370/IBM headers it needs are type-only stand-ins
in `test/host/include/`.

## Module Map

| Module | File | Purpose |
|--------|------|---------|
| UFSD | `src/ufsd.c` | STC main + main loop + ESTAE |
| UFSD#CMD | `src/ufsd#cmd.c` | MODIFY command parser |
| UFSD#CFG | `src/ufsd#cfg.c` | PARMLIB configuration parser |
| UFSD#CFI | `src/ufsd#cfi.c` | Line source of the parser: `DD:UFSDPRM` with BSAM, lines as `fgets()` gave them (host-tested, TSTUFSCI) |
| UFSD#CSA | `src/ufsd#csa.c` | CSA pools (request + trace) |
| UFSD#BUF | `src/ufsd#buf.c` | CSA buffer pool alloc/free |
| UFSD#POL | `src/ufsd#pol.c` | CDS pool pop/push on head + tag (portable, host-tested) |
| UFSD#CDS | `src/ufsd#cds.c` | The CDS instruction under the pool core |
| UFSD#SCT | `src/ufsd#sct.c` | SSCT registration (a directory, no SSVT) |
| UFSDSVC | `asm/ufsdsvc.asm` | The SVC routine, loaded into CSA (assembler) |
| UFSD#SVC | `src/ufsd#svc.c` | Load the routine, take the SVC slot; asserts the layouts the assembler reads |
| UFSD#SVR | `src/ufsd#svr.c` | Give the slot back, wake the parked callers (stop, ESTAE, reclaim; host-tested, TSTUFSVR) |
| UFSD#CAL | `src/ufsd#cal.c` | Is a caller's address space still there (CVT, ASVT) |
| UFSD#RQ | `src/ufsd#rq.c`, `src/ufsd#rqc.c` | Request queue: CS push / server take (portable, host-tested; `rqc` is the CS) |
| UFSD#QUE | `src/ufsd#que.c` | Dequeue + dispatch |
| UFSD#SES | `src/ufsd#ses.c` | Session management |
| UFSD#IDS | `src/ufsd#ids.c` | The identity of a session: from the ACEE user id the SVC routine stamped, mapped through the table; `SETUSER` (authorized callers only) |
| UFSD#IDN | `src/ufsd#idn.c` | `/etc/passwd` and `/etc/group` into one table (portable, host-tested, `TSTUFSID`); `include/ufsdidn.h` |
| UFSD#IDR | `src/ufsd#idr.c` | The byte source of UFSD#IDN: the two paths resolved as a client would (a mount at `/etc` counts) |
| UFSD#OWN | `src/ufsd#own.c` | Is the owner of a session still there: ASCB, CSCB of the job, JES job id (portable, host-tested, TSTUFSOW); `include/ufsdown.h` |
| UFSD#INI | `src/ufsd#ini.c` | Disk init (TIOT, BDAM) |
| UFSD#BLK | `src/ufsd#blk.c` | BDAM block I/O |
| UFSD#BBF | `src/ufsd#bbf.c` | Block buffer for partial-block updates (format 2; portable, host-tested, TSTUFSBC); `include/ufsdbc.h` |
| UFSD#CGC | `src/ufsd#cgc.c` | Cylinder group cache of all format 2 mounts and the one indirect block buffer (portable, host-tested, TSTUFSCG); `include/ufsdcg.h`, start parameter `CGBUF(n)` |
| UFSD#BMP | `src/ufsd#bmp.c` | The walk state of a block map (init, reset, end); the map itself is format 2's (`ufsd#u1w.c`) |
| UFSD#DIR | `src/ufsd#dir.c` | Path lookup over `ufsd_fs_dir_lookup` |
| UFSD#FIL | `src/ufsd#fil.c` | File dispatch |
| UFSD#GFT | `src/ufsd#gft.c` | Global file table |
| UFSD#NAM | `src/ufsd#nam.c` | RENAME, LINK, UTIME, STATFS; the open count that keeps an unlinked file until its last close (host-tested, TSTUFSNM) |
| UFSD#TRC | `src/ufsd#trc.c` | Trace ring buffer |
| UFSD#RCL | `src/ufsd#rcl.c` | Orphan reclaim + liveness guard (startup + UFSDCLNP) |
| UFSD#ASV | `src/ufsd#asv.c` | ASVT membership scan (portable, host-tested) |
| UFSD#MNT | `src/ufsd#mnt.c` | Mount point table (portable, host-tested) |
| UFSD#UMN | `src/ufsd#umn.c` | A disk leaves the table of disks at UNMOUNT: open files, locks and current directories move with it or lose it (portable, host-tested, TSTUFSNM) |
| UFSD#FS | `src/ufsd#fs.c` | Storage layer (`include/ufsdfs.h`): format detection (a format 1 disk is told apart only to be refused, `UFSD041E`), the empty-directory test and the file write; everything else in `ufsdfs.h` is a forward to format 2 |
| UFSDCLNP | `src/ufsdclnp.c` | Emergency cleanup utility (batch, AC(1)) |
| UFSFMT | `src/ufsfmt.c`, `src/ufsfmtg.c`, `src/ufsfmtf.c` | Disk format utility (batch); `ufsfmtg.c` is the portable geometry of format 1, `ufsfmtf.c` writes format 2. Still writes format 1 on `FORMAT 1`, as the input of the conversion; the server does not mount it |
| UFSMIGR | `src/ufsmigr.c`, `src/ufsmgrs.c`, `src/ufsmgri.c`, `src/ufsmgrc.c` | Converts a disk of format 1 to format 2 (batch, no server). `ufsmgrs.c` reads format 1 (read only, no storage layer of the server), `ufsmgri.c` maps owner and group names to uid and gid (`/etc/passwd` and `/etc/group`, the rules of `ufsd-utils convert`), `ufsmgrc.c` plans (writes nothing) and copies through `ufsd_fs_*`, `ufsmigr.c` is the job step. The load module links the format 2 modules of the server (`ufsd#u1*`, `#bbf`, `#cgc`, `#fs`, `#bmp`, `#blk`); `include/ufsmigr.h`. Host test `TSTUFSMG`, on MVS `test/stc/migrate.sh` |

Client: `client/libufs.c` (stub library — includes ufs_stat), `client/libufstst.c` (integration test)

## Coding Rules

- Comments and documentation in English
- Module names: 8-char MVS member convention (`ufsd#xxx.c`)
- Eye catchers on every control block (8 bytes)
- All CSA structures: GETMAIN SP=241, key-0
- Every request validated before dispatch (eye catcher + func + session)
- WTO messages: `UFSDnnnX` format (nnn=number, X=severity I/W/E)
- Requests, mount and operator commands reach the disk only through
  `ufsd_fs_*` (`include/ufsdfs.h`), never `ufsd_ino_*`, `ufsd_sb_*`,
  `ufsd_blk_*`, `ufsd_bmap_*`, `ufsd_dir_*` or a directory block; CI checks it
- Dispatch functions (ufsd#fil.c) NEVER write CSA directly — use resp_data[]
- 4K data transfers use staging buffers (heap) — ufsd_dispatch copies to/from CSA
- UFSFILE in libufs: ~8K per handle (4K rbuf + 4K wbuf) — document if this grows
- No mutable `static`/global at any scope in an AC(1) module — see constraint 7

## SMP4 FMID

`[smp] prefix = "TUFS"`; mbt derives the FMID and its `DELETE` from the
version (1.5.0 -> `TUFS150`, deleting `TUFS140`). A patch release, and the
minor after one, need explicit `fmid`/`delete`. 2.1.0 (`TUFS210`) sets
`delete = ["TUFS200", "TUFS2R2", "TUFS2R1", "TUFS154", "TUFS153", "TUFS152", "TUFS151", "TUFS150"]`:
2.0.0 (ufsd#641), every 1.5.x (board, 2026-12-23: SMP deletes only what the list names,
so the upgrade is direct from any 1.5.x) and `TUFS2R1` and `TUFS2R2`, the FMIDs of the
published candidates 2.0.0-rc1 and 2.0.0-rc2, which are spent (ufsd#418, ufsd#618).
Read `internals/releasing.md`
before any release.
