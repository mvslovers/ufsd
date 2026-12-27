/* TSTUFSST.C - the settle time of the stop (src/ufsd.c, ufsd#520), the flag
** that keeps a reclaim off it (ufsd#577) and the recovery exit of a stop that
** is cancelled (ufsd#604)
**
** Host-only.  As long as the SVC slot names the routine, a program can enter
** it, also after the drain of the stop has found nobody.  So ufsd_shutdown()
** lets 0.20 s pass after it has given the slot back, before it frees the
** routine, and reads the in-flight count again: a caller still there keeps the
** common storage (UFSD098W).
**
** A stop that is cancelled must not leave QUIESCE and the slot behind: its
** recovery exit shuts the door as long as the anchor is this server's, and
** writes nothing once the stop has forgotten it, which is before it frees it
** and before it takes QUIESCE off a CSA it keeps.  The cancel is made at a
** chosen point of the stop: the exit that ESTAE holds there is entered, and
** the stop does not go on.
**
** ufsd.c is included whole and ufsd#svr.c is the real one.  The drain, the
** restore and the order of the teardown are what runs on the target; all
** other parts of the server are stand-ins, the plain ones in srvstub.h.
** main() is compiled under another name and not called, and its MVS assembler
** statements are left out.  The state is file statics: this is a test, not an
** AC(1) module.
*/

#include <mbtcheck.h>
#include <setjmp.h>
#include <ibm/mvs/ihascvt.h>

#define __asm__(...)                    /* STIMER and WAIT in main()         */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#define main ufsd_main
#include "../../src/ufsd.c"
#undef main
#define SRVSTUB_OWN_KEY
#define SRVSTUB_OWN_ESTAE
#include "srvstub.h"

static UFSD_ANCHOR g_anchor;
static UFSREQ      g_reqs[UFSD_REQ_POOL_COUNT];
static UFSD_STC    g_ufsd;
static SVCENTRY    g_slot;              /* the SVC table entry               */
static char        g_module[16];        /* "the routine": only its address   */
static SSCT        g_ssct;

static unsigned    g_settles_given;     /* settles since the slot came back  */
static unsigned    g_given_first;       /* ... when the module was unloaded  */
static unsigned    g_count_late;        /* a caller shows during that settle */
static unsigned    g_unloaded;
static unsigned    g_csa_freed;
static unsigned    g_kept;              /* UFSD098W                          */
static unsigned    g_complete;          /* UFSD099I                          */
static unsigned    g_flags_unload;      /* the anchor flags at the unload    */

/* where the stop is cancelled */
enum {
    AT_NOWHERE, AT_DRAIN, AT_SSCT, AT_UNLOAD, AT_CSA, AT_KEPT
};

static void       *g_exit;              /* what ESTAE holds                  */
static void       *g_exit_data;
static unsigned    g_cancel_at;
static unsigned    g_entered;           /* the exit was entered              */
static int         g_percolated;
static int         g_no_key;            /* __super fails                     */
static jmp_buf     g_cancelled;
static UFSD_ANCHOR g_after;             /* the anchor as the exit found it   */

/* ---- ESTAE, the key window and the cancel ----------------------- */

int
__estae(ESTAE_OP op, void *fp, void *udata)
{
    g_exit      = (op == ESTAE_DELETE) ? NULL : fp;
    g_exit_data = (op == ESTAE_DELETE) ? NULL : udata;
    return 0;
}

/* RTM enters the exit with the parameter pair of libc370; the stop is over */
static void
cancel(void)
{
    void *param[2];
    SDWA  sdwa;

    g_cancel_at = AT_NOWHERE;
    g_after     = g_anchor;
    if (g_exit) {
        param[0]      = g_exit;
        param[1]      = g_exit_data;
        sdwa.SDWAPARM = param;
        sdwa.SDWARCDE = 99;
        g_entered++;
        ((void (*)(SDWA *))g_exit)(&sdwa);
        g_percolated = (sdwa.SDWARCDE == SDWACWT);
    }
    longjmp(g_cancelled, 1);
}

/* The CSA is no longer this server's: whatever stands there now, the exit
** must find no way to it. */
static void
cancel_gone(void)
{
    g_anchor.flags     = UFSD_ANCHOR_ACTIVE | UFSD_ANCHOR_QUIESCE;
    g_anchor.svc_taken = 0U;
    cancel();
}

int
__super(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey;
    if (savekey) *savekey = 0x80;
    return g_no_key;
}

int
__prob(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey; (void)savekey;
    /* the window of the kept path that has just taken QUIESCE off */
    if (g_cancel_at == AT_KEPT && g_anchor.flags == 0U)
        cancel_gone();
    return 0;
}

/* ---- what the stop calls ---------------------------------------- */

