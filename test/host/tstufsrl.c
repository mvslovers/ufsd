/* TSTUFSRL.C - the settle time of the reclaim (src/ufsd#rcl.c, ufsd#451)
**
** Host-only.  A caller counts itself out before it has left the SVC routine,
** so ufsd_reclaim() lets 0.20 s pass after the count is zero and before it
** frees the module.  That has to happen whenever somebody was in the routine,
** also when the woken callers are counted out before the reclaim looks at
** the count; and a reclaim that found nobody waits for nothing.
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
    }
    return 0;
}

int
ecb_timed_wait(ECB *ecb, unsigned bintvl, unsigned postcode)
{
    (void)ecb; (void)postcode;
    if (bintvl == SETTLE) g_settles++;
    if (bintvl == POLL) {
        g_polls++;
        if (g_leaves_on_poll) g_anchor.inflight = 0;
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
void  wtof(const char *t, ...) { (void)t; }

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

int
main(void)
{
    test_nobody();
    test_woken_and_gone();
    test_abandoned();
    test_still_inside();
    return mbt_test_summary("TSTUFSRL");
}
