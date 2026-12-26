*---------------------------------------------------------------------*
* UFSDSVC -- the UFSD request transport: a type 3 SVC routine in CSA.
*
* Entered by the SVC first-level handler: R1 = the caller's parameter
* list (UFSCALL, include/ufsd.h), R6 = entry point, R7 = caller ASCB,
* R14 = return address. Supervisor state, PSW key 0, in the CALLER's
* address space and task. No C runtime, no writable static: the only
* word it is given is the anchor address at entry + 4, patched by UFSD
* after the module is loaded (UFSD#SVC).
*
* What it does, in order (plan-2.0 C.2):
*   1. Before it takes anything: TPROTs the parameter list for a STORE
*      in the caller's key, reads func, data_len, buf_ptr and buf_len
*      out of it with MVCK (the one reading of each that is trusted
*      below), checks the lengths (data_len at most 256, buf_len at
*      most 4096) and TPROTs buf_ptr (FREAD: store, FWRITE: fetch).
*      A range the caller's key refuses is touched in the caller's key
*      (see TOUCH), which is the 0C4 in the caller's own task, with
*      nothing claimed. A range that is only not in real storage is
*      made present by the same touch and then passes.
*   1b. Finds out WHO is calling (plan-2.0 C.3), still before anything
*      is claimed: authorized (the SVC was issued in supervisor state
*      or with a PSW key 0 to 7, or the job step is APF authorized,
*      JSCBAUTH) or not; and, for a caller that is not, the user id of
*      the ACEE of its address space (ASCB, ASXB, ASXBSENV). An
*      authorized caller's ACEE is not read: ASXBSENV is one slot that
*      every task of an authorized server may swap, and this routine
*      must not follow a pointer a second task can free. MVS 3.8j has
*      no TCBSENV (its TCB ends at X'128'), so the task has no ACEE of
*      its own to look at first. Both go into the block as the
*      routine's own stamp; the caller supplies none of it.
*   1c. Puts a recovery exit (ESTAE, TERM=YES) under this SVRB, before
*      anything is claimed (#307): see "When the caller does not come
*      back" below.
*   2. Counts itself in (inflight), pops a request block from the pool
*      and copies the rest of the parameter list into it with MVCK in
*      the caller's key -- never a key 0 fetch of a caller address.
*      FWRITE: copies the caller's buffer into a pool buffer.
*   3. Queues the block, looks at ACTIVE once more (off: takes the call
*      back and returns, unless a wake or an answer has the block),
*      posts the server if the queue was empty, and WAITs on the ECB
*      inside the block (CSA: a caller-supplied ECB would be a key 0
*      store at an address the caller picks).
*   4. Copies the answer back to the caller's storage under SPKA with
*      the caller's key; gives the block back; counts itself out; takes
*      the recovery exit away again, on every way out.
*
* R15 on return: 0 = the server answered (rc in the parameter list is
* its), else UFSD_RC_CORRUPT (no server / going away), UFSD_RC_NOREQ
* (no free block, or no storage for the recovery exit) or
* UFSD_RC_INVALID (eye, length or range);
* R0, R1 = 0.
*
* When the caller does not come back (#307): its job is cancelled, its
* subtask is DETACHed, or the routine takes a program check (a second
* task freed the storage of the call). The exit ESTEXIT gives back what
* the call holds and percolates, so the caller keeps its abend. It is
* told what that is by one word (RBXHELD), and every claim and release
* changes the word together with the pool under the LOCAL lock: a
* CANCEL or a DETACH needs that lock to abnormally end a task, so it
* cannot come between the two. A block the server still has is not
* given back here but handed over to it (UFSREQ_S_ABANDONED, and
* UFSREQ_S_ORPHANED for an answer whose POST is still on its way).
*
* The layouts mirror include/ufsd.h; UFSD#SVC asserts every offset
* below at compile time and tools/check-svc-mirror.py compares them.
*---------------------------------------------------------------------*
UFSDSVC  CSECT
R0       EQU   0
R1       EQU   1
R2       EQU   2
R3       EQU   3
R4       EQU   4
R5       EQU   5
R6       EQU   6
R7       EQU   7
R8       EQU   8
R9       EQU   9
R10      EQU   10
R11      EQU   11
R12      EQU   12
R13      EQU   13
R14      EQU   14
R15      EQU   15
*---------------------------------------------------------------------*
* UFSD_ANCHOR
ANCEYE   EQU   0
ANCVER   EQU   8
ANCFLAG  EQU   12
ANCSECB  EQU   16                  server_ecb
ANCRQHD  EQU   20                  req_head
ANCFREEC EQU   32                  free_count
ANCBUFC  EQU   44                  buf_count
ANCPOSTS EQU   88                  stat_posts_saved
ANCSASCB EQU   120                 server_ascb
ANCINFL  EQU   128                 inflight
ANCRQPL  EQU   136                 req_pool
ANCBFPL  EQU   144                 buf_pool
ANCV     EQU   3                   UFSD_ANCHOR_VERSION

* UFSREQ, 336 bytes
REQNEXT  EQU   8
REQECBP  EQU   12
REQASCB  EQU   16
REQFUNC  EQU   20
REQTOKEN EQU   24
REQASID  EQU   28
REQJOBID EQU   32
REQRC    EQU   40
REQERRNO EQU   44
REQDLEN  EQU   48
REQBUF   EQU   52
REQDATA  EQU   56
REQECB   EQU   312
REQSTATE EQU   316
REQUSER  EQU   320                 client_user, CL8
REQCFLG  EQU   328                 client_flags
REQPDUE  EQU   332                 post_due, the server's; 0 here

* UFSBUF: chain word, then 4096 bytes
BUFDATA  EQU   4

* UFSCALL, 288 bytes
PLEYE    EQU   0
PLFUNC   EQU   4
PLTOKEN  EQU   8
PLRC     EQU   12
PLDLEN   EQU   20
PLDATA   EQU   24
PLBUFP   EQU   280
PLLEN    EQU   288

* client_flags: the high byte of UFSREQ_CF_AUTH (X'80000000')
CFAUTH   EQU   X'80'

* request states, UFSREQ_S_*
SPARKED  EQU   1
SDONE    EQU   2
SSTOP    EQU   3
SABAND   EQU   4
SORPHAN  EQU   5

* function codes, UFSREQ_SESS_OPEN, UFSREQ_FREAD and UFSREQ_FWRITE
FSOPEN   EQU   X'10'
FFREAD   EQU   X'22'
FFWRITE  EQU   X'23'

* return codes, ufsdrc.h
RCNOREQ  EQU   4
RCDOWN   EQU   8
RCINV    EQU   20

DATAMAX  EQU   256
BUFMAX   EQU   4096
PIECE    EQU   255                 largest MVCK

* MVS control blocks
TCBRBP   EQU   0                   TCB+0 -> current SVRB
TCBPKF   EQU   28                  TCB+X'1C' -> task storage key
ASCBASID EQU   36                  ASCB+X'24'
TCBJSCB  EQU   180                 TCB+X'B4' -> JSCB, 24 bits
JSCBSSIB EQU   316                 JSCB+X'13C' -> SSIB
JSCBACT  EQU   348                 JSCB+X'15C' -> the active JSCB
SSIBJBID EQU   12                  SSIB+X'0C' JES job id, CL8
RBEXSAVE EQU   96                  SVRB+X'60', 48 bytes (IHARB)
RBOPSW   EQU   16                  RB+X'10', the PSW it was left with
RBLINK   EQU   28                  RB+X'1C', the RB it was called from
JSCBOPTS EQU   236                 JSCB+X'EC'
JSCBAUTH EQU   X'01'               the step is authorized
ASCBASXB EQU   108                 ASCB+X'6C'
ASXBSENV EQU   200                 ASXB+X'C8' -> the ACEE
ACEEUSRL EQU   20                  ACEE+X'14', length of the user id
ACEEUSRI EQU   21                  ACEE+X'15', the user id, 8 bytes

* What is kept in the SVRB extended save area (12 words)
RBXR2    EQU   4                   saved around the POST
RBXR6    EQU   8
RBXR8    EQU   12
RBXR7    EQU   16
RBXKEY   EQU   20                  the caller's key
RBXBUFP  EQU   24                  buf_ptr, 0 = none
RBXBUFL  EQU   28                  buf_len
RBXFUNC  EQU   32                  func, as read before the claim
RBXDLEN  EQU   36                  data_len, likewise
RBXRET   EQU   40                  the return address, R14 at entry
* What this call holds, for the recovery exit: 0 = nothing, else
* HELDCNT (it is counted in inflight), plus the address of the request
* block once one is popped. A pool buffer is found in the block.
RBXHELD  EQU   44
HELDCNT  EQU   X'80'               high byte of RBXHELD
* The first four words have several lives, one after the other: the
* eye catcher, then the list of ESTAE, then who the caller is until the
* request block takes it, then the registers of the POST, and last the
* length of the answer.
RBXTMP   EQU   0
RBXUSER  EQU   0                   the ACEE user id, 8 bytes
RBXAUTH  EQU   8                   the caller is authorized, X'80'
* The same words in the recovery exit, when the routine is over
XR14     EQU   0
XSAVE    EQU   4                   RTM's save area, 0 = no SDWA
XR2      EQU   8
XR6      EQU   12
* CVT0PT01 (CVT+X'98') comes from the CVT mapping macro at the end of
* this file; an EQU of it here collides with the macro's own symbol.
*---------------------------------------------------------------------*
         USING UFSDSVC,R6
         B     SVCGO               skip the patched anchor pointer
SVCANCH  DC    A(0)                +4: anchor address, patched by UFSD

SVCGO    DS    0H
         LR    R8,R1               caller's parameter list
         SLR   R10,R10
         L     R10,PSATOLD-FLC(,R10)   caller TCB
         SLR   R9,R9
         IC    R9,TCBPKF(,R10)     caller key, bits 24-27
* R14 goes away first: SETLOCK and ESTAE use it.
         BAL   R15,GETRBX
         ST    R14,RBXRET(,R13)
         SLR   R3,R3
         ST    R3,RBXHELD(,R13)    nothing claimed
*---------------------------------------------------------------------*
* BEFORE anything is claimed: look at what the caller handed over. A
* refusal now costs nothing, and the 0C4 of a pointer the caller's key
* may not store into lands in the caller's task with nothing to leak.
*
* The parameter list is read AND written, so a store must be permitted.
         LR    R4,R8
         LA    R11,PLLEN-1(,R8)
         SLR   R12,R12               store
         BAL   R15,CHKRNG
         LTR   R1,R1
         BNZ   INVNC
*
* What this routine is going to decide on, read once, in the caller's
* key, into this SVRB's own storage: the caller can change the list
* afterwards, but not these copies.
         BAL   R15,GETRBX            R13 = our SVRB extended save area
         ST    R9,RBXKEY(,R13)
         LA    R1,4
         LA    R4,RBXTMP(,R13)
         LA    R5,PLEYE(,R8)
         MVCK  0(R1,R4),0(R5),R9
         CLC   RBXTMP(4,R13),=C'UFSC'
         BNE   INVNC
         LA    R1,4
         LA    R4,RBXFUNC(,R13)
         LA    R5,PLFUNC(,R8)
         MVCK  0(R1,R4),0(R5),R9
         LA    R1,4
         LA    R4,RBXDLEN(,R13)
         LA    R5,PLDLEN(,R8)
         MVCK  0(R1,R4),0(R5),R9
         LA    R1,8
         LA    R4,RBXBUFP(,R13)
         LA    R5,PLBUFP(,R8)
         MVCK  0(R1,R4),0(R5),R9     buf_ptr and buf_len
         L     R0,RBXDLEN(,R13)
         CL    R0,=A(DATAMAX)
         BH    INVNC
*
* buf_ptr means something for FREAD (a store target) and FWRITE (a
* source) only; for any other function it is dropped.
         L     R3,RBXFUNC(,R13)
         SLR   R12,R12
         C     R3,=A(FFREAD)
         BE    BUFCHK
         LA    R12,1
         C     R3,=A(FFWRITE)
         BE    BUFCHK
         B     NOBUF
BUFCHK   L     R4,RBXBUFP(,R13)
         L     R10,RBXBUFL(,R13)
         LTR   R4,R4
         BZ    NOBUF
         LTR   R10,R10
         BZ    NOBUF
         CL    R10,=A(BUFMAX)
         BH    INVNC
         LR    R11,R4
         ALR   R11,R10
         BCTR  R11,0                 last byte of the buffer
         BAL   R15,CHKRNG
         LTR   R1,R1
         BNZ   INVNC
         B     BUFOK
NOBUF    BAL   R15,GETRBX
         SLR   R3,R3
         ST    R3,RBXBUFP(,R13)
         ST    R3,RBXBUFL(,R13)
BUFOK    DS    0H
*---------------------------------------------------------------------*
* The recovery exit, before anything is claimed. The SCB belongs to
* this SVRB; ESTAE 0 takes it away again on every way out (OUTE). TERM=
* YES is what runs it for a CANCEL, a time limit and a DETACH. Without
* storage for it there is no call: a call that cannot be recovered is
* the leak this is here to close.
         BAL   R15,GETRBX
         MVC   RBXTMP(16,R13),ESTLIST
         LA    R2,ESTEXIT
         LR    R3,R13              PARAM= this save area
         LA    R4,RBXTMP(,R13)
         ESTAE (2),CT,PARAM=(3),PURGE=NONE,ASYNCH=YES,TERM=YES,        X
               MF=(E,(4))
         LTR   R15,R15
         BNZ   NOEXIT
*---------------------------------------------------------------------*
* WHO is calling. Nothing is claimed yet and no caller storage is
* touched: the pointers followed are the system's own control blocks of
* the caller's task and address space.
         BAL   R15,GETRBX
         XC    RBXUSER(12,R13),RBXUSER(R13)   no user, not authorized
         SLR   R10,R10
         L     R10,PSATOLD-FLC(,R10)     caller TCB
* The PSW the SVC was issued with is in the RB of the program that
* issued it (RBOPSW of the RB our SVRB links back to), not in our SVRB.
         L     R11,TCBRBP(,R10)      our SVRB
         L     R11,RBLINK(,R11)      the RB the SVC was issued from
         N     R11,=X'00FFFFFF'
         BZ    NOPSW                 none: judged by the step
         TM    RBOPSW+1(R11),X'01'   problem state at the SVC?
         BZ    AUTHYES               supervisor state
         TM    RBOPSW+1(R11),X'80'   PSW key 0 to 7?
         BZ    AUTHYES
* TCBJSCB and JSCBACT are the same JSCB on every path measured (batch,
* batch under IKJEFT01, TSO); either one answers. JSCBAUTH belongs to
* the job step, not to the task, so what is read is the step's.
NOPSW    L     R4,TCBJSCB(,R10)
         N     R4,=X'00FFFFFF'
         BZ    NOTAUTH
         TM    JSCBOPTS(R4),JSCBAUTH the job step is authorized?
         BO    AUTHYES
         L     R5,JSCBACT(,R4)
         N     R5,=X'00FFFFFF'
         BZ    NOTAUTH
         TM    JSCBOPTS(R5),JSCBAUTH the active step
         BNO   NOTAUTH
AUTHYES  OI    RBXAUTH(R13),CFAUTH
         B     IDDONE
* Not authorized: the user id of the ACEE of the address space. Every
* pointer is checked; anything that is not what it should be leaves no
* user id, which the server maps to nobody.
NOTAUTH  L     R4,ASCBASXB(,R7)      caller ASCB -> ASXB
         N     R4,=X'00FFFFFF'
         BZ    IDDONE
         L     R5,ASXBSENV(,R4)      -> ACEE
         N     R5,=X'00FFFFFF'
         BZ    IDDONE
         CLC   0(4,R5),=C'ACEE'
         BNE   IDDONE
         SLR   R1,R1
         IC    R1,ACEEUSRL(,R5)
         LTR   R1,R1
         BZ    IDDONE
         C     R1,=A(8)
         BH    IDDONE
         LA    R4,RBXUSER(,R13)
         MVI   0(R4),C' '
         MVC   1(7,R4),0(R4)         blank padded
         BCTR  R1,0
         EX    R1,MVCUSER
         B     IDDONE
MVCUSER  MVC   0(0,R4),ACEEUSRI(R5)
IDDONE   DS    0H
*---------------------------------------------------------------------*
* The anchor. No caller storage is touched.
         L     R2,SVCANCH
         LTR   R2,R2
         BZ    DOWN
         CLC   ANCEYE(8,R2),=CL8'UFSDANCR'
         BNE   DOWN
         L     R4,ANCVER(,R2)
         C     R4,=A(ANCV)
         BNE   DOWN
* Count this call in before anything is claimed. The stop clears
* ACTIVE, wakes the parked callers and drains this count before it
* frees CSA.
         BAL   R10,LOCK
         LA    R1,ANCINFL(,R2)
         BAL   R15,UINC
         BAL   R15,GETRBX
         MVI   RBXHELD(R13),HELDCNT
         BAL   R10,UNLOCK
         TM    ANCFLAG(R2),X'80'
         BNO   DOWNDEC
*---------------------------------------------------------------------*
* One request block.
         BAL   R10,LOCK
         BAL   R15,POPREQ
         LTR   R4,R4
         BZ    NOREQL
         LR    R3,R7                 the caller's ASCB
         LR    R7,R4                 the block
         LA    R1,ANCFREEC(,R2)
         BAL   R15,UDEC
         SLR   R4,R4                 nothing in it yet, then it is ours
         ST    R4,REQBUF(,R7)
         ST    R4,REQSTATE(,R7)
         BAL   R15,GETRBX
         ST    R7,RBXHELD(,R13)
         MVI   RBXHELD(R13),HELDCNT
         BAL   R10,UNLOCK
         ST    R3,REQASCB(,R7)
         LH    R4,ASCBASID(,R3)
         N     R4,=X'0000FFFF'
         ST    R4,REQASID(,R7)
         LA    R4,REQECB(,R7)
         ST    R4,REQECBP(,R7)
         SLR   R4,R4
         ST    R4,REQECB(,R7)
         ST    R4,REQRC(,R7)
         ST    R4,REQERRNO(,R7)
         XC    REQJOBID(8,R7),REQJOBID(R7)
         BAL   R15,GETRBX
         MVC   REQUSER(8,R7),RBXUSER(R13)   who the caller is
         MVC   REQCFLG(4,R7),RBXAUTH(R13)
         ST    R4,REQPDUE(,R7)
         L     R0,RBXFUNC(,R13)
         ST    R0,REQFUNC(,R7)
         L     R0,RBXDLEN(,R13)
         ST    R0,REQDLEN(,R7)
*---------------------------------------------------------------------*
* Every request carries the caller's JES job id (#228, #313): a batch
* job runs in the address space of its initiator, which outlives the
* job, so the ASCB cannot tell the server the job is gone and the job
* id can; the server compares it with the one the session was opened
* under. It is private storage of the caller (TCB, JSCB, SSIB: system
* control blocks the caller cannot move), readable here because this
* runs in the caller's address space. Every pointer is checked, and a
* missing link leaves the id zero: the server then judges by the ASCB
* and the CSCB alone.
         SLR   R4,R4
         L     R4,PSATOLD-FLC(,R4)       caller TCB
         L     R4,TCBJSCB(,R4)
         N     R4,=X'00FFFFFF'
         BZ    JOBDONE
         L     R5,JSCBACT(,R4)
         N     R5,=X'00FFFFFF'
         BZ    JOBSSIB
         LR    R4,R5                 the active JSCB
JOBSSIB  L     R4,JSCBSSIB(,R4)
         N     R4,=X'00FFFFFF'
         BZ    JOBDONE
         CLC   0(4,R4),=C'SSIB'
         BNE   JOBDONE
         MVC   REQJOBID(8,R7),SSIBJBID(R4)
JOBDONE  BAL   R15,GETRBX
         L     R0,RBXDLEN(,R13)
* the rest of the list, field by field, in the caller's key
         LA    R1,4
         LA    R4,REQTOKEN(,R7)
         LA    R5,PLTOKEN(,R8)
         MVCK  0(R1,R4),0(R5),R9
* a list shorter than fd and count leaves zeroes, not the last user's
         XC    REQDATA(8,R7),REQDATA(R7)
         LA    R4,REQDATA(,R7)
         LA    R5,PLDATA(,R8)
         BAL   R15,MOVIN             R0 = data_len, from above
*---------------------------------------------------------------------*
* FWRITE: the caller's buffer into a pool buffer. None free: the block
* goes on without one, and the server answers INVALID with a count of
* zero, which libufs takes as the cue to send the chunk inline.
         L     R3,REQFUNC(,R7)
         C     R3,=A(FFWRITE)
         BNE   QUEUE
         BAL   R15,GETRBX
         L     R0,RBXBUFL(,R13)
         LTR   R0,R0
         BZ    QUEUE                 no buffer was offered
         BAL   R10,LOCK
         BAL   R15,POPBUF
         LTR   R4,R4
         BZ    NOPOOL
         ST    R4,REQBUF(,R7)
         LA    R1,ANCBUFC(,R2)
         BAL   R15,UDEC
         BAL   R10,UNLOCK
         BAL   R15,GETRBX
         L     R0,RBXBUFL(,R13)
         ST    R0,REQDATA+4(,R7)     the count is what was moved
         LA    R3,8
         ST    R3,REQDLEN(,R7)       fd and count
         L     R4,REQBUF(,R7)
         LA    R4,BUFDATA(,R4)
         L     R5,RBXBUFP(,R13)
         BAL   R15,MOVIN
         B     QUEUE
NOPOOL   BAL   R10,UNLOCK
*---------------------------------------------------------------------*
* Publish and queue. The ECB is zero and the state is set before the
* block is visible to the server. One CS pushes it; only a push that
* found the queue empty posts the server, which looks at req_head
* again after it resets its own ECB.
* PARKED and on the queue, or neither: the exit hands a PARKED block to
* the server, which must be able to find it.
* ACTIVE is looked at a second time, after the push (#492). The stop
* and the ESTAE clear it and then walk the pool; a block that was not
* yet PARKED at that walk is not seen, and after an abend nothing walks
* again. The CS of the push serializes, so this read is not ahead of
* the store of PARKED, and UFSD#SVR serializes between the clear and
* the walk: at least one side sees the other. Flag off: a CS from
* PARKED to STOP takes the call back, and the block stays where it is,
* on the queue (queue and free pool chain through the same word). CS
* lost: the wake, or an answer, has the block and posts it, so WAIT.
* All under the one hold of the lock: a CANCEL between the CS and the
* count down would make the exit wait for a POST that nobody issues.
QUEUE    DS    0H
         BAL   R10,LOCK
         LA    R3,SPARKED
         ST    R3,REQSTATE(,R7)
         L     R3,ANCRQHD(,R2)
PUSHLP   ST    R3,REQNEXT(,R7)
         CS    R3,R7,ANCRQHD(R2)
         BNE   PUSHLP
PARKCHK  TM    ANCFLAG(R2),X'80'
         BO    PARKED
         LA    R4,SPARKED
         LA    R5,SSTOP
         CS    R4,R5,REQSTATE(R7)
         BE    TOOKBACK
         BAL   R10,UNLOCK
         B     WAITAGN               somebody posts it
TOOKBACK LA    R11,RCDOWN
         B     UNCOUNT               the lock is held
PARKED   BAL   R10,UNLOCK
         LTR   R3,R3
         BNZ   NOPOST
*---------------------------------------------------------------------*
* Cross-address-space branch POST of the server's ECB. R9, R14 survive
* it; the rest is saved in this invocation's SVRB extended save area.
         BAL   R15,GETRBX
         ST    R2,RBXR2(,R13)
         ST    R6,RBXR6(,R13)
         ST    R8,RBXR8(,R13)
         ST    R7,RBXR7(,R13)
         ST    R9,RBXKEY(,R13)
         LR    R9,R13
         LA    R11,ANCSECB(,R2)
         O     R11,=X'80000000'
         LA    R12,POSTERR
         L     R13,ANCSASCB(,R2)
* R10 is the completion code and required: X'40000000' is code 0 with
* the ECBKEY option off (its high bit would ask for it).
         L     R10,=X'40000000'
         SLR   R15,R15
         L     R15,16(,R15)          CVT
         L     R15,CVT0PT01-CVTMAP(,R15)
         BALR  R14,R15
POSTERR  DS    0H
* A failed POST changes nothing: the block is queued and the server
* looks at the queue whenever it wakes. Both ways in come here.
         L     R2,RBXR2(,R9)
         L     R6,RBXR6(,R9)
         L     R8,RBXR8(,R9)
         L     R7,RBXR7(,R9)
         L     R9,RBXKEY(,R9)
         B     WAITAGN
NOPOST   LA    R1,ANCPOSTS(,R2)
         BAL   R15,UINC
*---------------------------------------------------------------------*
* WAIT in supervisor state on the ECB in CSA. A wake-up with our own
* ECB not posted is not ours (a stale POST naming a purged SVRB of an
* earlier caller): the wait bit goes back to zero by CS and the WAIT
* is repeated.
WAITAGN  LA    R3,REQECB(,R7)
         WAIT  1,ECB=(R3)
WAKECHK  TM    REQECB(R7),X'40'
         BO    WAKEOWN
         L     R3,REQECB(,R7)
         SLR   R4,R4
         CS    R3,R4,REQECB(R7)
         BNE   WAKECHK
         B     WAITAGN
*---------------------------------------------------------------------*
* Woken. DONE: the server answered. Anything else (STOP) means the
* server is going away: the block may still sit on its queue, so it is
* NOT given back to the pool; only the count goes down.
WAKEOWN  L     R3,REQSTATE(,R7)
         C     R3,=A(SDONE)
         BNE   STOPPED
*---------------------------------------------------------------------*
* FREAD's data first: bytes read, cut to what the caller offered, from
* the pool buffer into buf_ptr in the caller's key, then the buffer
* goes back.
         BAL   R15,GETRBX
         L     R4,REQBUF(,R7)
         LTR   R4,R4
         BZ    ANSWER
         L     R5,RBXBUFP(,R13)
         LTR   R5,R5
         BZ    BUFBACK
         L     R0,REQDATA(,R7)       bytes read
         L     R3,RBXBUFL(,R13)
         CLR   R0,R3
         BNH   FRLEN
         LR    R0,R3
FRLEN    LA    R4,BUFDATA(,R4)
         LR    R3,R5                 destination
         LR    R5,R4                 source
         LR    R4,R3
         BAL   R15,MOVOUT
BUFBACK  BAL   R10,LOCK
         L     R4,REQBUF(,R7)
         BAL   R15,PUSHBUF
         LA    R1,ANCBUFC(,R2)
         BAL   R15,UINC
         SLR   R3,R3
         ST    R3,REQBUF(,R7)
         BAL   R10,UNLOCK
*---------------------------------------------------------------------*
* The answer into the parameter list: rc and errno, the length (cut to
* the inline size), the data.
ANSWER   L     R0,REQDLEN(,R7)
         CL    R0,=A(DATAMAX)
         BNH   ANSLEN
         LA    R0,DATAMAX
ANSLEN   BAL   R15,GETRBX
         ST    R0,RBXTMP(,R13)       the length, as a word to copy
         LA    R4,PLRC(,R8)
         LA    R5,REQRC(,R7)
         LA    R0,8
         BAL   R15,MOVOUT
         BAL   R15,GETRBX
         LA    R4,PLDLEN(,R8)
         LA    R5,RBXTMP(,R13)
         LA    R0,4
         BAL   R15,MOVOUT
         BAL   R15,GETRBX
         L     R0,RBXTMP(,R13)
         LA    R4,PLDATA(,R8)
         LA    R5,REQDATA(,R7)
         BAL   R15,MOVOUT
         SLR   R11,R11               R15 = 0: answered
*---------------------------------------------------------------------*
* RELSE: the pool buffer (if any) and the block back to their pools,
* then the count down, all in one hold of the lock.
RELSE    BAL   R10,LOCK
         L     R4,REQBUF(,R7)
         LTR   R4,R4
         BZ    RLBLK
         BAL   R15,PUSHBUF
         LA    R1,ANCBUFC(,R2)
         BAL   R15,UINC
RLBLK    SLR   R3,R3
         ST    R3,REQBUF(,R7)
* The block goes back only while it is still the answered one. A stop
* that found the POST of the answer missing has claimed it (STOP) and
* posts it; it stays, so that no POST can reach a next owner.
         LA    R3,SDONE
         SLR   R4,R4
         CS    R3,R4,REQSTATE(R7)
         BNE   UNCOUNT
         LR    R4,R7
         BAL   R15,PUSHREQ
         LA    R1,ANCFREEC(,R2)
         BAL   R15,UINC
         B     UNCOUNT               the count goes down last
*---------------------------------------------------------------------*
* Exits. R11 carries the return code. UNCOUNT: the lock is held.
STOPPED  LA    R11,RCDOWN            the block stays, the server has it
         B     DOWNCNT
INVNC    LA    R11,RCINV             nothing claimed, no exit set yet
         B     OUT
NOEXIT   LA    R11,RCNOREQ           likewise
         B     OUT
NOREQL   LA    R11,RCNOREQ
         B     UNCOUNT
DOWNDEC  LA    R11,RCDOWN
DOWNCNT  BAL   R10,LOCK
UNCOUNT  LA    R1,ANCINFL(,R2)
         BAL   R15,UDEC
         BAL   R15,GETRBX
         SLR   R3,R3
         ST    R3,RBXHELD(,R13)
         BAL   R10,UNLOCK
         B     OUTE
DOWN     LA    R11,RCDOWN
* The return code of ESTAE 0 is not looked at: the call is over, the
* caller gets its result, and there is nothing here to repair.
OUTE     ESTAE 0
OUT      BAL   R15,GETRBX
         L     R14,RBXRET(,R13)
         LR    R15,R11
         SLR   R0,R0
         SLR   R1,R1
         BR    R14
*---------------------------------------------------------------------*
* The LOCAL lock of the caller's address space. It is what a CANCEL or
* a DETACH needs to abnormally end a task, so between LOCK and UNLOCK a
* claim and the note of it are one step. No SVC is issued and no
* storage of the caller is touched in between. Link R10. Clobbers R0,
* R1, R14, R15.
LOCK     SETLOCK OBTAIN,TYPE=LOCAL,MODE=UNCOND,REGS=USE,RELATED=UNLOCK
         BR    R10
UNLOCK   SETLOCK RELEASE,TYPE=LOCAL,REGS=USE,RELATED=LOCK
         BR    R10
*---------------------------------------------------------------------*
* ESTEXIT: the recovery exit, entered by RTM when the task ends while
* this invocation of the routine is under it: a CANCEL, a time limit, a
* DETACH, a program check. Supervisor state, the task of the call. It
* needs no SDWA (R0 = 12: none, and R2 is the PARAM address), it does
* not retry and it does not wait, so a CANCEL is not held up by a
* server that is slow or gone. It always percolates.
ESTEXIT  DS    0H
         USING ESTEXIT,R15
         CH    R0,EXNOWA             no SDWA?
         BE    EXNOSDWA
         STM   R14,R12,12(R13)       RTM's save area
         LR    R4,R13
         L     R5,0(,R1)             SDWAPARM, the PARAM address
         B     EXBASE
EXNOSDWA SLR   R4,R4
         LR    R5,R2                 the PARAM address
EXBASE   LR    R6,R15
         S     R6,EXOFF              the routine's base
         B     EXGO
EXOFF    DC    A(ESTEXIT-UFSDSVC)
EXNOWA   DC    H'12'
         DROP  R15
EXGO     DS    0H
         SPKA  0                     the fault may have been under SPKA
         LR    R13,R5                the save area of the dead call
         ST    R14,XR14(,R13)
         ST    R4,XSAVE(,R13)
         SLR   R8,R8                 1 = post the server
         L     R2,SVCANCH
         L     R7,RBXHELD(,R13)
         LTR   R7,R7
         BZ    EXRET                 nothing held
         BAL   R10,LOCK
         N     R7,=X'00FFFFFF'
         BZ    EXCNT                 counted, no block yet
EXSTATE  L     R3,REQSTATE(,R7)
         LTR   R3,R3
         BZ    EXFREE                popped and not queued: it is ours
         C     R3,=A(SDONE)
         BE    EXDONE
         C     R3,=A(SPARKED)
         BE    EXPARKED
* STOP: the server is going and posts this caller. With that POST here
* the count comes down. Still on its way: a stop that saw the count
* gone would free the CSA under the POST, so the block becomes
* ORPHANED, keeps its count, and ufsd_svc_wake takes it off when the
* ECB says posted. The server is not posted: it is going.
         BAL   R15,QUIET
         TM    REQECB(R7),X'40'
         BO    EXCNT
         LA    R3,SSTOP
         LA    R4,SORPHAN
         CS    R3,R4,REQSTATE(R7)
         BNE   EXSTATE
         B     EXCLEAR
* PARKED: queued, in service or waiting for a lock. The server gives
* block, buffer and count back when it next has the block in its hands;
* it is not posting anybody for it.
* From a handover on, the count of the block is the server's, and the
* exit still reads the anchor and posts the server. It counts itself in
* before the CS, so that no stop frees the CSA under it.
EXPARKED BAL   R15,QUIET
         LA    R1,ANCINFL(,R2)
         BAL   R15,UINC
         LA    R3,SPARKED
         LA    R4,SABAND
         CS    R3,R4,REQSTATE(R7)
         BNE   EXLOST                answered or stopped meanwhile
         B     EXGIVEN
* DONE: answered. If the POST has arrived nobody will touch the block
* again and it goes back here. If it is still on its way, giving the
* block back now would let it post the next owner's ECB: the server
* gets the block, and gives it back once the ECB says posted.
EXDONE   BAL   R15,QUIET
         TM    REQECB(R7),X'40'
         BNO   EXDONEW
* Taken back by CS, as at RELSE: a stop may have claimed the block.
         LA    R3,SDONE
         SLR   R4,R4
         CS    R3,R4,REQSTATE(R7)
         BNE   EXSTATE
         B     EXFREE
EXDONEW  LA    R1,ANCINFL(,R2)
         BAL   R15,UINC
         LA    R3,SDONE
         LA    R4,SORPHAN
         CS    R3,R4,REQSTATE(R7)
         BNE   EXLOST
EXGIVEN  LA    R8,1                  counted in: post, then count out
         B     EXCLEAR
* The CS lost: the exit's own count off again, and look once more.
EXLOST   LA    R1,ANCINFL(,R2)
         BAL   R15,UDEC
         B     EXSTATE
EXFREE   LR    R9,R13                the pushes clobber R13
         L     R4,REQBUF(,R7)
         LTR   R4,R4
         BZ    EXBLK
         BAL   R15,PUSHBUF
         LA    R1,ANCBUFC(,R2)
         BAL   R15,UINC
EXBLK    SLR   R3,R3
         ST    R3,REQBUF(,R7)
         ST    R3,REQSTATE(,R7)
         LR    R4,R7
         BAL   R15,PUSHREQ
         LA    R1,ANCFREEC(,R2)
         BAL   R15,UINC
         LR    R13,R9
EXCNT    LA    R1,ANCINFL(,R2)
         BAL   R15,UDEC
EXCLEAR  SLR   R3,R3
         ST    R3,RBXHELD(,R13)
         BAL   R10,UNLOCK
*---------------------------------------------------------------------*
* Wake the server: it has a block to give back. It also has one to
* serve if the caller ended between queueing it on an empty queue and
* posting, when nobody else would post for it.
         LTR   R8,R8
         BZ    EXRET
         TM    ANCFLAG(R2),X'80'
         BNO   EXCNTOUT
         ST    R2,XR2(,R13)
         ST    R6,XR6(,R13)
         LR    R9,R13
         LA    R11,ANCSECB(,R2)
         O     R11,=X'80000000'
         LA    R12,EXPOSTED
         L     R13,ANCSASCB(,R2)
         L     R10,=X'40000000'
         SLR   R15,R15
         L     R15,16(,R15)          CVT
         L     R15,CVT0PT01-CVTMAP(,R15)
         BALR  R14,R15
EXPOSTED DS    0H
         L     R2,XR2(,R9)
         L     R6,XR6(,R9)
         LR    R13,R9
* The exit has finished with the anchor.
EXCNTOUT LA    R1,ANCINFL(,R2)
         BAL   R15,UDEC
EXRET    L     R14,XR14(,R13)
         L     R4,XSAVE(,R13)
         LTR   R4,R4
         BZ    EXOUT
         LR    R13,R4
         LM    R14,R12,12(R13)
EXOUT    SLR   R15,R15               percolate
         BR    R14
*---------------------------------------------------------------------*
* QUIET: R7 = the block of a call that will not WAIT again. Take the
* wait bit off its ECB, unless it is posted already: a POST still on
* its way then finds no RB to ready; the SVRB it named is going away.
* Clobbers R3, R4. Link R15.
QUIET    L     R3,REQECB(,R7)
QUIETLP  TM    REQECB(R7),X'40'
         BOR   R15
         SLR   R4,R4
         CS    R3,R4,REQECB(R7)
         BCR   8,R15
         B     QUIETLP
*---------------------------------------------------------------------*
* The pools. A pop reads the successor of the block at the head, which
* may be someone else's by then: only the CDS on head AND tag decides.
POPREQ   LM    R4,R5,ANCRQPL(R2)
POPRLP   LTR   R4,R4
         BCR   8,R15
         L     R12,REQNEXT(,R4)
         LR    R13,R5
         A     R13,=F'1'
         CDS   R4,R12,ANCRQPL(R2)
         BNE   POPRLP
         XC    REQNEXT(4,R4),REQNEXT(R4)
         BR    R15
POPBUF   LM    R4,R5,ANCBFPL(R2)
POPBLP   LTR   R4,R4
         BCR   8,R15
         L     R12,0(,R4)
         LR    R13,R5
         A     R13,=F'1'
         CDS   R4,R12,ANCBFPL(R2)
         BNE   POPBLP
         XC    0(4,R4),0(R4)
         BR    R15
* PUSH*: R4 = the block. Clobbers R5, R12, R13.
PUSHREQ  LM    R12,R13,ANCRQPL(R2)
PUSHRLP  ST    R12,REQNEXT(,R4)
         LR    R5,R13
         A     R5,=F'1'
         CDS   R12,R4,ANCRQPL(R2)
         BNE   PUSHRLP
         BR    R15
PUSHBUF  LM    R12,R13,ANCBFPL(R2)
PUSHBLP  ST    R12,0(,R4)
         LR    R5,R13
         A     R5,=F'1'
         CDS   R12,R4,ANCBFPL(R2)
         BNE   PUSHBLP
         BR    R15
* UINC, UDEC: R1 = the counter. Clobber R4, R5.
UINC     L     R4,0(,R1)
UINCLP   LR    R5,R4
         A     R5,=F'1'
         CS    R4,R5,0(R1)
         BNE   UINCLP
         BR    R15
UDEC     L     R4,0(,R1)
UDECLP   LR    R5,R4
         BCTR  R5,0
         CS    R4,R5,0(R1)
         BNE   UDECLP
         BR    R15
*---------------------------------------------------------------------*
* GETRBX: R13 = the extended save area of this SVRB. Clobbers R13.
GETRBX   SLR   R13,R13
         L     R13,PSATOLD-FLC(,R13)
         L     R13,TCBRBP(,R13)
         LA    R13,RBEXSAVE(,R13)
         BR    R15
*---------------------------------------------------------------------*
* MOVIN: R0 bytes from R5 (caller) to R4 (key 0 storage), MVCK with the
* caller's key in R9, at most 255 bytes at a time. Clobbers R0, R1, R4,
* R5.
MOVIN    LTR   R0,R0
         BCR   13,R15
         LR    R1,R0
         CL    R1,=A(PIECE)
         BNH   MOVINSZ
         LA    R1,PIECE
MOVINSZ  MVCK  0(R1,R4),0(R5),R9
         ALR   R4,R1
         ALR   R5,R1
         SLR   R0,R1
         B     MOVIN
*---------------------------------------------------------------------*
* MOVOUT: R0 bytes from R5 (CSA) to R4 (caller storage), under SPKA
* with the caller's key in R9, at most 256 bytes at a time. Clobbers
* R0, R1, R3, R4, R5, R12, R13.
MOVOUT   LTR   R0,R0
         BCR   13,R15
         LR    R1,R0
         C     R1,=A(256)
         BNH   MOVOTSZ
         LA    R1,256
MOVOTSZ  LR    R13,R2                R2 is the anchor; IPK clobbers it
         IPK   0
         LR    R12,R2                the entry key, back with SPKA
         LR    R2,R13
         LR    R3,R1
         BCTR  R1,0
         SPKA  0(R9)
         EX    R1,MVCPIEC
         SPKA  0(R12)
         ALR   R4,R3
         ALR   R5,R3
         SLR   R0,R3
         B     MOVOUT
MVCPIEC  MVC   0(1,R4),0(R5)
*---------------------------------------------------------------------*
* CHKRNG: may the caller's key STORE (R12 = 0) or FETCH (R12 = 1) in
* R4 .. R11?  The caller's key decides, and a refusal is answered by
* acting on it in the caller's key (TOUCH): a range the key forbids is
* then a protection exception in the caller's own task, before anything
* is claimed.  A range that passes TOUCH without a fault was only not
* in real storage (TPROT says "translation not available" for a page
* that is not there, which a buffer nobody has referenced yet is) and
* is present now, so it is asked again.
*   Out: R1 = 0 accepted, 1 refused.  A range that is no range (it
*   reaches 16 MB or wraps) is refused without a probe: TOUCH walks at
*   most 4096 bytes, three 2K blocks.  Clobbers R0, R1, R3, R5, R13.
*   Link R15.
CHKRNG   LR    R5,R15
         BAL   R15,TPRNG
         LTR   R1,R1
         BZ    CHKOK
         CL    R1,=F'2'              2: the range itself is not valid,
         BE    CHKREF                nothing to probe
         BAL   R15,TOUCH
         BAL   R15,TPRNG
         B     CHKOK
CHKREF   LA    R1,1
CHKOK    LR    R15,R5
         BR    R15
*---------------------------------------------------------------------*
* TPRNG: does TPROT permit the caller's key a STORE (R12 = 0) or a
* FETCH (R12 = 1) at every 2K block of R4 .. R11? TPROT answers without
* faulting.  The walk is one probe per 2K because a storage key covers
* 2K here (and 4K elsewhere); a range of 4096 bytes spans up to three
* of them.  A range that reaches 16 MB, or has an address bit above 24,
* is refused: the machine would wrap it into page 0.
*   Out: R1 = 0 accepted, 1 refused by the key or the storage, 2 the
*   range itself is not valid.  Clobbers R0, R1. Link R15.
* CC 0: fetch and store permitted. CC 1: fetch only. CC 2: neither.
* CC 3: translation not available.
TPRNG    LR    R0,R4
         OR    R0,R11
         N     R0,=X'FF000000'
         BNZ   TPBAD
         CLR   R4,R11
         BH    TPBAD
         LR    R0,R11
         SRL   R0,11
         LR    R1,R4
         SRL   R1,11
         SLR   R0,R1
         LA    R0,1(,R0)             blocks in the range
         LR    R1,R4
TPLOOP   TPROT 0(R1),0(R9)
         BC    3,TPREF               CC 2 or 3
         BC    8,TPNEXT              CC 0
         LTR   R12,R12               CC 1: fetch only
         BZ    TPREF                 a store was asked for
TPNEXT   LA    R1,2048(,R1)
         N     R1,=X'00FFF800'
         BCT   R0,TPLOOP
         SLR   R1,R1
         BR    R15
TPREF    LA    R1,1
         BR    R15
TPBAD    LA    R1,2
         BR    R15
*---------------------------------------------------------------------*
* TOUCH: do what the caller asked, in the caller's key, to the range
* that TPRNG refused: a store (OI with a zero mask: the byte does not
* change) or a fetch (CLI) at the first byte of every 2K block.
* Whatever the key forbids is a protection exception in THIS task, at
* the instruction that does it: the 0C4 of the plan, and by now the
* routine holds nothing.  Whatever the key allows is made present.
* R4 = first byte, R11 = last, R12 = 0 store / 1 fetch, R9 = the
* caller's key.  Clobbers R0, R1, R3, R13.  Link R15.
TOUCH    LR    R0,R11
         SRL   R0,11
         LR    R1,R4
         SRL   R1,11
         SLR   R0,R1
         LA    R0,1(,R0)             one probe per 2K block
         LR    R13,R2
         IPK   0
         LR    R3,R2                 the entry key
         LR    R2,R13
         LR    R1,R4
         SPKA  0(R9)
TCHLP    LTR   R12,R12
         BNZ   TCHFET
         OI    0(R1),X'00'
         B     TCHNXT
TCHFET   CLI   0(R1),X'00'
TCHNXT   LA    R1,2048(,R1)
         N     R1,=X'00FFF800'
         BCT   R0,TCHLP
         SPKA  0(R3)
         BR    R15
*---------------------------------------------------------------------*
         LTORG ,
ESTLIST  ESTAE MF=L
         CVT   DSECT=YES,LIST=NO
         IHAPSA
         END   UFSDSVC
