/* UFSD#SVR.C - the way back from the SVC transport
**
** What gives the SVC slot back and what wakes the callers parked in the
** routine.  Apart from UFSD#SVC because the stop, the ESTAE and the reclaim
** of an orphan need these, and so does UFSDCLNP, which has no business
** linking the loader.  Host-tested (test/host/tstufsvr.c): the one thing it
** asks of the control blocks, whether a caller's address space is there, is
** ufsd_client_alive() in UFSD#CAL.
**
** The restore is the one step whose absence costs an IPL: a slot nobody
** gave back is unavailable to every program on the system until then.  So
** ufsd_svc_restore() is idempotent, takes no lock, issues no message and
** no wait, and runs from the ESTAE first of all.
**
** No writable static: UFSD and UFSDCLNP are AC(1) (constraint 7).
*/

#include "ufsd.h"
#include <string.h>
#include <mvs/apf.h>
#include <mvs/ecb.h>
#include <mvs/xmem.h>
#include <ibm/mvs/ihascvt.h>
#include <s370/atomic.h>

/* Give the slot back; key 0 is held.  1 = the entry was written back, 0 =
** nothing was written.  The entry is written back only if it still names
** our routine: one that has been changed since is not ours to overwrite.
** svc_taken then stays set: the slot was not given back, and that is what
** the stop (UFSD097W, UFSD170W) and the reclaim (UFSD175W) report. */
static int
restore_locked(UFSD_ANCHOR *anchor)
{
    SVCENTRY *slot  = (SVCENTRY *)anchor->svc_slot;
    int       given = 0;

    if (!anchor->svc_taken || !slot) return 0;
    if (slot->svcepa == anchor->svc_epa) {
        memcpy(slot, anchor->svc_saved, 8);
        anchor->svc_taken = 0;
        given = 1;
    }
    return given;
}

/* ============================================================
** ufsd_svc_restore
**
** Give the slot back.  1 = given back here, 0 = nothing was written (not
** taken, or the entry no longer names our routine), -1 = key 0 unreachable
** and the slot is still ours.  No message and no wait: the ESTAE has one
** WTO to spend, so its caller folds this into it.
**
** __super() skips the MODESET when the task is already supervisor, but
** __prob() MODESETs to problem state unconditionally, so the plain pair
** would drop a recovery exit that RTM entered in supervisor state into
** problem state on the way back.  Capture what was found and return to it.
** ============================================================ */
int
ufsd_svc_restore(UFSD_ANCHOR *anchor)
{
    unsigned char   savekey;
    int             was_sup;
    int             given;

    if (!anchor || !anchor->svc_taken || !anchor->svc_slot)
        return 0;

    was_sup = __issup();
    if (__super(PSWKEY0, &savekey) != 0)
        return -1;

    given = restore_locked(anchor);

    if (was_sup)
        __super(savekey, NULL);
    else
        __prob(savekey, NULL);
    return given;
}

/* ============================================================
** ufsd_svc_close
**
** The door, shut by an abend (also one inside a stop, #604), or by a stop
** that keeps the CSA and is through with it, in one key-0 window and in this
** order.  ACTIVE off
** first, so a caller still on its way in is turned away by the
** routine with a return code; then the slot back, which costs an IPL if it
** is missed; then the callers already parked are told.  The slot is given
** back before the first WTO of the ESTAE and with no wait in between.
** (Restoring first would let a caller that does not look at ACTIVE, such as
** a loop of PINGs, meet the invalid-SVC routine and abend in its own
** task; measured with test/stc/svcslot.sh.)
** QUIESCE goes last, after the last look at the anchor: from then on the
** reclaim of a start or of UFSDCLNP may free it (#577).
** Returns what ufsd_svc_restore() returns.
** ============================================================ */
int
ufsd_svc_close(UFSD_ANCHOR *anchor)
{
    unsigned char   savekey;
    int             was_sup;
    int             given;

    if (!anchor) return 0;

    was_sup = __issup();
    if (__super(PSWKEY0, &savekey) != 0)
        return -1;

    anchor->flags &= ~UFSD_ANCHOR_ACTIVE;
    given = restore_locked(anchor);
    ufsd_svc_wake(anchor);
    anchor->flags &= ~UFSD_ANCHOR_QUIESCE;

    if (was_sup)
        __super(savekey, NULL);
    else
        __prob(savekey, NULL);
    return given;
}

/* Has the POST of this block's ECB arrived? */
static int
posted(const UFSREQ *req)
{
    return (*(const volatile unsigned *)&req->ecb & ECB_POSTED_BIT) != 0;
}

/* Post the caller of a block that has been claimed for that, if it is still
** there, and take the mark off: nothing is due any more. */
static void
post_caller(UFSREQ *req)
{
    if (ufsd_client_alive(req))
        __xmpost(req->client_ascb, (void *)req->client_ecb_ptr, 0);
    req->post_due = 0;
}

