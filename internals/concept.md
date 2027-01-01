# UFS370 STC/SUBSYS Design — Concept #8

Cross-Address-Space Filesystem Server for MVS 3.8j
Repository: github.com/mvslovers/ufsd
Revision 8 — Reflects completed Phase 4a (AP-4a)

---

## Changes from Concept #7

| # | Area | Change |
|---|------|--------|
| 1 | SSI timed WAIT | Unconditional WAIT replaced with `ecb_timed_wait` loop (5 s interval). Checks `UFSD_ANCHOR_ACTIVE` after each timeout; returns `UFSD_RC_CORRUPT` if server is dead. Prevents client hangs (AP-4a #2). |
| 2 | Superblock writeback | `ufsd_ufs_term` and `ufsd_disk_umount` call `ufsd_sb_write` for each RW disk before closing. Persists free block/inode caches (AP-4a #3). |
| 3 | Logging cleanup | All WTO messages follow `UFSDnnnX` pattern (X = severity I/W/E). `UFSD-DBG` messages removed. UFSDCLNP messages assigned 140-149 range. Message number conflicts resolved across modules (AP-4a #5). |
| 4 | Startup banner | `UFSD000I` before init, `UFSD001I` with version, disk count, CSA size, session/file slot summary (AP-4a #5). |
| 5 | Session cleanup | `SESSIONS PRUNE` command walks ASVT, detects terminated ASIDs, releases orphaned sessions with FDs and GFT entries (AP-4a #6). |
| 6 | Test consolidation | Removed `ufsdping` (superseded by `/F UFSD,STATS`) and `ufsdtst` (superseded by `LIBUFTST`). `LIBUFTST` retained as sole regression tool (AP-4a #7). |
| 7 | Pool ABA safety | Request and buffer pool heads are a CDS-protected head + tag doubleword (`UFSPOOL`); anchor version 2 (Issue #142, section 5.1). |

<details><summary>Changes from Concept #6 (AP-3a + AP-3b)</summary>

| # | Area | Change |
|---|------|--------|
| 1 | Parmlib parser | `UFSDPRMx` configuration: ROOT, MOUNT statements with DSN/PATH/MODE/OWNER (AP-3a). |
| 2 | DYNALLOC mounts | All disk datasets opened via SVC 99 (`__svc99`/`__dsfree`), no DD cards in STC JCL (AP-3a). |
| 3 | Root disk RO | Root filesystem always read-only for clients after mount-point creation (AP-3a). |
| 4 | Mount traversal | Path walk crosses mount boundaries; `ufsd_find_disk` resolves longest-prefix mount (AP-3a). |
| 5 | Write check | `ufsd_check_write(disk, sess)` at 5 call sites: RO-mount and owner-restricted mount checks (AP-3a). |
| 6 | `ufs_setuser` | Client API to change session userid+group atomically for per-user permission checks (AP-3a). |
| 7 | SYNAD exit | Inline BR 14 stub prevents IEC020I on BDAM I/O errors (AP-3a). |
| 8 | Superblock validation | Boot block type/check verification on every disk open (AP-3a). |
| 9 | S99 error decoding | `s99_errmsg()` translates common S99ERROR codes to operator messages (AP-3a). |
| 10 | Permission bits | DIRREAD `attr[]` string built from actual inode mode bits, not hardcoded (AP-3b). |
| 11 | ASID in sessions | `ASCBASID` (offset 0x24) extracted from client ASCB in SSI router (AP-3b). |
| 12 | `ufs_sys_term` | Signature changed to `(UFSSYS **)`, frees the calloc'd UFSSYS block (AP-3b). |
| 13 | `mkdir_p` cleanup | Owner/group strings use `strcpy` instead of `memcpy` with trailing blanks (AP-3b). |
| 14 | Comment fixes | DIRREAD_RLEN corrected to 98 bytes; dispatch comment updated for `__xmpost` (AP-3b). |

</details>

---

## 1. Problem Statement

UFS370 is a Unix-like virtual filesystem for MVS 3.8j backed by BDAM datasets. All filesystem structures are bound to a single address space via `__wsaget()`. BDAM DCBs are also address-space-local. No external address space can access the filesystem.

UFSD solves this by running the filesystem as a Subsystem Started Task (STC) with a cross-address-space IPC protocol using CSA, IEFSSREQ (SVC 34), and lock-free queuing.

## 2. Architecture Overview

```
┌───────────────────────┐     ┌──────────────────────────┐
│ Client Address Space  │     │  UFSD STC Address Space  │
│                       │     │                          │
│  HTTPD / FTPD / App   │     │  Disk I/O Layer          │
│    │                  │     │    ├─ BDAM DCBs          │
│    ▼                  │     │    ├─ Superblock mgmt    │
│  libufs (client stub) │     │    │  ├─ V7 chain refill │
│    │                  │     │    │  ├─ Inode scan       │
│    ▼                  │     │    │  └─ Bitmap fallback  │
│  IEFSSREQ (SVC 34)   │     │    ├─ Inode I/O          │
│    │                  │     │    │  └─ Single indirect  │
│    ▼                  │     │    └─ Directory ops      │
│  SSI Router           │     │                          │
│  (ufsd#ssi)           │     │  Session Table (64 slots)│
│    │ R1=SSOB          │     │    ├─ fd_table[64]       │
│    │ __xmpost to wake │     │    ├─ CWD                │
│    │ timed WAIT (5s)  │     │    └─ owner/group        │
│    │ liveness check   │     │  Global File Table (256) │
│    ▼                  │     │  MODIFY commands         │
│  ┌─────── CSA ────────────────────────────────┐       │
│  │  UFSD_ANCHOR                               │       │
│  │  ├─ req_head / req_ready (request queue)   │       │
│  │  ├─ server_ecb / server_ascb               │       │
│  │  ├─ Request Pool (32 × ~304B, CDS pop/push)│       │
│  │  ├─ 4K Buffer Pool (16 × 4K, CDS pop/push)│       │
│  │  ├─ Trace Ring (256 × 16B)                │       │
│  │  ├─ POST bundling (stat_posts_saved)       │       │
│  │  └─ inflight (quiesce on shutdown)         │       │
│  └────────────────────────────────────────────┘       │
│                       │     │  ESTAE recovery          │
│                       │     │  UFSDCLNP (emergency)    │
└───────────────────────┘     └──────────────────────────┘
```

## 3. Cross-AS Communication

**Constraint:** No Cross-Memory Services (PC/PT, ALESERV) on S/370. 

| Operation | Mechanism | Required State | Constraint |
|-----------|-----------|----------------|------------|
| POST cross-AS | `__xmpost(ascb, ecb_ptr, code)` via CVT0PT01 | Supervisor (key 0) | SVC 2 fails cross-AS from problem state |
| WAIT on ECB | `WAIT ECB=(ecb_addr)` via SVC 1 | Problem state | ECB must be key-8 storage (stack) |
| SSI routine entry | R1 = SSOB (MVS convention) | Supervisor (key 0) | Not a C plist — extract via inline asm |
| CSA queue ops | CS instruction (lock-free) | Supervisor (key 0) | Native S/370, no SVC overhead |
| CSA pool pop/push | CDS on head + tag (lock-free) | Supervisor (key 0) | ABA-safe, see 5.1 |

## 4. SSI Router (ufsd#ssi.c)

> **Gone in 2.0** (plan-2.0 step C1): the SSI router and the subsystem `UFS1`
> were replaced by an SVC routine in assembler (`asm/ufsdsvc.asm`); see
> `internals/svc-transport.md`.  This section describes 1.x.

Runs in the **client address space**. Contains **zero business logic**.

**Phase 1 (enqueue + wake):**
1. Extract R1=SSOB via inline asm
2. Validate SSOB eye catcher
3. CS-pop request block from CSA free pool
4. `__uinc(anchor->inflight)` — mark this client in-flight (shutdown drains
   this counter to zero before freeing the router module + pools)
5. Copy parameters + ACEE userid/group into request
6. FWRITE 4K: copy client buffer into CSA pool buffer
7. CS-push onto the request queue (the loop at `QUEUE` in `asm/ufsdsvc.asm`; it finds out whether the chain was empty)
8. Conditional `__xmpost` (only if queue was previously empty)
9. Switch to problem state, timed WAIT on stack ECB (key-8); on each timeout
   revalidate the anchor eye catcher + `UFSD_ANCHOR_ACTIVE`, and bail
   `UFSD_RC_CORRUPT` (giving back the in-flight count) if the server is gone

**Phase 2 (result + cleanup):**
1. Switch to supervisor state (key-0)
2. FREAD 4K: copy CSA buffer to client destination, free buffer
3. Copy result (rc, data) back to SSOB extension
4. CS-push request block back to free pool
5. `__udec(anchor->inflight)` — decrement LAST, after every other CSA write,
   so a shutdown drain observes this client gone only once it is done with CSA
6. Switch to problem state

### 4.0 Request queue (UFSD#RQ)

Many clients, one server, no lock. A client pushes its request onto
`req_head`, a LIFO chain, with one CS (the push is in the SVC routine, `asm/ufsdsvc.asm`). The server swaps the
whole chain out of `req_head` with one CS (`head -> NULL`), reverses it into
FIFO order and keeps it in `req_ready`, which only the server touches
(`ufsd_rq_pop`, called from `ufsd_dequeue`). The server never writes a word a
client can write, except by that one swap.

- **Why not head and tail.** The queue used to be a head/tail pair. Clients
  appended under `req_lock`, the server dequeued without it. A request
  appended while the server took the last one was linked behind a block the
  server already had, with the head left empty: the server never found it and
  the client waited for ever (#159, seen with two CPUs and two clients).
- **Why not a lock in the dequeue.** `req_lock` is a spin lock. A client
  interrupted while it holds it, and the server dispatched in its place on one
  CPU, leaves the server spinning on a lock that cannot be released.
- **ABA.** A push stores only what it read into its own request and the CS
  fails unless the head is still that; the take stores NULL, not a successor
  read earlier. Neither can install a stale pointer, so the queue needs no
  tag (the pools do, #142).
- **Wake-up.** The push finds out whether the chain was empty; that
  client posts the server. The server resets its ECB and looks at `req_head`
  once more before it waits (`ufsd.c`), so a push that found the chain in use
  is picked up by that look or by the take under way. A client that pushes
  while the server serves a batch finds the chain empty and posts needlessly;
  that costs one extra loop.
- **Layout.** `req_tail` became `req_ready` and `req_lock` is the unused
  `rsv_req_lock`; no offset moved. All three load modules are rebuilt and
  deployed together, as before.
- **Test.** `TSTUFSRQ` (host) drives `ufsd_rq_pop` and a C model of the
  push with a CS stand-in that runs another CPU between a read and its swap.

### 4.1 FREAD reply contract

A FREAD asks for `count` bytes. Above the inline size (`count > 252`) the
request carries a client buffer (`buf_ptr`, `buf_len`) and the server may
answer through a CSA pool buffer. `ufsd_dispatch` takes that buffer **before**
`do_fread` runs, in its own short key-0 window, and leaves it in `req->buf`.
`do_fread` only looks at `req->buf != NULL`:

- buffer present: read into a heap staging buffer, `ufsd_dispatch` copies it
  into `req->buf`;
- no buffer (pool empty), or the staging `malloc` fails: `count` is clamped to
  252 before anything is read and the bytes go inline. The file position moves
  by what the reply carries, nothing is ever rewound.

A reserved buffer that does not end up carrying the data (rc not OK, 0 bytes
read, inline reply, no staging buffer) goes back to the pool in the same
key-0 window that writes the reply, and `req->buf` is NULL when the client is
posted. The router therefore sees `req->buf != NULL` only when it holds data.

The reply, read by `ufs_fread`:

| Reply | Meaning |
|-------|---------|
| `data[0..3]` | bytes delivered, always |
| `data_len == 4` | no inline data. With `req->buf != NULL` the bytes are in the buffer and the router copied them to `buf_ptr`; otherwise nothing was read (EOF, count 0) |
| `data_len > 4` | inline reply: `data_len - 4` bytes from `data+4`, **regardless of `buf_ptr`** |

`buf_ptr` says nothing about the kind of reply; the router touches it only
when `req->buf != NULL`. For a 4K request answered inline the effective chunk
is 252: a reply of 252 bytes means "continue", a shorter one is EOF. A 4K
reply that is shorter than the request is EOF as before.

Version skew: a client older than this contract takes `buf_ptr == dst` for
"data already stored" and drops an inline reply (it reports the bytes as read
and sets EOF); a server older than it answers an exhausted pool with a count
and no data, which no client can tell from a 4K reply. Client and server
should be updated together.

## 5. CSA Memory Model

| Pool | Count | Unit Size | Total | Allocation |
|------|-------|-----------|-------|------------|
| Request | 32 | ~304B | ~9K | CDS lock-free stack (head + tag) |
| Buffer | 16 | 4K | 64K | CDS lock-free stack (head + tag) |
| Trace | 256 | 16B | 4K | Ring buffer |
| Anchor | 1 | 152B | ~1K | Fixed |
| **Total** | | | **~78K** | |

All CSA storage is key-0, allocated via GETMAIN SP=241.

### 5.1 Free pools: CDS head and tag (Issue #142)

Both pools are LIFO free chains linked through the `next` member of the
item. A pop that reads the successor of the head and then swaps the head
word with CS is not safe: if another CPU pops the same block, pops its
successor and pushes the block back in between, the head word is unchanged
(ABA) while the successor is not. The stale swap succeeds and installs a
block that is already in use, so one buffer or request block has two owners.

Each pool head is therefore a `UFSPOOL`, a doubleword of **head pointer +
tag**, and pop and push change it only with CDS. The tag is bumped on every
pop and push (wraps at 2^32; a collision needs 2^32 operations between
snapshot and swap). The generic core is `ufsd_pool_pop` / `ufsd_pool_push`
in `src/ufsd#pol.c`; the only machine-dependent step is `ufsd_pool_cds` in
`src/ufsd#cds.c`, so the core is host-tested (`test/host/tstufspl.c`) with a
CDS stand-in that lets a second "CPU" run between snapshot and swap.

Notes:

- The successor is read before the CDS and may be stale. It is never
  dereferenced; it is only the new head if the tag proves nothing changed.
  The item itself is a pool slot, mapped until shutdown has drained `inflight`.
- CDS needs an even/odd register pair (a 64-bit operand gives cc370 one) and
  a doubleword-aligned operand, else S0C6. `__attribute__((aligned(8)))` on
  `struct ufspool` is honoured by cc370; `UFSD#CSA` asserts the offsets at
  compile time.
- `free_count` and `buf_count` are statistics only (`__uinc`/`__udec`); they
  can be briefly off against the chain.
- No writable static is involved: the pool state lives in the anchor.

**Anchor layout, version 2.** Start-up reclaim (`UFSD#RCL`) and UFSDCLNP read
the anchor of a predecessor, which may be a version 1 anchor, so every offset
of version 1 is kept.

| Field | Offset | Version 1 | Version 2 |
|-------|--------|-----------|-----------|
| `version` | 8 | 1 | 2 (`UFSD_ANCHOR_VERSION`) |
| `rsv_free_head` | 28 | request pool head (CS) | reserved, unused |
| `free_count` | 32 | statistics | statistics |
| `rsv_buf_free` | 40 | buffer pool head (CS) | reserved, unused |
| `buf_count` | 44 | statistics | statistics |
| `inflight` | 128 | in-flight clients | in-flight clients |
| `req_pool` | 136 | (did not exist) | `UFSPOOL`, request pool head + tag |
| `buf_pool` | 144 | (did not exist) | `UFSPOOL`, buffer pool head + tag |

The anchor grows from 132 to 152 bytes. Reclaim of a version 1 anchor never
writes the new fields (it is freed as a whole). **UFSD, UFSDSSIR and UFSDCLNP
must be deployed together:** a router that still pops with the old head word
would work on a reserved word the server no longer maintains.

## 6. Session and File Descriptor Model

Two-level model, no shared position (no fork on MVS):

```
Client fd → Session fd_table[64] → Global Open File (position, refcount) → Inode
```

- **Session:** 64 slots, token = `(slot+1)<<16 | serial`. Captures ACEE owner/group at open. The serial counts up from a value that `ufsd_sess_init` takes from the TOD clock at every server start, so that a token from before a restart is normally refused (16 bits: a repeat is unlikely, not impossible).
- **Global File Table:** 256 entries, always refcount=1 in Phase 1.
- **File Descriptors:** 64 per session, map to GFT entries.

Session lifecycle: OPEN → use → CLOSE. A session whose owner is gone is released by
`SESSIONS PRUNE`, and by the open of a session from the same address space under another
job (#228).

**Who owns a session (#228).** A batch job runs in the address space of its initiator, and
the initiator keeps that address space when the job ends, so the ASID, and the ASCB, say
nothing about the job: a cancelled job, and a program that ends normally without
`ufs_fclose()`/`ufsfree()`, both left a session that looked alive, and the blocks of a file
that had lost its last name stayed held until UFSD restarted. The open records, in
`UFSD_SESSION.who` (STC heap, not CSA; `include/ufsdown.h`):

| Field | From | Read when |
|---|---|---|
| `ascb` | the ASVT entry of the client's ASID | open, and at every PRUNE |
| `jbni` | `ASCBJBNI` (ASCB+X'AC'): the CSCB of the running job, 0 between jobs, 0 for a started task and a TSO user | open, and at every PRUNE |
| `job` | job name and step name of that CSCB (`CHKEY`, `CHSTEP` = +56) | open; at a PRUNE only while `ASCBJBNI` still points at the recorded CSCB |
| `jobid` | `SSIBJBID`, the JES job id. Private storage of the client, so the router (`ufsd#ssi.c`, which runs in the client's address space) reads it and sends it in `UFSREQ.client_jobid`, for `SESS_OPEN` only | open |

`ufsd_owner_gone()` (`ufsd#own.c`, portable, host-tested by TSTUFSOW) compares the record
with what is read now: no address space at the ASID, another ASCB, no job in the
initiator, another CSCB, another job or step name: gone. A job of the same name resubmitted
into the same initiator gets the same ASCB, CSCB, name and step (measured for OFTPD, #36),
so PRUNE cannot tell it from the old one; `ufsd_owner_superseded()` does it at the open: a
session recorded from the same ASCB under another JES job id belongs to a job that has
ended, and is released before the new one is made. A started task or TSO user (no
`ASCBJBNI`) is judged by the ASCB alone. Not covered: two unnamed steps of one job, the
first leaving a session, the second not opening one -- the session stays until the job
ends and the next PRUNE or open.

## 7. Disk I/O and On-Disk Format

UFSD reimplements block I/O directly (does not link UFS370 library). The on-disk format is fully specified in `internals/ufsdisk-spec.md`.

Key characteristics:
- Block sizes: 512–8192 (default 4096)
- 128-byte inodes with UFSTIMEV (V1/V2 dual-format timestamps)
- 64-byte directory entries (59-char filenames)
- V7 free block chain + 64-entry free inode cache
- EBCDIC strings, big-endian byte order

### 7.1 Block Addressing

| Index | Purpose | Max Size (4K blocks) |
|-------|---------|---------------------|
| addr[0..15] | Direct blocks | 64 KB |
| addr[16] | Single indirect | 4.06 MB |
| addr[17] | Double indirect | 4 GB − 1 (capped by the 32-bit `filesize`), from 2.0.0 (#211) |
| addr[18] | Triple indirect | Not implemented |

### 7.2 Free Block Management

Three-tier refill when superblock cache (51 entries) is exhausted:

1. **V7 chain refill:** Read the chain block, validate count + block numbers, refill cache. O(1).
2. **Bitmap scan fallback:** Scan all inodes, build used-block bitmap, collect free blocks. O(n). Used when chain is broken.
3. **Manual REBUILD:** `/F UFSD,REBUILD` forces both block and inode cache rebuild.

### 7.3 Free Inode Management

Cache of 64 entries. When exhausted:
- **Inode scan refill:** Scan inode blocks for `mode==0`, fill cache. O(n).
- WTO `UFSD076I` confirms refill.

## 8. Configuration and Mount Model

### 8.1 Parmlib Configuration

UFSD is configured via a `SYS1.PARMLIB(UFSDPRMx)` member, analogous to
`BPXPRMxx` on z/OS. No DD cards for disks in the STC JCL — all datasets
are opened dynamically via SVC 99 (DYNALLOC) based on the Parmlib config.

```
/* SYS1.PARMLIB(UFSDPRM0) */

/* Root filesystem — the dataset must already exist (see docs/disk-setup.md) */
ROOT     DSN(UFSD.ROOT)

/* Read-only web content */
MOUNT    DSN(HTTPD.WEBROOT)      PATH(/wwwroot)      MODE(RO)

/* User home directories, writable only by their owner */
MOUNT    DSN(IBMUSER.UFSHOME)    PATH(/u/ibmuser)    MODE(RW) OWNER(IBMUSER)
MOUNT    DSN(MVSCE01.UFSHOME)    PATH(/u/mvsce01)    MODE(RW) OWNER(MVSCE01)
MOUNT    DSN(MVSCE02.UFSHOME)    PATH(/u/mvsce02)    MODE(RW) OWNER(MVSCE02)

/* Shared scratch area, writable by any authenticated user */
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)          MODE(RW)
```

### 8.2 Root Disk

The ROOT dataset must already exist and be UFS-formatted before startup —
create it with `UFSFMT` or `ufsd-utils` (see `docs/disk-setup.md`). UFSD opens it via
DYNALLOC and fails to start if it is missing; it does **not** allocate or format
disks itself. The root disk is mounted read-write only briefly during startup so
the configured mount points can be created as directories, then flipped to
read-only for all clients. It provides the top-level namespace (`/wwwroot`,
`/u`, `/tmp` are mount points on the root disk).

### 8.3 Mount Namespace

Each BDAM dataset is mounted on a path in a unified directory tree:

```
/                        UFSD.ROOT             RO   (root filesystem)
/wwwroot                 HTTPD.WEBROOT         RO   (read-only web content)
/u/ibmuser               IBMUSER.UFSHOME       RW   OWNER(IBMUSER)
/u/mvsce01               MVSCE01.UFSHOME       RW   OWNER(MVSCE01)
/u/mvsce02               MVSCE02.UFSHOME       RW   OWNER(MVSCE02)
/tmp                     UFSD.SCRATCH          RW   (any authenticated user)
```

Mount points must exist as directories on the parent filesystem before
the child filesystem is mounted. UFSD creates them on the root disk
automatically when processing MOUNT statements.

### 8.4 Access Control

Three levels, applied in order:

**Level 1: Mount mode (RO/RW).** Per-disk flag from Parmlib or MODIFY MOUNT.
Read-only mounts reject all write operations (FOPEN write, FWRITE, MKDIR,
RMDIR, REMOVE) with `UFSD_RC_ROFS`.

**Level 2: Owner check.** If the mount has an OWNER, only sessions whose
ACEE userid matches the OWNER (or a future admin group) may write. Other
sessions get `UFSD_RC_EACCES`. Mounts without OWNER allow any authenticated
user to write (if MODE=RW).

**Level 3: RACF/RAKF integration.** Deferred to a future phase. Would use
RACHECK per operation. Not needed for current use cases.

The check is applied in `do_fopen` (write mode), `do_mkdir`, `do_rmdir`,
`do_remove`, and `do_fwrite` — five call sites, one helper function:

```c
int ufsd_check_write(UFSD_DISK *disk, UFSD_SESSION *sess);
/* Returns UFSD_RC_OK, UFSD_RC_ROFS, or UFSD_RC_EACCES */
```

### 8.5 Client Responsibility

UFSD provides the namespace and access control. Application-level routing
is the client's job:

- **HTTPD:** Configures `DOCROOT=/wwwroot`, virtual hosts via `VHOST ... DOCROOT=/sites/xxx`,
  user directories via `USERDIR=/u/*/public_html`. Pure URL-to-path mapping.
- **FTPD:** Sets CWD to user home `/u/USERNAME` on login. Anonymous users
  get CWD `/ftp/pub` with chroot (FTPD prevents `..` above chroot).
- **TSO/Batch:** Opens UFSD session, navigates freely within permitted mounts.

### 8.6 Dynamic Mounts

Mounts can be added at runtime without restart:

```
/F UFSD,MOUNT DSN=PROJECT.DATA,PATH=/proj,MODE=RW
/F UFSD,UNMOUNT PATH=/proj
```

Dynamic mounts are not persisted — they are lost on UFSD restart. To make
them permanent, add them to `UFSDPRMx`.

## 9. Operator Commands

Via `/F UFSD,<command>` using CIB/QEDIT:

| Command | Description |
|---------|-------------|
| `/F UFSD,MOUNT DSN=x,PATH=y[,MODE=RO\|RW][,OWNER=z]` | Mount BDAM dataset on path |
| `/F UFSD,UNMOUNT PATH=y` | Unmount path |
| `/F UFSD,STATS` | Statistics (requests, errors, posts_saved, inflight, free counts) |
| `/F UFSD,SESSIONS` | List active sessions |
| `/F UFSD,SESSIONS PRUNE` | Release sessions whose owner is gone (address space or job ended) |
| `/F UFSD,TRACE ON\|OFF\|DUMP` | Control trace ring buffer |
| `/F UFSD,REBUILD` | Force free block + inode cache rebuild |
| `/F UFSD,HELP` | List available MODIFY commands |
| `/F UFSD,SHUTDOWN` | Orderly shutdown |
| `/P UFSD` | Standard MVS STOP |

### 9.1 Shutdown and Quiesce (Issues #30/#39)

All shutdown paths route through `ufsd_shutdown(ufsd, mode)`. The core hazard
it addresses: an SSI client executes `ufsdssir` *in its own address space* out
of the CSA-resident router module, so freeing that module or the CSA pools while
a client is still inside them faults (S0C4) in the client — the exact abend this
mechanism prevents.

**Modes:**

| Mode | Trigger | Action |
|------|---------|--------|
| `UFSD_SHUT_NORMAL` | Clean `/P`, `SHUTDOWN`, or startup failure | Null SSVT entry, clear `ANCHOR_ACTIVE`, **drain** in-flight clients, then free the CSA. |
| `UFSD_SHUT_ABEND` | ESTAE recovery | Null SSVT entry + clear `ANCHOR_ACTIVE` only. No drain (STIMER under RTM is unsafe) and no CSA free — UFSDCLNP reclaims on the next start. |

**In-flight counter (`anchor->inflight`).** The router `__uinc`s it right after
the free-pool pop (in the entry key-0 window) and `__udec`s it on every exit
path, always last — after all other CSA writes. A drain therefore observes a
client gone only once it has finished touching CSA. `inflight` is appended at
the end of `UFSD_ANCHOR` so the field offsets shared with UFSDSSIR/UFSDCLNP are
unchanged, but all three load modules must still be rebuilt and deployed
together.

**Teardown order (identical in `ufsd_shutdown` NORMAL and in UFSDCLNP):**

1. **Null the SSVT function entry** (`ssvt_reset` + `ssvt_funcmap`). Until this
   store, `iefssreq` keeps dispatching new clients into UFSDSSIR — clearing
   `ANCHOR_ACTIVE` alone does not stop that; only nulling the entry does. The
   anchor eye catcher and router module are left present so parked clients can
   still bail cleanly.
2. **Clear `UFSD_ANCHOR_ACTIVE`.** A client parked in the 5 s timed WAIT bails
   `UFSD_RC_CORRUPT` on its next timeout, decrementing `inflight` on the way out.
3. **Drain** (`ufsd_drain`): poll `inflight` to zero — `UFSD_DRAIN_POLL`
   (0.10 s per poll), `UFSD_DRAIN_MAX` (10.00 s ceiling), `UFSD_DRAIN_SETTLE`
   (0.20 s re-check after it first reads zero, to catch a racing entry/exit). In
   the STC a drain timeout means **retain CSA** (warn, free nothing). UFSDCLNP
   runs the same drain with a 12.00 s ceiling but, as the last-resort recovery
   tool, frees anyway after warning — it has no fallback but an IPL.
4. **Free** in order: deregister the SSCT (which frees the SSVT), unload the
   router module, then the session/global-file tables, the pools, and finally
   the anchor (eye catcher cleared before the FREEMAIN).

Quiescing is driven by the actual `inflight` count rather than a fixed sleep, so
a clean `/P` with no clients in flight completes in a fraction of a second.

## 10. Client Library (libufs)

`client/libufs.c` — ~36 functions providing POSIX-like API over UFSD IPC:

- **Session:** `ufs_sys_new`, `ufs_sys_term`, `ufs_signon`, `ufs_signoff`, `ufs_setuser`
- **File I/O:** `ufs_fopen`, `ufs_fclose`, `ufs_fread`, `ufs_fwrite`, `ufs_fgetc`, `ufs_fputc`, `ufs_fputs`, `ufs_fgets`, `ufs_fseek`, `ufs_feof`, `ufs_ferror`
- **Directory:** `ufs_mkdir`, `ufs_rmdir`, `ufs_chgdir`, `ufs_remove`, `ufs_get_cwd`, `ufs_diropen`, `ufs_dirread`, `ufs_dirclose`
- **Directory-relative (ufsd#645):** `ufs_ldiropen`, `ufs_diropenat`, `ufs_removeat`, `ufs_rmdirat`. The `...at` requests carry the directory fd in one byte and one name; the server resolves the name with `ufsd_resolve`, started at the directory of the handle
- **Optimizations:** 4K read-ahead + 4K write-behind buffers (~8K per file handle), 4K CSA buffer pool path for large reads/writes

## 11. Source Modules

| Module | File | Lines | Description |
|--------|------|-------|-------------|
| UFSD | `src/ufsd.c` | 444 | STC main, main loop, ESTAE, shutdown/quiesce |
| UFSD#CMD | `src/ufsd#cmd.c` | 357 | MODIFY command parser |
| UFSD#CFG | `src/ufsd#cfg.c` | 245 | PARMLIB (UFSDPRMx) configuration parser |
| UFSD#CSA | `src/ufsd#csa.c` | 225 | CSA allocation, request pool |
| UFSD#BUF | `src/ufsd#buf.c` | 53 | 4K buffer pool alloc/free (CDS lock-free) |
| UFSD#POL | `src/ufsd#pol.c` | 73 | Pool pop/push core on a head + tag (portable, host-tested) |
| UFSD#CDS | `src/ufsd#cds.c` | 40 | CDS step under the pool core |
| UFSD#SCT | `src/ufsd#sct.c` | 159 | SSCT/SSVT registration |
| UFSD#SSI | `src/ufsd#ssi.c` | 436 | SSI thin router |
| UFSD#RQ | `src/ufsd#rq.c`, `src/ufsd#rqc.c` | 109 | Request queue: client push, server pop, the CS (portable, host-tested) |
| UFSD#QUE | `src/ufsd#que.c` | 274 | Dequeue, dispatch routing |
| UFSD#SES | `src/ufsd#ses.c` | 434 | Session management |
| UFSD#INI | `src/ufsd#ini.c` | 747 | Disk init (DYNALLOC, BDAM open, mount) |
| UFSD#BLK | `src/ufsd#blk.c` | 80 | BDAM block read/write |
| UFSD#SBL | `src/ufsd#sbl.c` | 486 | Superblock, alloc, chain/inode/bitmap refill |
| UFSD#INO | `src/ufsd#ino.c` | 85 | Inode I/O |
| UFSD#DIR | `src/ufsd#dir.c` | 326 | Directory lookup/add/remove |
| UFSD#FIL | `src/ufsd#fil.c` | 1464 | File operation dispatch |
| UFSD#GFT | `src/ufsd#gft.c` | 119 | Global File Table |
| UFSD#TRC | `src/ufsd#trc.c` | 109 | Trace ring buffer |
| UFSDCLNP | `src/ufsdclnp.c` | 198 | Emergency cleanup + quiesce (no-IPL recovery) |
| LIBUFS | `client/libufs.c` | 1010 | Client stub library |
| **Total** | | **7276** | Server + client (excl. test programs) |

Test program: `client/libufstst.c` (345) — sole regression tool (`ufsdping` and `ufsdtst` removed, see AP-4a #7).

## 12. Known Limitations

### 12.1 Active — Must Fix

| # | Issue | Impact | Effort |
|---|-------|--------|--------|
| 1 | **Freeblock cache overflow** on mass delete | `blk_free_all` on a file with indirect block (up to 1040 blocks) leaks blocks beyond cache[51]. Lost until REBUILD/remount. | Medium — write chain-block on overflow (inverse of chain_refill) |
| 2 | **Freeinode cache overflow** | Same for inode cache[64], but less likely (rarely 64+ deletes in one operation). | Low — same pattern as #1 |

### 12.2 Accepted — Current Design

| # | Limitation | Notes |
|---|-----------|-------|
| 3 | Single-threaded dispatch | Slow BDAM I/O blocks all clients. Acceptable for single-user/low-load. Phase 4. |
| 4 | No triple indirect blocks | Double indirect since 2.0.0 (#211): max file 4 GB − 1 at 4096-byte blocks (4.06 MB before). The 32-bit `filesize` caps it. |
| 5 | No RACF per-operation checking | Access control via mount-mode + owner check. Full RACHECK deferred. |
| 6 | No NLST in FTPD | Not in reference implementation either. |
| 7 | Directory lookup is linear | Since 2.0.0 (#211) a directory uses the block map of a file (direct, single and double indirect), so it is no longer limited to 1024 entries at 4096; DIRREAD starts at the block of the position. Lookup, add and remove still walk the blocks from the first one. |

## 13. Companion Projects

| Project | Language | Purpose |
|---------|----------|---------|
| `mvslovers/ufsd` | C / HLASM | Server + client (this project) |
| `mvslovers/ufsd-utils` | Go | Host-side CLI: create, info, ls, cp, cat, mkdir |
| `mvslovers/ufs370` | C | Original UFS370 library (maintenance mode) |
| `mvslovers/ufs370-tools` | C | MVS-side FORMAT tool (may merge into ufsd) |

## 14. Phase Plan

| Phase | Status | Scope | Key Deliverables |
|-------|--------|-------|------------------|
| **1** | ✅ Done | STC + CSA + File Ops | STC skeleton, SSCT, CSA queue, SSI router, sessions, fd_table, all file ops (FOPEN–REMOVE), trace, MODIFY, ESTAE |
| **2** | ✅ Done | Client Stubs + Integration | libufs (~30 functions), HTTPD/FTPD integration, MOUNT/UNMOUNT, diropen/dirread/dirclose, GETCWD |
| **2a** | ✅ Done | Post-PoC Hardening | FWRITE 4K, timestamps, POST bundling, CS buf pool, write-behind, chain/inode refill, path validation, UFSDCLNP |
| **3** | ✅ Done | Config + Mount Model | Parmlib, DYNALLOC, root-disk RO, mount traversal, check_write, ufs_setuser, SYNAD, superblock validation, S99 decode |
| **4a** | ✅ Done | Beta Readiness | SSI timed WAIT, SB writeback, logging cleanup, session PRUNE, ufs_stat, RC fixes, ufsdrc.h, README |
| **4b** | 🔲 Open | Beta Remaining | /F UFSD,CREATE, nested mount fix, UFSDCLNP separate proc (ESTAE cleanup done: structured `UFSD_SHUT_ABEND` quiesce + `inflight` drain, issues #30/#39) |
| **5** | 🔲 Future | Multi-Worker | Pre-ATTACHed worker pool, inode/dir locking, SSI to LPA |
| **6** | 🔲 Future | Extensions | VFS abstraction, double indirect, full RACF, pager/cache, ufsd-utils fsck |

## 15. Test Infrastructure

- **FTP Test Suite v4:** 15 test cases, 46 assertions. Covers timestamps, data integrity, chain-refill, edge sizes, mass upload, path validation, error handling, performance. (`ufsd-ftp-test.sh`)
- **HTTP Test:** TTFB + total time comparison vs. reference.
- **LIBUFTST:** libufs API regression test (sole remaining test tool, replaces ufsdtst/ufsdping).
- **ufsd-utils:** Host-side image inspection and verification.
