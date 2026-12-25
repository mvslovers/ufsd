# The SVC transport (UFSD 2.0, plan-2.0 step C1, #287)

How a client reaches UFSD since 2.0.0, and what the stop, the abend and the
reclaim of an orphan do about it. The reasons (why the SSI went) are in
`plan-2.0.md`, C.1 and C.2. This file is the reference for the transport as it
is built. The old one (IEFSSREQ, `UFSDSSIR`, subsystem `UFS1`) is described in
`cross-as-reference.md` and `concept.md` section 4, which say so at their top.

Memory is the first requirement of the project; the numbers are at the end.

## 1. The pieces

| Piece | Where | What |
|---|---|---|
| `UFSDSVC` | `asm/ufsdsvc.asm` | The SVC routine, assembler, type 3, loaded into CSA (`__loadhi`, subpool 241, key 0). 1,776 bytes (1,568 before the identity, #288). No C runtime, no writable data: its one word of data is the anchor address at entry + 4, which UFSD stores after the load |
| the slot | `ufsd#svc.c` | SVC 238 (`SVC NUMBER()` in `UFSDPRM`, 200 to 255). Taken last at the start, once the server is ready; checked, saved and written back |
| `UFSD#SVR` | `ufsd#svr.c` | Give the slot back and wake the callers parked in the routine. Host-tested (`TSTUFSVR`). Linked into UFSDCLNP as well |
| the SSCT `UFS2` | `ufsd#sct.c` | A directory and nothing else: no SSVT, so nothing is routed through it. A client finds the anchor and with it the SVC number by the name; the next start finds an orphan by it |
| `libufs` | `client/libufs.c` | `libufs_transport()`: `ssct_find`, check the anchor, issue the SVC |
| `UFSCALL` | `include/ufsd.h` | The parameter list (was `UFSSSOB`): eye `UFSC`, func, token, rc, errno, data_len, data[256], buf_ptr, buf_len. 288 bytes |

The name of the subsystem changed from `UFS1` to `UFS2`. A program linked with
the libufs of 1.x asks IEFSSREQ for `UFS1`, finds nothing, and `ufsnew()`
returns NULL: it fails cleanly at its first call. The new libufs against a UFSD
of 1.x finds no `UFS2` and fails the same way. The name must still not match
the procedure name (`UFSD`, #55) nor the eye catcher of the parameter list.

`UFSREQ` gained two words: `ecb` (what the caller waits on, in CSA) and `state`
(who owns the block while its caller is parked), and with the identity (#288)
`client_user` (the user id of the caller's ACEE, 8 bytes) and `client_flags`
(`UFSREQ_CF_AUTH`, the caller is authorized): 336 bytes. `UFSD_ANCHOR` is version 3: the
SVC fields at the end (`svc_no`, `svc_taken`, `svc_epa`, `svc_slot`,
`svc_saved[2]`); the words of the SSVT and of the router module stay where they
were and are unused or renamed.

The assembler reads `UFSD_ANCHOR`, `UFSREQ`, `UFSBUF` and `UFSCALL` by offset.
Every offset is asserted at compile time in `ufsd#svc.c` (cc370 lays the
structures out), and `tools/check-svc-mirror.py` compares the same numbers with
the EQUs of the assembler source (CI, job `module-data`). Change a structure and
both move, or the build or the check says no.

## 2. What the routine does

Entered by the SVC first-level handler: R1 = the parameter list, R6 = entry
point, R7 = the caller's ASCB, R14 = the return. Supervisor state, PSW key 0, in
the caller's address space and task.

**Before it takes anything:**

1. `TPROT` the parameter list for a **store** in the caller's key
   (`TCBPKF`). A range is checked block by block (2K, which is what the storage
   keys cover here; 4K elsewhere), so a 4096-byte buffer is up to three probes.
   A range that reaches 16 MB or wraps is refused as invalid, without a probe.
2. `MVCK` the four things it decides on into its own SVRB extended save area
   (`RBEXSAVE`): eye catcher, func, data_len, buf_ptr and buf_len. This is the
   one reading of each that the routine trusts: the caller can change the list
   afterwards, not these copies.
3. data_len at most 256, buf_len at most 4096, **unsigned** (a length of
   0xFFFFFFFF is refused, not taken as -1).
4. `buf_ptr` means something for FREAD (a store target: `TPROT` for a store) and
   FWRITE (a source: `TPROT` for a fetch) only; for any other function it is
   dropped. A source needs a fetch, not a store, because a program may pass a
   constant from its own module.
5. A range the caller's key refuses is **touched in the caller's key**
   (`SPKA`, then `OI 0(R1),0` for a store and `CLI` for a fetch, at the first
   byte of every block). The protection exception is the `0C4` in the caller's
   own task, raised at an instruction of the routine that holds nothing: no
   request block, no in-flight count. A range that passes the touch without a
   fault was only not in real storage (`TPROT` gives condition code 3,
   "translation not available", for a page that is not there, and a buffer
   nobody has referenced yet is such a page): the touch made it present and it
   is asked again. A range that reaches 16 MB or has a bit above bit 24 is
   refused with `UFSD_RC_INVALID` and no fault.
6. **Who is calling** (#288, plan-2.0 C.3), still before anything is claimed.
   *Authorized* is: the SVC was issued in supervisor state, or with a PSW key 0
   to 7 (both from `RBOPSW` of the RB that issued the SVC, found by
   `RBLINK` of our SVRB: the `RBOPSW` of the SVRB itself is the entry PSW of the
   routine, `07 0C 00 00 ...` here, and says nothing about the caller), or the
   job step is APF authorized (`JSCBAUTH` of the JSCB of the task, or of the
   active JSCB). A caller that is not authorized is looked up: the ASXB of its
   ASCB, `ASXBSENV`, the eye catcher `ACEE`, the length byte (1 to 8) and the
   user id; any link that is not what it should be leaves no user id. The
   pointers are system control blocks of the caller's own address space, which a
   program that is not authorized cannot change, so the reads are made before the
   claim and a fault in them would be a `0C4` of the caller's own task with
   nothing held. An authorized caller's ACEE is **not** read: `ASXBSENV` is one
   slot of the address space that every thread of an authorized server may swap,
   and the pointer can be freed under the routine (ufsd#10, an `S0C4` in the
   router of 1.x); the server takes the identity of such a caller from
   `SETUSER`. The user id and the flag go into the request block after the claim
   (`client_user`, `client_flags`), in key 0; the caller supplies neither, and
   the routine sets both on every call. MVS 3.8j has no `TCBSENV`: its TCB ends
   at X'128', so the task has no ACEE of its own to look at first.

**Then:** count itself in (`inflight`, CS), check `ACTIVE`, pop a request block
(CDS on head and tag, as the C code does), and copy token and the data bytes
with `MVCK` in the caller's key. A session open also takes the caller's JES job
id (`TCB`, `JSCB` or its active `JSCB`, `SSIB`; every pointer checked, zeros when
a link is missing) into the block, which `SESSIONS PRUNE` needs to tell a job
that ended from the next job in the same initiator (#228, formerly done by the
SSI router). For FWRITE with a buffer: pop a pool buffer and
copy the caller's buffer into it, in pieces of at most 255 bytes (`MVCK`'s
limit). No pool buffer: the block goes on without one, the server answers
INVALID with a count of 0, and libufs sends the chunk inline (as it did).

**Queue and wait.** `state` = PARKED, ECB = 0, then one CS pushes the block on
`req_head`. Only a push that found the queue empty posts the server (cross-AS
branch POST, `CVT0PT01`, registers saved in the SVRB extended save area). Then
`WAIT` in supervisor state on the ECB **inside the block**: legal on a key-0 ECB
in supervisor state, and never on an address the caller named, which would be a
key-0 store at a place the caller picks. A wake-up whose own ECB is not posted
is a stale POST naming a purged SVRB of an earlier caller (the finding of the
oftpd transport, #36): the wait bit is taken back by CS and the WAIT repeated.

**Answer.** FREAD data first (bytes read, cut to the caller's buf_len, from the
pool buffer to `buf_ptr`), then rc, errno, data_len and data into the parameter
list; every store under `SPKA` with the caller's key. The block and the buffer
go back to their pools, `inflight` goes down last. R15 is 0, R0 and R1 are 0.

**R15 other than 0:** `UFSD_RC_CORRUPT` (no server, or going away),
`UFSD_RC_NOREQ` (no free block), `UFSD_RC_INVALID` (eye, length, range). The
parameter list is untouched. libufs turns it into the rc of the call, with no
data, so every caller sees a refusal where it already looks.

**What the server does with the block.** `ufsd_dispatch` ends with
`ufsd_complete`: a CS from PARKED to DONE, then the POST of the caller's ECB.
The stop and the ESTAE move what is still PARKED to STOP with the same kind of
CS (`ufsd_svc_wake`, a walk over the 32 blocks of the pool by state) and post
that. Whoever loses the CS does not post. A caller whose address space is gone
(`ufsd_client_alive`: the ASCB is not in the ASVT) is not posted, and the
server gives the block back itself.

## 3. Start, stop, abend, orphan

**Start.** Reclaim of a predecessor (finds the SSCT `UFS2`), anchor, pools,
SSCT, `UFSDSVC` loaded (anchor address patched in), sessions, global file table,
disks, **then the slot**. A slot that does not hold the invalid-SVC entry point
the most of 200-255 share (not zero: 00CCC8 on MVS/CE, 017068 on TK5) and asks
for no lock is refused: `UFSD168E`, and the start ends. The old eight bytes are
saved in the anchor before anything is written, and `svc_taken` is set before
the write (an abend between them costs nothing; one between the write and the
flag would cost an IPL). Only byte +4 is written, type 3 with APF off, because
an unauthorized caller has to reach the routine. `UFSD167I` says what was found.

**Clean stop (`/P UFSD`).** `ACTIVE` off and the parked callers told (`UFSD171I`
says how many), disks closed, then a **drain** that tells the callers who parked
in the meantime at every poll (a caller that passed the `ACTIVE` test just
before it was cleared parks a moment later; a single wake would miss it), then
the slot back, **read back** and compared with the saved bytes (`UFSD169I`), then
the SSCT, the module, the tables, the pools and the anchor are freed. A drain
that times out gives the slot back all the same (a slot nobody gave back costs
an IPL) and retains the CSA (`UFSD098W`).

**Abend and cancel (the ESTAE).** One key-0 window, before the first WTO:
`ACTIVE` off, **then** the slot back, then the parked callers told
(`ufsd_svc_close`). It takes no lock, issues no message and does no wait. The
last WTO of the abend path (`UFSD097W`) says whether the slot was given back; the
CSA is retained and the next start reclaims it (`UFSD004I`).

*The order is measured.* The first version gave the slot back before it cleared
`ACTIVE`. A loop of callers that does not look at the anchor then met the
invalid-SVC routine of the system (abend `FEE` on MVS/CE, PSW inside `00CCC8`)
in its own task, at the first call after the restore, instead of `R15 = 8` from
the routine. With `ACTIVE` off first, a caller that gets in between is turned
away by the routine, and one that is not there yet finds the anchor not active.

**Reclaim of an orphan (next start, UFSDCLNP).** The anchor found by the SSCT is
reclaimed as before (liveness by the server's ASCB in the ASVT, #49, #53), in
this order: `ACTIVE` off, parked callers told, drain (telling again at every
poll), **the slot back if the dead server still held it** (`UFSD144I`; only an
entry that still names the routine of that anchor is written), SSCT, module,
pools, anchor. The slot is held after an ESTAE that did not run (no SDWA under
RTM, a server killed before it was set); `FORCE` is not available on this
system, so the test makes that state by hand.

**The window every dynamic SVC has.** libufs looks at the anchor before it issues
the SVC. A caller the dispatcher holds back between that look and its `SVC`
instruction while UFSD gives the slot back meets the invalid-SVC routine of the
system in its own task (abend `FEE` on MVS/CE, `S0D3` elsewhere). The clean stop
leaves a drain and a 0.2 s settle between clearing `ACTIVE` and giving the slot
back; the ESTAE has no time to give. Nothing in the design can close this
window; the test says when a hammer was caught in it (CC 4) instead of calling it
a failure of the routine.

## 4. What the test measures

Container, MVS/CE, UFSD 2.0.0-dev, unauthorized callers (batch and TSO).

| Check | Test | Result |
|---|---|---|
| An unauthorized program (not `AC(1)`, not APF) opens a session, makes directories, writes and reads files, including the 4K path, and closes | `LIBUFTST` (it refuses to run authorized) | CC 0 in batch and in TSO; the same test against the 1.x server: CC 8, `ufsnew()` NULL |
| The slot is where the anchor says, type 3 (`C0`), no lock; the routine is under 4 KB | `TSTUFSSV` | 1,592 bytes |
| An answer for PING, SESS_OPEN, SESS_CLOSE | `TSTUFSSV` | R15 0, rc 0 |
| Eye catcher, `data_len` 257 and 0xFFFFFFFF, `buf_len` 4097 and 0xFFFFFFFF are refused before anything moves | `TSTUFSSV` | R15 = `UFSD_RC_INVALID`, the parameter list untouched, nothing left in flight |
| A key 8 caller with R1 in key 0 CSA, R1 = 0, and an FREAD destination in key 0 CSA | `TSTUFSSV` (`try()`) | `S0C4` in the caller's own task, PSW inside `UFSDSVC` (the `OI` of TOUCH); UFSD keeps running; `inflight`, free blocks and free buffers as before |
| A destination or source that was never touched: 4096 bytes at +0x000, +0x200, +0x800, +0xA00 of a page in the first and in the second page of an 8K pair, a short buffer at the end of a page, each in pages nobody has referenced | `TSTUFSSV` | not refused; this failed with the first version of the routine (`TPROT` CC 3) and passes now. A routine that makes only the last page of the range present fails the cases that span two pages; one that makes only the first present does not (touching a page makes the one behind it present here) |
| A buffer that reaches 16 MB or wraps | `TSTUFSSV` | R15 = `UFSD_RC_INVALID`, the list untouched, no abend |
| The slot after a clean stop, a cancel, an abend of the server and an orphan that still holds it | `test/stc/svcslot.sh`, `TSTUFSVR` | each time what UFSD found there at start |
| The caller parked on the request in service when the server abends | `TSTUFSAB` | woken by the ESTAE, R15 = 8, CC 0 |
| A caller of the 1.x libufs against this UFSD | `LIBUFTST` built from main before this change | `ufsnew()` NULL, CC 8 in batch and TSO, no abend, UFSD unaffected (in flight 0, 32 of 32 blocks free) |

Not measured: a stand other than the container (MVS/CE; TK5 not run), real
parallelism (the container has one CPU; the CS and CDS logic is the code that
ran in the 1.x router and in oftpd, but a race that needs two CPUs has not been
produced), a caller cancelled while parked (below), a second task of the caller
freeing its buffer during the call (below).

## 5. Known and accepted (for the security review)

- **A program check inside the routine after the claim** leaves the request
  block and the in-flight count behind: a second task of the caller releasing
  its buffer between the checks and the copy (the checks come first, so a
  buffer that is bad at entry never gets this far). The count then never reaches
  0, so a later `/P UFSD` waits out its drain and retains the CSA (`UFSD098W`);
  the next start's reclaim frees it. Any caller can use up the shared pool this
  way, one block at a time (32 blocks), for every user of UFSD. Follow-up:
  #307.
- **A caller cancelled while parked** (a cancelled TSO command, a cancelled
  batch job) never wakes: its block stays PARKED and its count stays, and the
  server posts an ECB that names the purged SVRB when it is done. The 1.x
  router had the same hole with a stale ECB on a stack; the SVC now makes it
  reachable by unauthorized programs. The server does not post a caller whose
  address space is gone, and gives its block back; a caller whose task is gone
  and whose address space is not (TSO, an initiator) is not detected. This is
  #307, as oftpd #36, #52, a release blocker for 2.0.0.
- **The CSA is readable by every program** (subpool 241 is not fetch
  protected, which the transport depends on for the anchor): the request data,
  paths and file contents of other callers are visible to an unauthorized
  program while they are in flight and, in the pool buffers, after. This is the
  state of 1.x. Wiping the blocks and buffers on release would shrink the
  window and cost a 4 KB clear per transfer; not done here.
- **Identity is in C2 (#288); permissions are not.** The identity of a session
  is the user id of the caller's ACEE mapped through `/etc/passwd` (an
  authorized caller: what it sets with `SETUSER`, EPERM for anybody else). Until
  the permission checks of C3 nothing acts on it but the owner check of a mount
  (`OWNER()` against the user id): 2.0.0 is not releasable without them. A
  session belongs to the address space that opened it (#309), so another
  address space cannot use a token to borrow the identity of a session; two tasks
  of one address space share it. A file that makes the table (`/etc/passwd`,
  `/etc/group` of the root or of a filesystem mounted at `/etc`) is as
  trustworthy as whoever may write it: the root is read-only for clients, a
  mount at `/etc` is owner-checked like any other.
- **What "only an authorized program may say who it acts for" rests on.** It holds
  only where a program cannot authorize itself. UFSD needs SVC 244 secured by
  RAKF (FACILITY `SVC244`, the MVS/CE default): measured in a throwaway
  container, a normal user gets return code 4 from `__autask()` and stays
  unauthorized, an ADMIN user gets 0. Whoever holds READ on `SVC244` (ADMIN,
  STARTED, STCGROUP) can authorize a program and then call `SETUSER` for any user id, uid
  0 included; for UFSD that user is root, as intended. Where SVC 244 is not
  secured (the delivered TK3), any program can do it. The user id of the ACEE is
  as trustworthy as the ACEE RAKF builds; UFSD adds no check of its own. Not
  measured: TK5, where the state of SVC 244 is open. `/etc` has to be on the
  root (read-only for clients) or on a file system mounted with `OWNER()`: UFSD
  checks no mode bits yet, and the integrity of `/etc/passwd` depends on it. A
  line `root` with uid 0 in `/etc/passwd` gives uid 0 to an MVS user `ROOT`, if
  there ever is one.
- `UFSD_ANCHOR` and the routine are versioned by `UFSD_ANCHOR_VERSION` (3). An
  anchor of another version makes the routine answer `UFSD_RC_CORRUPT` and
  libufs not issue the SVC at all.

## 6. Memory

From `tools/mem-budget.py --peaks --check` (host, cc370, ld370), against the
numbers of `plan-2.0.md` "Memory budget":

| | `main` before this step | now | limit |
|---|---|---|---|
| `code.UFSD` | 232,336 | 235,840 | 233,472 now |
| `code.UFSDSVC` (CSA) | `UFSDSSIR` 28,552 | **1,592** (1,776 with #288) | 4,096 |
| `code.libufs` | 26,816 | 27,040 | 29,528 |
| `csa.reqpool` (32 blocks, 312 -> 320 bytes) | 10,048 | 10,304 | 12,608 |
| `csa.anchor` | 192 | 192 | 192 |
| `csa.total` | 108,616 | 81,912 | 86,720 |

The 8 bytes a request block gained (`ecb`, `state`) are not in the 304 + 72 of
the plan's table, nor are the 8 of the JES job id (#228); they are paid for out
of what the router gave back, and the limit of `csa.reqpool` is 32 x
(304 + 8 + 8 + 72) rounded as `heap()` does.