int
ecb_timed_wait(ECB *ecb, unsigned bintvl, unsigned postcode)
{
    (void)ecb; (void)postcode;
    if (g_cancel_at == AT_DRAIN)
        cancel();
    if (bintvl == UFSD_DRAIN_SETTLE && !g_anchor.svc_taken) {
        g_settles_given++;
        g_anchor.inflight += g_count_late;  /* came in just before */
        g_count_late = 0;
    }
    return 0;
}

void
wtof(const char *t, ...)
{
    if (strncmp(t, "UFSD098W", 8) == 0) g_kept++;
    if (strncmp(t, "UFSD099I", 8) == 0) g_complete++;
}

void
ufsd_svc_unload(UFSD_ANCHOR *anchor)
{
    if (g_cancel_at == AT_UNLOAD)
        cancel_gone();
    anchor->svc_lpa = NULL;
    g_unloaded++;
    g_flags_unload = anchor->flags;
    g_given_first = g_settles_given;
}

void
ufsd_csa_free(UFSD_ANCHOR *anchor)
{
    (void)anchor;
    if (g_cancel_at == AT_CSA)
        cancel_gone();
    g_csa_freed++;
}

void
ufsd_ssct_free(UFSD_ANCHOR *anchor)
{
    if (g_cancel_at == AT_SSCT)
        cancel();                       /* still chained, nothing freed     */
    anchor->ssct = NULL;
}

/* ---- what only main() calls, for the linker --------------------- */

COM  *__gtcom(void)                  { return NULL; }
CIB  *__cibget(void)                 { return NULL; }

int
ecb_timed_waitlist(ECB **ecblist, ECB *timeecb, unsigned bintvl,
                   unsigned postcode)
{
    (void)ecblist; (void)timeecb; (void)bintvl; (void)postcode;
    return 0;
}

UFSD_ANCHOR *ufsd_anchor_alloc(void)          { return NULL; }
UFSREQ *ufsd_dequeue(UFSD_ANCHOR *a)          { (void)a; return NULL; }
void ufsd_dispatch(UFSD_ANCHOR *a, UFSREQ *r) { (void)a; (void)r; }
int  ufsd_process_cib(UFSD_STC *u, CIB *cib)  { (void)u; (void)cib; return 0; }

UFSD_FLKTAB *
ufsd_flk_create(UFSD_FLKPOST post, UFSD_FLKSWEEP sweep, UFSD_FLKALIVE alive)
{
    (void)post; (void)sweep; (void)alive;
    return NULL;
}

/* ---- the fixture ------------------------------------------------ */

/* a running server with its slot, nobody in the routine */
static void
fixture(void)
{
    memset(&g_anchor, 0, sizeof g_anchor);
    memset(g_reqs, 0, sizeof g_reqs);
    memset(&g_ufsd, 0, sizeof g_ufsd);
    memset(&g_slot, 0, sizeof g_slot);
    memcpy(g_anchor.eye, "UFSDANCR", 8);
    g_anchor.flags         = UFSD_ANCHOR_ACTIVE;
    g_anchor.req_pool_base = g_reqs;
    g_anchor.total_reqs    = UFSD_REQ_POOL_COUNT;
    g_anchor.ssct          = &g_ssct;
    g_anchor.svc_lpa       = g_module;
    g_anchor.svc_no        = 238U;
    g_anchor.svc_taken     = 1U;
    g_anchor.svc_slot      = &g_slot;
    g_anchor.svc_epa       = g_module;
    g_slot.svcepa          = g_module;  /* svc_saved: an entry of zeros      */
    g_ufsd.anchor          = &g_anchor;
    g_settles_given = 0;
    g_given_first = 0;
    g_count_late = 0;
    g_unloaded = 0;
    g_csa_freed = 0;
    g_kept = 0;
    g_complete = 0;
    g_flags_unload = 0;
    memcpy(g_ufsd.eye, "**UFSD**", 8);
    g_cancel_at = AT_NOWHERE;
    g_entered = 0;
    g_percolated = 0;
    g_no_key = 0;
    __estae(ESTAE_CREATE, (void *)ufsd_recover, &g_ufsd); /* as main() does */
}

/* stop, cancelled at `where` */
static void
stop_cancelled(unsigned where)
{
    g_cancel_at = where;
    if (!setjmp(g_cancelled))
        ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
}

static void
test_nobody(void)
{
    fixture();
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);

    CHECK_EQ((int)g_anchor.svc_taken, 0, "nobody: the slot is given back");
    CHECK_EQ((int)g_unloaded, 1, "nobody: the routine is unloaded");
    CHECK_EQ((int)g_given_first, 1,
             "nobody: the settle time passes between the slot and the free");
    CHECK_EQ((int)g_csa_freed, 1, "nobody: the CSA is freed");
    CHECK_EQ((int)g_kept, 0, "nobody: no UFSD098W");
}

