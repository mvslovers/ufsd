/* TSTUFSRL.C - the settle times of the reclaim (src/ufsd#rcl.c, ufsd#451,
** ufsd#520)
**
** Host-only.  A caller counts itself out before it has left the SVC routine,
** so ufsd_reclaim() lets 0.20 s pass after the count is zero and before it
** frees the module.  That has to happen whenever somebody was in the routine,
** also when the woken callers are counted out before the reclaim looks at
** the count; and a reclaim that found nobody waits for nothing.
**
** A reclaim that gives the SVC slot back lets the 0.20 s pass once more
** after that, before it frees the module, whoever was in the routine: a
** program can enter as long as the slot names it.  Then it reads the count
** again.
**
** ufsd#rcl.c and ufsd#svr.c are the real ones.  The SSCT, the key-0 window,
** the POST, the timed wait and FREEMAIN are stand-ins that note what was
** called in which order.  The state is file statics: this is a test, not an
** AC(1) module.
*/

#include <mbtcheck.h>
#include <string.h>

#include "ufsd.h"
#include <mvs/storage.h>
#include <ibm/mvs/ihascvt.h>

#define SETTLE  20U                     /* UFSD_RCL_DRAIN_SETTLE             */
#define POLL    10U                     /* UFSD_RCL_DRAIN_POLL               */

static UFSD_ANCHOR g_anchor;
static UFSREQ      g_reqs[UFSD_REQ_POOL_COUNT];
static SSCT        g_ssct;
static char        g_module[16];        /* "the routine": only its address   */

static unsigned    g_posts;
static unsigned    g_settles;           /* timed waits of SETTLE             */
static unsigned    g_polls;             /* timed waits of POLL               */
static unsigned    g_settled_first;     /* settled when the module was freed */
static SVCENTRY    g_slot;              /* the SVC table entry               */
static unsigned    g_settles_given;     /* settles since the slot came back  */
static unsigned    g_given_first;       /* ... when the module was freed     */
static unsigned    g_count_late;        /* a caller shows during that settle */
static int         g_late_stays;        /* ... and never leaves              */
static unsigned    g_warned;            /* UFSD152W                          */
static int         g_module_freed;
static int         g_leaves_on_post;    /* the woken caller counts out at once */
static int         g_leaves_on_poll;    /* ... or during the first poll      */

/* ---- stand-ins -------------------------------------------------- */

SSCT *ssct_find(const char *name) { (void)name; return &g_ssct; }
int   ssct_remove(SSCT *ssct)     { (void)ssct; return 0; }
void  ssct_free(SSCT *ssct)       { (void)ssct; }

int
freemain(void *addr)
{
    if (addr == (void *)g_module) {
        g_module_freed  = 1;
        g_settled_first = g_settles;
        g_given_first   = g_settles_given;
    }
    return 0;
}

int
ecb_timed_wait(ECB *ecb, unsigned bintvl, unsigned postcode)
{
    (void)ecb; (void)postcode;
    if (bintvl == SETTLE) {
        g_settles++;
        if (!g_anchor.svc_taken && g_anchor.svc_slot) {
            g_settles_given++;
            if (g_count_late) {         /* came in just before the restore */
                g_anchor.inflight += g_count_late;
                g_count_late = 0;
            }
        }
    }
    if (bintvl == POLL) {
        g_polls++;
        if (g_leaves_on_poll && !g_late_stays) g_anchor.inflight = 0;
    }
    return 0;
}

int
__super(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey;
    if (savekey) *savekey = 0x80;
    return 0;
}

int
__prob(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey; (void)savekey;
    return 0;
}

int   __issup(void)            { return 0; }
void *__ascb(unsigned asid)    { (void)asid; return NULL; }

void
wtof(const char *t, ...)
{
    if (strncmp(t, "UFSD152W", 8) == 0) g_warned++;
}

void
__xmpost(void *ascb, void *ecb, unsigned postcode)
{
    (void)ascb; (void)ecb; (void)postcode;
    g_posts++;
    if (g_leaves_on_post) g_anchor.inflight--;
}

int
ufsd_client_alive(const UFSREQ *req)
{
    (void)req;
    return 1;
}

/* ---- the fixture ------------------------------------------------ */

/* an orphan as the ESTAE leaves it: ACTIVE off, the slot given back */
static void
fixture(void)
{
    memset(&g_anchor, 0, sizeof g_anchor);
    memset(g_reqs, 0, sizeof g_reqs);
    memcpy(g_anchor.eye, "UFSDANCR", 8);
    g_anchor.version       = UFSD_ANCHOR_VERSION;
    g_anchor.req_pool_base = g_reqs;
    g_anchor.total_reqs    = UFSD_REQ_POOL_COUNT;
    g_anchor.svc_lpa       = g_module;
    g_ssct.ssctsuse        = &g_anchor;
    g_posts = 0;
    g_settles = 0;
    g_polls = 0;
    g_settled_first = 0;
    g_module_freed = 0;
    g_leaves_on_post = 0;
    g_leaves_on_poll = 0;
    memset(&g_slot, 0, sizeof g_slot);
    g_settles_given = 0;
    g_given_first = 0;
    g_count_late = 0;
    g_late_stays = 0;
    g_warned = 0;
}

