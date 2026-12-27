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
| `UFSDSVC` | `asm/ufsdsvc.asm` | The SVC routine, assembler, type 3, loaded from STEPLIB and copied into CSA unrelocated (subpool 241, key 0; `tools/check-svc-mirror.py` checks that it has nothing to relocate, #339). 2,488 bytes (2,448 before the second look at `ACTIVE`, #492; 2,416 before #420; 1,776 before the recovery exit, #307; 1,568 before the identity, #288). No C runtime, no writable data: its one word of data is the anchor address at entry + 4, which UFSD stores after the load |
| the slot | `ufsd#svc.c` | SVC 238 (`SVC NUMBER()` in `UFSDPRM`, 200 to 255). Taken last at the start, once the server is ready; checked, saved and written back |
| `UFSD#SVR` | `ufsd#svr.c` | Give the slot back and wake the callers parked in the routine; take off the in-flight count of blocks whose caller is gone. Host-tested (`TSTUFSVR`). Linked into UFSDCLNP as well |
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
(`UFSREQ_CF_AUTH`, the caller is authorized): 336 bytes. The last word,
`post_due`, is the server's (#420, section 2); the routine only zeroes it at the
claim. `UFSD_ANCHOR` is version 3: the
SVC fields at the end (`svc_no`, `svc_taken`, `svc_epa`, `svc_slot`,
`svc_saved[2]`); the words of the SSVT and of the router module stay where they
were and are unused or renamed.

The assembler reads `UFSD_ANCHOR`, `UFSREQ`, `UFSBUF` and `UFSCALL` by offset.
Every offset is asserted at compile time in `ufsd#svc.c` (cc370 lays the
structures out), and `tools/check-svc-mirror.py` compares the same numbers with
the EQUs of the assembler source (CI, job `module-data`). Change a structure and
both move, or the build or the check says no.

The routine is copied into CSA as it is, so its object must hold no RLD record
and enter at offset 0. The host test `TSTUFSOB` reads `build/ufsdsvc.o` for both
(CI, job `build`) and fails when there is no object.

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

7. **The recovery exit** (#307), still before anything is claimed: `ESTAE` with
   `CT`, `TERM=YES`, `PURGE=NONE`, `ASYNCH=YES`, `PARAM=` the SVRB extended save
   area. It stays until `ESTAE 0` on every way out. When MVS cannot establish it,
   the call ends with `UFSD_RC_NOREQ` and has claimed nothing.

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

Every claim is noted in the save area (`held`: counted in, and which block),
and claim and note are one step: the routine holds the **local lock** of the
address space over them, so no cancel or `DETACH` can fall between the two. The
same holds for the pop of a pool buffer, the push on the queue, and every
release. Nothing that waits, issues an SVC or touches caller storage runs under
the lock.

**Queue and wait.** `state` = PARKED, ECB = 0, then one CS pushes the block on
`req_head`. **Then `ACTIVE` is looked at a second time** (#492), still under the
lock. The stop and the ESTAE clear the flag and then walk the pool once; a block
that was not PARKED at that walk is not seen, and on the abend path nothing walks
again, so its caller waited until the next start. With the flag off the routine
takes the call back by a CS from PARKED to STOP: it counts down under the same
hold of the lock (a `CANCEL` in between would turn the STOP without a POST into
ORPHANED and wait for a POST that nobody issues) and returns
`UFSD_RC_CORRUPT`, without a POST to the server. The block stays on the queue and
is not returned to the pool: queue and free pool chain through the same word. A
CS that loses means the wake, or an answer, has the block and posts it, and the
routine waits as usual.

The two sides must not miss each other: the routine stores PARKED and then reads
`ACTIVE`, the server clears `ACTIVE` and then reads the states, and S/370 may let
a read pass an earlier store. The CS of the push serializes the routine;
`ufsd_svc_wake` serializes (a CS on a word of its own) before its walk.

Only a push that found the queue empty posts the server (cross-AS
branch POST, `CVT0PT01`, registers saved in the SVRB extended save area). Then
`WAIT` in supervisor state on the ECB **inside the block**: legal on a key-0 ECB
in supervisor state, and never on an address the caller named, which would be a
key-0 store at a place the caller picks. A wake-up whose own ECB is not posted
is a stale POST naming a purged SVRB of an earlier caller (the finding of the
oftpd transport, #36): the wait bit is taken back by CS and the WAIT repeated.

**Answer.** FREAD data first (bytes read, cut to the caller's buf_len, from the
pool buffer to `buf_ptr`), then rc, errno, data_len and data into the parameter
list; every store under `SPKA` with the caller's key. The buffer goes back to
its pool, the block only if a CS from DONE to FREE takes it (a stop may have
claimed it, below); `inflight` goes down last. R15 is 0, R0 and R1 are 0.

**R15 other than 0:** `UFSD_RC_CORRUPT` (no server, or going away),
`UFSD_RC_NOREQ` (no free block, or no recovery exit), `UFSD_RC_INVALID` (eye, length, range). The
parameter list is untouched. libufs turns it into the rc of the call, with no
data, so every caller sees a refusal where it already looks.

**What the server does with the block.** `ufsd_dispatch` ends with
`ufsd_complete`: a CS from PARKED to DONE, then the POST of the caller's ECB.
The stop and the ESTAE move what is still PARKED to STOP with the same kind of
CS (`ufsd_svc_wake`, a walk over the 32 blocks of the pool by state) and post
that. Whoever loses the CS does not post. A caller whose address space is gone
(`ufsd_client_alive`: the ASCB is not in the ASVT) is not posted, and the
server gives the block back itself.

### A server that does not get to its POST (#420)

The CS and the POST are two steps, and a server that is cancelled or abends
between them leaves a block that says DONE (or STOP) and an ECB that nobody will
post: the caller waited in the routine until an operator cancelled it. The ECB
alone cannot say so, because a POST that has been issued arrives later, by an
SRB in the caller's address space.

So both sides that post set `post_due` in the block **before** their CS and
clear it **after** the POST (`ufsd_complete`, `ufsd_svc_wake`).
`ufsd_svc_wake`, from the ESTAE or from the reclaim, posts a block whose mark is
set and whose ECB is not posted:

| Block found, `post_due` set, ECB not posted | What the wake does |
|---|---|
| DONE | CS to **STOP**, then the POST: the caller is told the server is gone, like every caller whose request was in service. The CS lost: the caller has collected, nothing to do |
| STOP (the server ended inside a wake) | the POST |
| ORPHANED (the caller was cancelled after the server ended) | the POST, so that a later poll finds the ECB posted and takes the count off |

**The mark may be wrong by one step**: a server that ends after the POST left it
but before it cleared the mark gets a second POST. It cannot reach a next owner
of the block. The CS to STOP claims the block against the routine's own CS from
DONE to FREE (at the end of the call and in the recovery exit), and a block in
STOP never goes back to the pool. Either the routine wins and the wake does not
post, or the wake wins and the block stays until the reclaim frees the pool,
also when the routine had already read DONE and hands its caller the answer.

**A block that loses its count loses the mark.** The mark can be set on a
block whose caller has since gone: the server ended before its CS (PARKED) and
the caller was cancelled before a wake ran (ABANDONED), or the block is
ORPHANED and the address space has ended. The wake takes such a block to STOP
and its count off, and clears `post_due` first. A later wake would otherwise
post a block that nothing counts, so nothing would keep the CSA for that POST.

**A stop of a running server is not affected.** It calls the wake only after
the server has left `ufsd_complete`, so no DONE block carries the mark, and a
caller whose POST is still on its way keeps its answer.

### A caller that does not come back (#307)

A task that is cancelled, over its time limit, `DETACH`ed or abends in the
routine runs the exit, in supervisor state, in that task. The exit needs no
SDWA, does not retry and does not wait: a `CANCEL` is not held up by a server
that is slow or gone, and the caller keeps its abend code. Under the local lock
it looks at what `held` names and acts on the state of the block:

| State found | Who has the block | What the exit does |
|---|---|---|
| none (counted only) | the routine | count down |
| FREE | the routine: popped, not queued | buffer and block back to their pools, count down |
| PARKED | the server: queued, in service or waiting for a lock | CS to **ABANDONED**; block, buffer and count stay |
| DONE, ECB posted | the routine | CS to FREE, then buffer and block back, count down (lost: the state is read again) |
| DONE, ECB not posted | the `POST` is on its way | CS to **ORPHANED**; block, buffer and count stay |
| STOP, ECB posted | nobody: the server is going | count down, block not returned |
| STOP, ECB not posted | the `POST` of the stop is on its way | CS to **ORPHANED**; count stays |

A CS that loses (the server answered or stopped meanwhile) reads the state again.
Before it hands a block over, the exit takes the wait bit off the ECB, so a late
`POST` readies no request block: the SVRB the ECB named is going away. After a
handover to a running server (ABANDONED, or ORPHANED from DONE) it posts the
server. From the CS on, the count of the block is the server's and the exit
still reads the anchor and posts `server_ecb`, so it counts itself in before the
CS and out after the `POST` (or at once, when the CS loses).

**What the server does with such a block.** `ufsd_dispatch` does not carry out
a request that is ABANDONED when it takes it from the queue. `ufsd_complete`
finds its CS from PARKED to DONE lost, takes the block with a CS from ABANDONED
and releases it; nobody is posted. A parked `FLOCK` of an abandoned block is
dropped from the lock table without a grant (`ufsd_flk_drop_gone`, also before
every grant and every `FLOCK`), and the server then looks at the session owners
for up to a minute, because with no waiter left nothing else would: that is what
releases the session of a cancelled job, as the look did while the waiter was
parked. An ORPHANED block is released once its ECB is posted or its address
space is gone (`ufsd_sweep_orphans`, after each pass over the queue and on the
timer). It must not go back to the pool before that: the late `POST` would post
the next owner's ECB.

The stop and the ESTAE of the server move an ABANDONED block to STOP and take
its count off: nobody posts it, and the drain must not wait for it. An ORPHANED
block moves the same way **only once its ECB is posted or its address space is
gone**. Until then `ufsd_svc_wake` leaves block and count alone: a drain that saw
the count gone would free the CSA under the `POST`. The drain calls it at every
poll, and so does the drain of the reclaim. `ufsd_sweep_orphans` cannot return
such a block to the pool while it may still be on the queue (a STOP that became
ORPHANED can be): it runs only in the main loop of the server, and whenever
`ufsd_svc_wake` is called that loop has ended (stop), has abended (ESTAE) or
belongs to a server that is gone (reclaim).

A block is released by exactly one side: the routine keeps it while its state is
its own to read, and every handover is a CS that one side wins.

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

**Clean stop (`/P UFSD`).** `ACTIVE` off and, in the same store, `QUIESCE` on
(#577, below); the parked callers told (`UFSD171I`
says how many), disks closed, then a **drain** that wakes again at every poll
(behind the routine's own second look, section 2; and the drain waits for a
`POST` still on its way to a caller that has gone), then
the slot back, **read back** and compared with the saved bytes (`UFSD169I`), then
**0.2 s once more and the count again** (#520), then the SSCT, the module, the
tables, the pools and the anchor are freed. A drain that times out gives the
slot back all the same (a slot nobody gave back costs an IPL) and retains the
CSA (`UFSD098W`). So does a count that is not zero after the slot is back: as
long as the slot named the routine a caller could enter it, also after the drain
had found nobody. It is turned away, `ACTIVE` being off, but it may still be in
the module.

*A stop that does not end* (#604). The ESTAE stays for a normal stop, which
says so in the STC block (`UFSD_QUIESCE`). Cancelled or abending there, it does
the one key-0 window of `ufsd_svc_close` and percolates: the slot back,
`QUIESCE` off, nothing freed, no message. It does that only while
`ufsd->anchor` is set. The stop clears that field before the anchor can become
somebody else's: once the SSCT is removed and before anything behind it is
freed, and, on the way that keeps the CSA, before `QUIESCE` goes. The exit is
deleted before `ufsd_shutdown()` returns.

**Abend and cancel (the ESTAE).** One key-0 window, before the first WTO:
`ACTIVE` off, **then** the slot back, then the parked callers told
(`ufsd_svc_close`). It takes no lock, issues no message and does no wait: a
caller that parks after this one walk takes itself back (section 2, #492). The
last WTO of the abend path (`UFSD097W`) says whether the slot was given back; the
CSA is retained and the next start reclaims it (`UFSD004I`).

*A stop is not an orphan* (#577). The stop goes on using the common storage for
as long as it takes to close the disks and to drain, and `ACTIVE` is off all that
time. The reclaim looked for the server's address space only with `ACTIVE` on, so
a start or `UFSDCLNP` entered before `UFSD099I` freed the storage under the stop,
and the stop freed it again, a new server's blocks at the same addresses
included (measured). The stop therefore sets `QUIESCE` where it clears `ACTIVE`,
and the reclaim asks the ASVT under either flag (`UFSD189W` for a server that is
stopping). A stop that keeps the CSA (`UFSD098W`, `UFSD170W`) takes `QUIESCE` off
after its last look at the anchor (`ufsd_svc_close`), so the next start reclaims
also while the address space is still ending. The ESTAE does not set it: after an
abend neither flag is on and the ASCB is not asked, because its block may have
gone to another address space by then, which would refuse every start until that
one ends. For the same reason the ESTAE takes it off when the stop is cancelled
(above): with the flag left on, the next start and `UFSDCLNP` were refused for as
long as the reused block stayed assigned (measured, #604).

*An entry that is not ours* (it no longer names the routine of the anchor) is
never written. `svc_taken` then stays set, so that the stop (`UFSD170W`), the
ESTAE (`UFSD097W`, "NOT GIVEN BACK") and the reclaim (`UFSD175W`) report a slot
that was not given back.

*The order is measured.* The first version gave the slot back before it cleared
`ACTIVE`. A loop of callers that does not look at the anchor then met the
invalid-SVC routine of the system (abend `FEE` on MVS/CE, PSW inside `00CCC8`)
in its own task, at the first call after the restore, instead of `R15 = 8` from
the routine. With `ACTIVE` off first, a caller that gets in between is turned
away by the routine, and one that is not there yet finds the anchor not active.

**Reclaim of an orphan (next start, UFSDCLNP).** The anchor found by the SSCT is
reclaimed as before (liveness by the server's ASCB in the ASVT, asked while
`ACTIVE` or `QUIESCE` is on, #49, #53, #577). Then the SSCT is looked for a second
time (#604): a stop removes it before it frees anything, so one that freed the
anchor between the eye catcher and the flags, which then read as off, is noticed
and nothing is written. Then in this order: `ACTIVE` off, parked callers told, drain (telling again at every
poll; whenever somebody was in the routine, also when the woken callers are
counted out already, because the count goes down before the caller has left the
module and the 0.2 s settle is for that, #451; with nobody there nothing is
waited for), **the slot back if the dead server still held it** (`UFSD144I`; only an
entry that still names the routine of that anchor is written), **then, when the
reclaim gave it back, 0.2 s once more and the count again** (#520), SSCT, module,
pools, anchor. That settle does not depend on what the reclaim saw before: a
caller that entered after the drain and has left again is in no count. A count
that is not zero is drained as before (`UFSD152W` after the ceiling, then freed);
a drain that has already run into its ceiling is not run a second time. A reclaim
that gives no slot back waits no longer than before. A reclaim that cannot enter
key 0 for the slot ends there
(`UFSD143E`): freeing the routine would leave the entry pointing into free CSA.
The slot is held after an ESTAE that did not run (no SDWA under RTM, a server
killed before it was set); `FORCE` is not available on this system, so the test
makes that state by hand.

**The window every dynamic SVC has.** libufs looks at the anchor before it issues
the SVC. A caller the dispatcher holds back between that look and its `SVC`
instruction while UFSD gives the slot back meets the invalid-SVC routine of the
system in its own task (abend `FEE` on MVS/CE, `S0D3` elsewhere). The clean stop
leaves a drain and a 0.2 s settle between clearing `ACTIVE` and giving the slot
back; the ESTAE has no time to give. (The second settle of the stop and the
reclaim, after the slot is back, is for the other case: the caller that did get
into the routine, section 5.) Nothing in the design can close this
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
| A subtask `DETACH`ed while its `FLOCK` waits; the parameter list, and the buffer of an `FREAD`, freed by a second task during the call (`0C4` inside the routine) | `TSTUFSCN` (unauthorized, batch) | pools and `IN FLIGHT` as before, the `DETACH`ed waiter is not given the lock. Without the exit: blocks, counts and all 16 buffers lost |
| Five jobs cancelled at once while they wait for a lock; six jobs cancelled at once while they call the SVC in a loop; three rounds each; then `P UFSD` | `test/stc/abandon.sh` | 32 free blocks, 16 buffers, 0 in flight after each round; `UFSD096I`, no `UFSD098W`. Without the exit the first round under load leaves 6 blocks and 6 in flight, and the stop ends with `UFSD098W` |
| A caller that parks after the ESTAE has walked the pool (#492), and one whose block the ESTAE finds after the push; a delay of 15 s built into a copy of the routine for the test only | `test/stc/park.sh` (two CPUs) | both end while UFSD is down, told it is gone (`R15` = 8). Without the second look the first one waited until the next start |
| The reclaim settles whenever somebody was in the routine, and waits for nothing when nobody was (#451) | `TSTUFSRL` (host) | |
| The stop and the reclaim let 0.2 s pass between giving the slot back and freeing the routine, with nobody seen before, and read the count again (#520) | `TSTUFSST`, `TSTUFSRL` (host) | |
| A stop cancelled while the anchor is the server's, and after it has let go of it; the second look for the SSCT (#604) | `TSTUFSST`, `TSTUFSRL` (host) | the door is shut and nothing freed; then nothing is written |
| `/C UFSD` in the middle of a stop, another started task gets the server's ASCB block (it says which one it has), then `S UFSD`, and in a second round `S UFSDCLNP` | `test/stc/stopguard.sh` (`reused`) | both reclaim while that task runs, no `UFSD189W`, the slot was given back before. Without the exit `S UFSD` ends with `UFSD189W` and `UFSD002E` |
| The stop, the server's release of abandoned and orphaned blocks, the lock table | `TSTUFSVR`, `TSTUFSFQ`, `TSTUFSFL` (host) | |
| A cancel between the server's CS to DONE and its `POST`, two CPUs | by hand, with a delay built into the server for the test only | the block stays until the late `POST`, then comes back; no abend |
| `/C UFSD` while one batch caller loops in PINGs, with a delay loop built into the server for the test only (#420; one CPU) | by hand, one caller per cancel | delay between the CS and the `POST`: 0 of 26 callers left waiting, without the change 12 of 22. Delay between the `POST` and the clearing of `post_due`: 0 of 20, no abend |
| A caller of the 1.x libufs against this UFSD | `LIBUFTST` built from main before this change | `ufsnew()` NULL, CC 8 in batch and TSO, no abend, UFSD unaffected (in flight 0, 32 of 32 blocks free) |

**What the exit costs** (#307; one-CPU container on a loaded host, the builds
with and without it run alternately): an `ESTAE` and `ESTAE 0` pair alone is 12
to 33 us; a `PING`, the shortest call, went from a median of 411 us to 488 us
(single rounds 270 to 1,440 us); the calling job's CPU time rose by about 40 us a
call; an open, 4 KB write and close, which waits for the disk, showed no
difference.

Not measured: a stand other than the container (MVS/CE; TK5 not run), a time
limit (`S322`) as such, and the memory termination of an address space. The
tests of #307 were also run on two CPUs; no other race has been provoked on
purpose.

## 5. Known and accepted (for the security review)

- **The reclaim reads the anchor without holding anything** (#577, #604).
  `QUIESCE` is set before the stop frees a block, so a reclaim that reads the
  flags of a live anchor leaves everything alone, and one that reads them from a
  freed anchor finds the SSCT gone at its second look. What is left: the second
  look compares addresses, so it cannot tell a new server's SSCT at the same
  address from the old one, which takes a whole stop and a whole start between
  the two looks. Read from the code; the window was not provoked.

- **What the exit of the stop does not cover** (#604). It does not run when the
  whole address space is taken away (memory termination): `QUIESCE` stays, and
  the slot too if the stop had not come that far, and a reused ASCB block
  refuses a start until its new owner ends. Cancelled after the stop has removed
  the SSCT, the common storage not yet freed stays until the IPL: no reclaim
  finds it. The slot is given back by then. Cancelled on the way that keeps the
  CSA, between the two steps that let go of the anchor, `QUIESCE` stays and the
  ASCB decides. Read from the code; these windows were not provoked.

- **What the recovery exit does not cover** (#307). It does not run when the
  whole address space is taken away (memory termination; a `CANCEL` is not
  that): the server releases a block it still has when it finds the address
  space gone, a block already answered stays. An abend inside the exit leaves
  what it had not yet given back, its own count included. A `POST` the server
  did not issue is issued by the ESTAE or the reclaim (#420); one that is issued
  and fails leaves an ORPHANED block counted until the address space ends.
- **A POST that nothing issues** (#420): a server that ends without its ESTAE
  leaves the caller waiting until the next start or `UFSDCLNP` reclaims it.
  `ACTIVE` is still set then, so the second look of the routine does not help.
- **What is left of the window between the clear of `ACTIVE` and PARKED**
  (#492): for a server that stops or runs its ESTAE, no caller stays behind.
  The block of a caller that took itself back stays STOP on the queue until the
  CSA goes. That the two sides cannot both miss each other rests on the
  serialization of section 2; it was not provoked as a race of two CPUs.
- **The settle of 0.2 s is time, not proof** (#451, #520): a caller that is in
  the module and not in the count for longer than that runs on in a module that
  the stop or the reclaim has freed. It is so after it has counted itself out,
  and before it has counted itself in: a caller that got in just before the slot
  was given back still has its checks, the touch of its storage and its `ESTAE`
  ahead of the count, and a page fault or a wait for the CPU can hold it there.
  The reclaim that has taken a count as leaked (`UFSD152W`) frees whoever stands
  behind it. The ESTAE frees nothing. Read from the code; the window was not
  provoked.
- **A request of a caller that has gone is completed when the server had
  already started it**: a write is written, a file or session that was opened
  stays until its session is released (`SESSIONS PRUNE`, or the next job in the
  initiator), and a lock granted in that moment stays with the open file, as
  for any task that ends holding one. Sessions belong to the address space, not
  to the task: what a `DETACH`ed subtask opened stays open.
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
| `code.UFSDSVC` (CSA) | `UFSDSSIR` 28,552 | **1,592** (1,776 with #288, 2,416 with #307) | 4,096 |
| `code.libufs` | 26,816 | 27,040 | 29,528 |
| `csa.reqpool` (32 blocks, 312 -> 320 bytes) | 10,048 | 10,304 | 12,608 |
| `csa.anchor` | 192 | 192 | 192 |
| `csa.total` | 108,616 | 81,912 | 86,720 |

The 8 bytes a request block gained (`ecb`, `state`) are not in the 304 + 72 of
the plan's table, nor are the 8 of the JES job id (#228); they are paid for out
of what the router gave back, and the limit of `csa.reqpool` is 32 x
(304 + 8 + 8 + 72) rounded as `heap()` does.

The recovery (#307) brought `code.UFSDSVC` from 1,776 to 2,416 bytes, the CS at
the release of a block (#420) to 2,448, the second look at `ACTIVE` (#492) to
**2,488**. It
keeps no storage of its own: the list and `held` are in the SVRB extended save
area, and `UFSREQ` did not grow. MVS takes its SCB for the call.
