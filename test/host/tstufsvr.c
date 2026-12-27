/* TSTUFSVR.C - the way back from the SVC transport (src/ufsd#svr.c)
**
** Host-only.  What is under test is the logic that has to be right in the
** ESTAE, where nothing can be retried:
**
**   ufsd_svc_restore   the SVC entry is written back only while it still
**                      names our routine, and only then svc_taken goes to
**                      zero; a second call changes nothing either way
**   ufsd_svc_wake      a parked block moves to STOP by a CS and only the one
**                      that wins is counted; a block that is DONE or FREE is
**                      not touched; a caller whose address space is gone is
**                      counted but not posted.  A block claimed for a POST
**                      that may never have been issued (post_due, the server
**                      ended in between) is posted
**   ufsd_svc_close     ACTIVE off, the slot back and the callers told, in
**                      one go
**
** The key-0 window, the POST and the caller's address space are stand-ins.
** The state is file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <string.h>

#include "ufsd.h"
#include <ibm/mvs/ihascvt.h>
#include <mvs/ecb.h>


/* ---- stand-ins -------------------------------------------------- */

static unsigned g_posts;                /* __xmpost calls                    */
static void    *g_posted[8];            /* the ECB of each                   */
static int      g_alive[8];             /* which callers are there           */
static int      g_sup;                  /* what __issup() says               */
static unsigned g_super_calls;
static unsigned g_prob_calls;

int
__super(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey;
    if (savekey) *savekey = 0x80;
    g_super_calls++;
    return 0;
}

int
__prob(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey; (void)savekey;
    g_prob_calls++;
    return 0;
}

int
__issup(void)
{
    return g_sup;
}

static unsigned g_flags_post;           /* the anchor flags at the last POST */
static UFSD_ANCHOR g_anchor;

void
__xmpost(void *ascb, void *ecb, unsigned postcode)
{
    (void)ascb; (void)postcode;
    if (g_posts < 8) g_posted[g_posts] = ecb;
    g_flags_post = g_anchor.flags;
    g_posts++;
}

int
ufsd_client_alive(const UFSREQ *req)
{
    return g_alive[(unsigned)(size_t)req->client_ascb % 8U];
}

/* ---- the fixture ------------------------------------------------ */

#define NREQ UFSD_REQ_POOL_COUNT

static UFSREQ      g_reqs[NREQ];
static SVCENTRY    g_slot;
static char        g_routine[16];       /* "the routine": only its address counts */
static char        g_other[16];         /* somebody else's routine           */

static void
fixture(void)
{
    void    *old = (void *)&g_other;    /* what the slot held before */

    memset(&g_anchor, 0, sizeof g_anchor);
    memset(g_reqs, 0, sizeof g_reqs);
    memset(&g_slot, 0, sizeof g_slot);
    memcpy(g_anchor.eye, "UFSDANCR", 8);
    g_anchor.flags         = UFSD_ANCHOR_ACTIVE;
    g_anchor.req_pool_base = g_reqs;
    g_anchor.total_reqs    = NREQ;
    g_anchor.svc_no        = 238;
    g_anchor.svc_taken     = 1;
    g_anchor.svc_epa       = g_routine;
    g_anchor.svc_slot      = &g_slot;
    g_slot.svcepa          = g_routine;               /* ours                */
    memcpy(g_anchor.svc_saved, &old, sizeof old < 8 ? sizeof old : 8);
    for (unsigned i = 0; i < NREQ; i++) {
        g_reqs[i].client_ascb    = (void *)(size_t)i;
        g_reqs[i].client_ecb_ptr = &g_reqs[i].ecb;
        g_alive[i % 8] = 1;
    }
    g_posts = 0;
    g_sup = 0;
    g_super_calls = 0;
    g_prob_calls  = 0;
}