static void
test_late_caller(void)
{
    fixture();
    g_count_late = 1U;
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);

    CHECK_EQ((int)g_anchor.svc_taken, 0, "late: the slot is given back");
    CHECK_EQ((int)g_unloaded, 0, "late: the routine stays");
    CHECK_EQ((int)g_csa_freed, 0, "late: the CSA stays");
    CHECK_EQ((int)g_kept, 1, "late: UFSD098W");
    CHECK_EQ((int)g_complete, 1, "late: the stop ends");
}

/* a drain that ran out keeps the CSA anyway: no further wait */
static void
test_drain_ran_out(void)
{
    fixture();
    g_anchor.inflight = 1U;
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);

    CHECK_EQ((int)g_anchor.svc_taken, 0, "ran out: the slot is given back");
    CHECK_EQ((int)g_settles_given, 0, "ran out: nothing more is waited for");
    CHECK_EQ((int)g_unloaded, 0, "ran out: the routine stays");
    CHECK_EQ((int)g_kept, 1, "ran out: UFSD098W");
}

/* a normal stop sets QUIESCE where it clears ACTIVE, keeps it while it
** frees, and takes it off when it keeps the CSA; an abend does not set it */
static void
test_quiesce(void)
{
    fixture();
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
    CHECK_EQ((int)g_flags_unload, (int)UFSD_ANCHOR_QUIESCE,
             "freed: QUIESCE and not ACTIVE while it frees");

    fixture();
    g_anchor.inflight = 1U;             /* the CSA is kept (UFSD098W)        */
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
    CHECK_EQ((int)g_anchor.flags, 0, "kept: neither flag is left");

    fixture();
    g_slot.svcepa = &g_slot;            /* not ours any more (UFSD170W)      */
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
    CHECK_EQ((int)g_unloaded, 0, "not given back: the CSA stays");
    CHECK_EQ((int)g_anchor.flags, 0, "not given back: neither flag is left");

    fixture();
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_ABEND);
    CHECK_EQ((int)g_anchor.flags, 0, "abend: QUIESCE is not set");
}

/* cancelled while the anchor is this server's: the door is shut */
static void
test_cancel_before(void)
{
    static const unsigned where[2] = { AT_DRAIN, AT_SSCT };
    unsigned i;

    for (i = 0; i < 2U; i++) {
        fixture();
        g_anchor.inflight = (where[i] == AT_DRAIN) ? 1U : 0U;
        stop_cancelled(where[i]);

        CHECK_EQ((int)g_entered, 1, "before: an exit is there");
        CHECK_EQ(g_percolated, 1, "before: it percolates");
        CHECK_EQ((int)g_anchor.flags, 0, "before: QUIESCE and ACTIVE are off");
        CHECK_EQ((int)g_anchor.svc_taken, 0, "before: the slot is given back");
        CHECK(g_slot.svcepa == NULL, "before: the entry is what was found");
        CHECK_EQ((int)g_unloaded, 0, "before: nothing is unloaded");
        CHECK_EQ((int)g_csa_freed, 0, "before: nothing is freed");
    }
}

/* cancelled after the stop has forgotten the anchor: nothing is written */
static void
test_cancel_after(void)
{
    static const unsigned where[3] = { AT_UNLOAD, AT_CSA, AT_KEPT };
    unsigned i;

    for (i = 0; i < 3U; i++) {
        fixture();
        g_anchor.inflight = (where[i] == AT_KEPT) ? 1U : 0U;
        stop_cancelled(where[i]);

        CHECK_EQ((int)g_entered, 1, "after: an exit is there");
        CHECK_EQ(g_percolated, 1, "after: it percolates");
        CHECK(memcmp(&g_anchor, &g_after, sizeof g_anchor) == 0,
              "after: the anchor is not written");
    }
}

/* every way back from the stop takes the exit with it: its parameter is on
** the stack of main().  An abend has none of its own in the stop. */
static void
test_exit_gone(void)
{
    fixture();
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
    CHECK(g_exit == NULL, "freed: no exit left");

    fixture();
    g_anchor.inflight = 1U;
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
    CHECK(g_exit == NULL, "kept: no exit left");

    fixture();
    g_no_key = 1;                       /* UFSD097E */
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_NORMAL);
    CHECK(g_exit == NULL, "no key 0: no exit left");

    fixture();
    ufsd_shutdown(&g_ufsd, UFSD_SHUT_ABEND);
    CHECK(g_exit == NULL, "abend: no exit left");
}

int
main(void)
{
    test_cancel_before();
    test_cancel_after();
    test_exit_gone();
    test_nobody();
    test_late_caller();
    test_drain_ran_out();
    test_quiesce();
    return mbt_test_summary("TSTUFSST");
}