/* a server that went without its ESTAE: the slot still names the routine */
static void
fixture_held(void)
{
    fixture();
    g_anchor.svc_taken = 1U;
    g_anchor.svc_slot  = &g_slot;
    g_anchor.svc_epa   = g_module;
    g_slot.svcepa      = g_module;
}

static void
test_nobody(void)
{
    fixture();
    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "nobody: reclaimed");
    CHECK_EQ(g_module_freed, 1, "nobody: the module is freed");
    CHECK_EQ((int)(g_settles + g_polls), 0, "nobody: and nothing is waited for");
}

static void
test_woken_and_gone(void)
{
    fixture();
    g_reqs[0].state  = UFSREQ_S_PARKED;
    g_anchor.inflight = 1U;
    g_leaves_on_post = 1;               /* counted out before the drain */

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "woken: reclaimed");
    CHECK_EQ((int)g_posts, 1, "woken: the caller is posted");
    CHECK_EQ((int)g_settled_first, 1,
             "woken: the settle time passes before the module is freed");
}

/* a count the wake takes off itself (a cancelled caller) is not in woken */
static void
test_abandoned(void)
{
    fixture();
    g_reqs[0].state   = UFSREQ_S_ABANDONED;
    g_anchor.inflight = 1U;

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "abandoned: reclaimed");
    CHECK_EQ((int)g_posts, 0, "abandoned: nobody to post");
    CHECK_EQ((int)g_settled_first, 1,
             "abandoned: the settle time passes before the module is freed");
}

static void
test_still_inside(void)
{
    fixture();
    g_reqs[0].state   = UFSREQ_S_PARKED;
    g_anchor.inflight = 1U;
    g_leaves_on_poll  = 1;

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "inside: reclaimed");
    CHECK_EQ((int)g_polls, 1, "inside: the drain waits for the count");
    CHECK_EQ((int)g_settled_first, 1, "inside: and then settles");
}

/* nobody at any look, and still the settle: one that came in and left again
** shows in no count */
static void
test_slot_held(void)
{
    fixture_held();

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "held: reclaimed");
    CHECK_EQ((int)g_anchor.svc_taken, 0, "held: the slot is given back");
    CHECK_EQ((int)g_given_first, 1,
             "held: the settle time passes between the slot and the free");
    CHECK_EQ((int)g_settles, 1, "held: and no other");
    CHECK_EQ((int)g_polls, 0, "held: nothing to drain");
}

static void
test_slot_late_caller(void)
{
    fixture_held();
    g_count_late     = 1U;
    g_leaves_on_poll = 1;

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "late: reclaimed");
    CHECK_EQ((int)g_polls, 1, "late: the drain waits for the count");
    CHECK_EQ((int)g_given_first, 2, "late: and settles again");
    CHECK_EQ((int)g_warned, 0, "late: no warning");
}

static void
test_slot_late_stays(void)
{
    fixture_held();
    g_count_late = 1U;
    g_late_stays = 1;

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "stays: reclaimed");
    CHECK_EQ((int)g_polls, 120, "stays: the drain runs to its ceiling");
    CHECK_EQ((int)g_warned, 1, "stays: and warns once");
    CHECK_EQ(g_module_freed, 1, "stays: and frees");
}

/* the first drain gave up on a leaked count: it is not waited for again */
static void
test_slot_leaked(void)
{
    fixture_held();
    g_anchor.inflight = 1U;

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "leaked: reclaimed");
    CHECK_EQ((int)g_polls, 120, "leaked: one ceiling, not two");
    CHECK_EQ((int)g_warned, 1, "leaked: one warning");
    CHECK_EQ((int)g_given_first, 1,
             "leaked: the settle time passes between the slot and the free");
}

/* an entry that is not ours is left alone, and nothing is waited for */
static void
test_slot_not_ours(void)
{
    fixture_held();
    g_slot.svcepa = &g_slot;

    CHECK_EQ(ufsd_reclaim(0), UFSD_RECLAIM_DONE, "not ours: reclaimed");
    CHECK_EQ((int)g_anchor.svc_taken, 1, "not ours: not given back");
    CHECK_EQ((int)(g_settles + g_polls), 0, "not ours: nothing is waited for");
}

int
main(void)
{
    test_nobody();
    test_woken_and_gone();
    test_abandoned();
    test_still_inside();
    test_slot_held();
    test_slot_late_caller();
    test_slot_late_stays();
    test_slot_leaked();
    test_slot_not_ours();
    return mbt_test_summary("TSTUFSRL");
}