static void
test_restore(void)
{
    void *old = (void *)&g_other;

    fixture();
    CHECK_EQ(ufsd_svc_restore(&g_anchor), 1, "restore: given back");
    CHECK(memcmp(&g_slot.svcepa, &old, sizeof old < 8 ? sizeof old : 8) == 0,
          "restore: the entry is what was found");
    CHECK_EQ((int)g_anchor.svc_taken, 0, "restore: no longer taken");
    CHECK_EQ(ufsd_svc_restore(&g_anchor), 0, "restore: a second call has nothing to give back");
    CHECK_EQ((int)g_super_calls, 1, "restore: the second call did not enter key 0");

    /* the entry was changed since: not ours to overwrite */
    fixture();
    g_slot.svcepa = g_other;
    CHECK_EQ(ufsd_svc_restore(&g_anchor), 0, "restore: an entry that is not ours is left");
    CHECK(g_slot.svcepa == (void *)g_other, "restore: and is left as it is");
    CHECK_EQ((int)g_anchor.svc_taken, 1, "restore: it stays reported as not given back");
    CHECK_EQ(ufsd_svc_restore(&g_anchor), 0, "restore: a second call says the same");
    CHECK(g_slot.svcepa == (void *)g_other, "restore: and still leaves it");
    CHECK_EQ((int)g_anchor.svc_taken, 1, "restore: still not given back");

    /* never taken */
    fixture();
    g_anchor.svc_taken = 0;
    CHECK_EQ(ufsd_svc_restore(&g_anchor), 0, "restore: not taken, nothing to do");
    CHECK_EQ((int)g_super_calls, 0, "restore: not taken, key 0 not entered");

    /* an ESTAE that RTM entered in supervisor state stays there */
    fixture();
    g_sup = 1;
    ufsd_svc_restore(&g_anchor);
    CHECK_EQ((int)g_prob_calls, 0, "restore: from supervisor state, no drop to problem state");

    CHECK_EQ(ufsd_svc_restore(NULL), 0, "restore: no anchor");
}

static void
test_wake(void)
{
    fixture();
    g_reqs[0].state = UFSREQ_S_PARKED;
    g_reqs[1].state = UFSREQ_S_DONE;
    g_reqs[2].state = UFSREQ_S_FREE;
    g_reqs[3].state = UFSREQ_S_PARKED;
    g_alive[3] = 0;                     /* its address space ended */

    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 2, "wake: two parked blocks moved");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP, "wake: parked -> STOP");
    CHECK_EQ((int)g_reqs[1].state, (int)UFSREQ_S_DONE, "wake: DONE left alone");
    CHECK_EQ((int)g_reqs[2].state, (int)UFSREQ_S_FREE, "wake: FREE left alone");
    CHECK_EQ((int)g_reqs[3].state, (int)UFSREQ_S_STOP, "wake: a parked block of a gone caller moves too");
    CHECK_EQ((int)g_posts, 1, "wake: only the caller that is there is posted");
    CHECK(g_posted[0] == (void *)&g_reqs[0].ecb, "wake: the post names that block's ECB");

    g_posts = 0;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "wake: a second call finds nothing parked");
    CHECK_EQ((int)g_posts, 0, "wake: and posts nothing");

    /* an anchor that claims more blocks than the pool has is walked as far as
    ** the pool goes: the last block of the pool is reached, nothing beyond */
    fixture();
    g_anchor.total_reqs = NREQ + 1000;
    g_reqs[NREQ - 1].state = UFSREQ_S_PARKED;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 1, "wake: total_reqs is cut to the pool size");

    CHECK_EQ((int)ufsd_svc_wake(NULL), 0, "wake: no anchor");
    g_anchor.req_pool_base = NULL;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "wake: no pool");
}

static void
test_wake_abandoned(void)
{
    /* what a recovery exit handed to the server (#307): no caller to tell,
    ** but the drain waits for the count */
    fixture();
    g_anchor.inflight = 3U;
    g_reqs[0].state = UFSREQ_S_ABANDONED;
    g_reqs[1].state = UFSREQ_S_ORPHANED;
    g_reqs[1].ecb   = ECB_POSTED_BIT;  /* the answer's POST has arrived */
    g_reqs[2].state = UFSREQ_S_PARKED;

    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 1, "gone: one caller told");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP, "gone: abandoned -> STOP");
    CHECK_EQ((int)g_reqs[1].state, (int)UFSREQ_S_STOP, "gone: orphaned and posted -> STOP");
    CHECK_EQ((int)g_anchor.inflight, 1, "gone: their counts come off, not the waiter's");
    CHECK_EQ((int)g_posts, 1, "gone: only the waiter is posted");
    CHECK(g_posted[0] == (void *)&g_reqs[2].ecb, "gone: and it is the waiter");

    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "gone: a second call");
    CHECK_EQ((int)g_anchor.inflight, 1, "gone: does not count them again");
}