/* The server ended between claiming this block and posting it (post_due,
** ECB not posted).  DONE: the answer is there and its caller still waits.
** The CS to STOP claims the block against the routine's own CS from DONE to
** FREE, so it cannot go to a new owner, whose ECB a POST that did leave the
** server after all would hit.  STOP or ORPHANED: claimed already.  Returns 1
** when the block was posted or claimed here. */
static unsigned
post_left_due(UFSREQ *req)
{
    unsigned have = req->state;

    if (!req->post_due || posted(req))
        return 0;
    if (have == UFSREQ_S_DONE) {
        if (__cas((unsigned *)&req->state, &have, UFSREQ_S_STOP) != 0)
            return 0;                   /* collected meanwhile */
    } else if ((have != UFSREQ_S_STOP && have != UFSREQ_S_ORPHANED)
               || !ufsd_client_alive(req)) {
        return 0;
    }
    post_caller(req);
    return 1;
}

/* Every caller of the wake has just cleared ACTIVE, and the walk reads the
** state of the blocks.  S/370 may let a read pass an earlier store: the
** routine, which stores PARKED and then reads ACTIVE, could miss the clear
** while the walk misses the PARKED (ufsd#492).  CS serializes, whether it
** stores or not, and the routine's own CS on the queue is the other half. */
static void
serialize(void)
{
    unsigned word = 0;
    unsigned have = 0;

    __cas(&word, &have, 0);
}

/* ============================================================
** ufsd_svc_wake
**
** Tell every caller still parked in the routine that there will be no
** answer.  Called with key 0 held and ACTIVE cleared, from the stop
** (repeatedly, through the drain), the ESTAE and the reclaim.  A caller that
** passed the ACTIVE test just before it was cleared and parks after the walk
** looks at the flag again and takes itself back (ufsd#492).  It takes no
** lock, allocates nothing and issues no message.
**
** The walk is over the request pool, by state.  A block parked on the
** queue, one in service and one whose answer is on its way are all
** UFSREQ_S_PARKED; the CS to UFSREQ_S_STOP decides against the server's
** own CS to UFSREQ_S_DONE, and only the winner posts.  A caller that is
** not there any more (its address space ended) is not posted: the POST
** would go to an ASCB that may belong to somebody else by now.
**
** A block the recovery exit handed to the server (ABANDONED, ORPHANED,
** #307) has no caller to tell, but it still holds its in-flight count,
** which the drain waits for and which nobody else will take off once the
** server has stopped serving.  It moves to STOP as well and the count comes
** down here.  The block does not go back to the pool: it may still be on
** the queue, and the pools go with the CSA.
**
** An ORPHANED block is one whose POST may still be on its way: its count
** stays until the ECB says posted, or the address space is gone and the
** POST with it.  A drain that saw it counted down would free the CSA under
** that POST.  The drain polls, so the block is picked up as soon as the
** POST lands; if it never does, the drain times out and the CSA is kept.
**
** A server that ended between a CS and its POST (ufsd_complete, or this
** walk) left post_due set: that POST is issued here (ufsd#420).  In a stop
** of a running server no block is in that state: a DONE block with an ECB
** not yet posted has its POST on the way, and its caller keeps the answer.
**
** Returns the number of callers told: the PARKED blocks moved and the POSTs
** issued for a server that did not get to them.
** ============================================================ */
unsigned
ufsd_svc_wake(UFSD_ANCHOR *anchor)
{
    UFSREQ   *req;
    unsigned  i, n;
    unsigned  have;
    unsigned  woken = 0;

    if (!anchor || !anchor->req_pool_base) return 0;

    serialize();

    req = (UFSREQ *)anchor->req_pool_base;
    n   = anchor->total_reqs;
    if (n > UFSD_REQ_POOL_COUNT) n = UFSD_REQ_POOL_COUNT;

    for (i = 0; i < n; i++, req++) {
        if (post_left_due(req)) {
            woken++;
            continue;
        }
        have = req->state;
        if (have == UFSREQ_S_ORPHANED && !posted(req)
            && ufsd_client_alive(req))
            continue;                   /* its POST is on the way */
        if (have == UFSREQ_S_ABANDONED || have == UFSREQ_S_ORPHANED) {
            req->post_due = 0;          /* uncounted below: never post it */
            if (__cas((unsigned *)&req->state, &have, UFSREQ_S_STOP) == 0)
                __udec(&anchor->inflight);
            continue;
        }
        have = UFSREQ_S_PARKED;
        if (req->state != UFSREQ_S_PARKED) continue;
        req->post_due = 1U;             /* before STOP can be seen */
        if (__cas((unsigned *)&req->state, &have, UFSREQ_S_STOP) != 0) {
            req->post_due = 0;
            continue;
        }
        woken++;
        post_caller(req);
    }
    return woken;
}