/* ORPHANED with the POST still on its way: the drain must go on waiting, or
** the CSA is freed under that POST. */
static void
test_wake_orphan_in_flight(void)
{
    fixture();
    g_anchor.inflight = 1U;
    g_reqs[0].state = UFSREQ_S_ORPHANED;

    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_ORPHANED,
             "orphan in flight: left as it is");
    CHECK_EQ((int)g_anchor.inflight, 1, "orphan in flight: still counted");

    g_reqs[0].ecb = ECB_POSTED_BIT;    /* the POST has landed */
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP, "orphan posted: -> STOP");
    CHECK_EQ((int)g_anchor.inflight, 0, "orphan posted: the count comes off");

    /* the address space ended, and the POST with it */
    fixture();
    g_anchor.inflight = 1U;
    g_reqs[0].state = UFSREQ_S_ORPHANED;
    g_alive[0] = 0;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP, "orphan, space gone: -> STOP");
    CHECK_EQ((int)g_anchor.inflight, 0, "orphan, space gone: the count comes off");
    CHECK_EQ((int)g_posts, 0, "orphan, space gone: nobody posted");
}

/* The server ended between its CS and its POST (ufsd#420): the block says
** DONE, or STOP, the ECB says nothing, and post_due says nobody can tell
** whether the POST was ever issued. */
static void
test_wake_answer_unposted(void)
{
    fixture();
    g_anchor.inflight = 1U;
    g_reqs[0].state    = UFSREQ_S_DONE;
    g_reqs[0].post_due = 1U;

    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 1, "unposted: the caller is told");
    CHECK_EQ((int)g_posts, 1, "unposted: and posted");
    CHECK(g_posted[0] == (void *)&g_reqs[0].ecb, "unposted: at that block's ECB");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP,
             "unposted: the block is claimed, it does not go back to the pool");
    CHECK_EQ((int)g_anchor.inflight, 1, "unposted: the caller takes its own count off");

    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "unposted: a second call");
    CHECK_EQ((int)g_posts, 1, "unposted: does not post again");

    /* the normal stop: DONE and not yet posted is a POST on its way, and the
    ** caller keeps its answer */
    fixture();
    g_reqs[0].state = UFSREQ_S_DONE;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "on its way: nobody told");
    CHECK_EQ((int)g_posts, 0, "on its way: not posted a second time");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_DONE, "on its way: the answer stays");

    /* the POST has arrived, the server ended before it cleared the mark */
    fixture();
    g_reqs[0].state    = UFSREQ_S_DONE;
    g_reqs[0].post_due = 1U;
    g_reqs[0].ecb      = ECB_POSTED_BIT;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "posted: nobody told");
    CHECK_EQ((int)g_posts, 0, "posted: not posted a second time");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_DONE, "posted: left to its caller");

    /* the caller has collected: the block is free, or somebody else's */
    fixture();
    g_reqs[0].state    = UFSREQ_S_FREE;
    g_reqs[0].post_due = 1U;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "collected: nobody told");
    CHECK_EQ((int)g_posts, 0, "collected: nobody posted");

    /* its address space ended */
    fixture();
    g_reqs[0].state    = UFSREQ_S_DONE;
    g_reqs[0].post_due = 1U;
    g_alive[0] = 0;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_posts, 0, "unposted, space gone: nobody posted");

    /* cancelled after the server ended: the recovery exit made it ORPHANED,
    ** and no POST is on its way that would ever take the count off */
    fixture();
    g_anchor.inflight = 1U;
    g_reqs[0].state    = UFSREQ_S_ORPHANED;
    g_reqs[0].post_due = 1U;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_posts, 1, "unposted orphan: posted");
    CHECK_EQ((int)g_anchor.inflight, 1, "unposted orphan: counted until the ECB says so");
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_posts, 1, "unposted orphan: once");
    g_reqs[0].ecb = ECB_POSTED_BIT;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_anchor.inflight, 0, "unposted orphan: then the count comes off");

    /* the same window in the stop's own CS and POST */
    fixture();
    g_reqs[0].state    = UFSREQ_S_STOP;
    g_reqs[0].post_due = 1U;
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 1, "stopped, unposted: told");
    CHECK_EQ((int)g_posts, 1, "stopped, unposted: posted");
    CHECK_EQ((int)ufsd_svc_wake(&g_anchor), 0, "stopped, unposted: once");

    /* the server ended before its CS and the caller was cancelled before a
    ** wake ran: the count comes off and nothing may post the block later,
    ** nothing holds the CSA for that POST any more */
    fixture();
    g_anchor.inflight = 1U;
    g_reqs[0].state    = UFSREQ_S_ABANDONED;
    g_reqs[0].post_due = 1U;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_anchor.inflight, 0, "marked, abandoned: count off");
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_posts, 0, "marked, abandoned: uncounted block not posted");

    /* the same for an orphan whose space has ended, when the ASCB address
    ** is in use again by a later wake */
    fixture();
    g_anchor.inflight = 1U;
    g_reqs[0].state    = UFSREQ_S_ORPHANED;
    g_reqs[0].post_due = 1U;
    g_alive[0] = 0;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_anchor.inflight, 0, "marked, space gone: count off");
    g_alive[0] = 1;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_posts, 0, "marked, space gone: uncounted block not posted");

    /* and the wake leaves no mark behind a POST it has issued */
    fixture();
    g_reqs[0].state = UFSREQ_S_PARKED;
    ufsd_svc_wake(&g_anchor);
    CHECK_EQ((int)g_reqs[0].post_due, 0, "parked: no mark left after the POST");
}

static void
test_close(void)
{
    fixture();
    g_reqs[0].state = UFSREQ_S_PARKED;
    CHECK_EQ(ufsd_svc_close(&g_anchor), 1, "close: the slot was given back");
    CHECK((g_anchor.flags & UFSD_ANCHOR_ACTIVE) == 0, "close: ACTIVE is off");
    CHECK_EQ((int)g_anchor.svc_taken, 0, "close: not taken");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP, "close: the parked caller is told");
    CHECK_EQ((int)g_posts, 1, "close: and posted");
    CHECK_EQ((int)g_super_calls, 1, "close: one key 0 window");

    /* a stop that keeps the CSA: QUIESCE goes after the last look at the
    ** anchor, the walk of the pool included (#577) */
    fixture();
    g_anchor.flags  = UFSD_ANCHOR_QUIESCE;
    g_reqs[0].state = UFSREQ_S_PARKED;
    ufsd_svc_close(&g_anchor);
    CHECK_EQ((int)g_flags_post, (int)UFSD_ANCHOR_QUIESCE,
             "close: QUIESCE is still on while the callers are told");
    CHECK_EQ((int)g_anchor.flags, 0, "close: and off at the end");

    fixture();
    g_reqs[0].state = UFSREQ_S_PARKED;
    ufsd_svc_close(&g_anchor);

    /* once more, as ufsd_shutdown() does after ufsd_recover() */
    CHECK_EQ(ufsd_svc_close(&g_anchor), 0, "close: idempotent");
    CHECK_EQ((int)g_anchor.svc_taken, 0, "close: and still given back");

    /* an entry somebody else changed: ufsd_shutdown() picks the form of
    ** UFSD097W by svc_taken, after both calls */
    fixture();
    g_slot.svcepa   = g_other;
    g_reqs[0].state = UFSREQ_S_PARKED;
    CHECK_EQ(ufsd_svc_close(&g_anchor), 0, "close, not ours: nothing given back");
    CHECK((g_anchor.flags & UFSD_ANCHOR_ACTIVE) == 0, "close, not ours: ACTIVE is off");
    CHECK_EQ((int)g_reqs[0].state, (int)UFSREQ_S_STOP, "close, not ours: the caller is told");
    CHECK_EQ((int)g_anchor.svc_taken, 1, "close, not ours: reported as not given back");
    CHECK_EQ(ufsd_svc_close(&g_anchor), 0, "close, not ours: a second call says the same");
    CHECK(g_slot.svcepa == (void *)g_other, "close, not ours: the entry is left");
    CHECK_EQ((int)g_anchor.svc_taken, 1, "close, not ours: still not given back");
}

int
main(void)
{
    test_restore();
    test_wake();
    test_wake_abandoned();
    test_wake_orphan_in_flight();
    test_wake_answer_unposted();
    test_close();
    return mbt_test_summary("TSTUFSVR");
}
