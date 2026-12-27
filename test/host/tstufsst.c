/* TSTUFSST.C - the settle time of the stop (src/ufsd.c, ufsd#520) and the
** flag that keeps a reclaim off it (ufsd#577)
**
** Host-only.  As long as the SVC slot names the routine, a program can enter
** it, also after the drain of the stop has found nobody.  So ufsd_shutdown()
** lets 0.20 s pass after it has given the slot back, before it frees the
** routine, and reads the in-flight count again: a caller still there keeps the
** common storage (UFSD098W).
**
** ufsd.c is included whole and ufsd#svr.c is the real one.  The drain, the
** restore and the order of the teardown are what runs on the target; all
** other parts of the server are stand-ins.  main() is compiled under another
** name and not called, and its MVS assembler statements are left out.  The
** state is file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <ibm/mvs/ihascvt.h>

#define __asm__(...)                    /* STIMER and WAIT in main()         */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#define main ufsd_main
#include "../../src/ufsd.c"
#undef main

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

/* ---- what the stop calls ---------------------------------------- */

int
ecb_timed_wait(ECB *ecb, unsigned bintvl, unsigned postcode)
{
    (void)ecb; (void)postcode;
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
    anchor->svc_lpa = NULL;
    g_unloaded++;
    g_flags_unload = anchor->flags;
    g_given_first = g_settles_given;
}

void ufsd_csa_free(UFSD_ANCHOR *anchor)     { (void)anchor; g_csa_freed++; }
void ufsd_anchor_free(UFSD_ANCHOR *anchor)  { (void)anchor; }
void ufsd_ssct_free(UFSD_ANCHOR *anchor)    { anchor->ssct = NULL; }
void ufsd_gft_free(UFSD_ANCHOR *anchor)     { (void)anchor; }
void ufsd_sess_free(UFSD_ANCHOR *anchor)    { (void)anchor; }
void ufsd_flk_destroy(UFSD_FLKTAB *tab)     { (void)tab; }
void ufsd_ufs_term(UFSD_STC *stc, int abend) { (void)stc; (void)abend; }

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

int  __issup(void)                              { return 0; }
int  __estae(ESTAE_OP op, void *fp, void *udata)
{ (void)op; (void)fp; (void)udata; return 0; }
void __xmpost(void *ascb, void *ecb, unsigned postcode)
{ (void)ascb; (void)ecb; (void)postcode; }
int  ufsd_client_alive(const UFSREQ *req)       { (void)req; return 1; }

/* ---- what only main() calls, for the linker --------------------- */

void *__ascb(unsigned asid)          { (void)asid; return NULL; }
COM  *__gtcom(void)                  { return NULL; }
int   __cibset(unsigned count)       { (void)count; return 0; }
CIB  *__cibget(void)                 { return NULL; }
int   __cibdel(CIB *cib)             { (void)cib; return 0; }
int   __isauth(void)                 { return 0; }
int   clib_apf_setup(const char *pgm) { (void)pgm; return 0; }
const char *libc370_version(void)    { return ""; }

int
ecb_timed_waitlist(ECB **ecblist, ECB *timeecb, unsigned bintvl,
                   unsigned postcode)
{
    (void)ecblist; (void)timeecb; (void)bintvl; (void)postcode;
    return 0;
}

UFSD_ANCHOR *ufsd_anchor_alloc(void)          { return NULL; }
int  ufsd_csa_init(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_ssct_init(UFSD_ANCHOR *a)           { (void)a; return 0; }
int  ufsd_svc_load(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_svc_take(UFSD_ANCHOR *a, unsigned n) { (void)a; (void)n; return 0; }
int  ufsd_sess_init(UFSD_ANCHOR *a)           { (void)a; return 0; }
int  ufsd_gft_init(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_ufs_init(UFSD_STC *stc)             { (void)stc; return 0; }
int  ufsd_reclaim(int force)                  { (void)force; return 0; }
UFSREQ *ufsd_dequeue(UFSD_ANCHOR *a)          { (void)a; return NULL; }
void ufsd_dispatch(UFSD_ANCHOR *a, UFSREQ *r) { (void)a; (void)r; }
void ufsd_server_ecb_reset(UFSD_ANCHOR *a)    { (void)a; }
int  ufsd_process_cib(UFSD_STC *u, CIB *cib)  { (void)u; (void)cib; return 0; }
unsigned ufsd_sweep_orphans(UFSD_ANCHOR *a)   { (void)a; return 0; }
unsigned ufsd_sess_cleanup(UFSD_ANCHOR *a)    { (void)a; return 0; }
unsigned ufsd_flk_drop_gone(UFSD_ANCHOR *a)   { (void)a; return 0; }
int  ufsd_sess_alive(UFSD_ANCHOR *a, unsigned token)
{ (void)a; (void)token; return 1; }
void ufsd_flk_post(UFSD_ANCHOR *a, UFSREQ *r, int rc)
{ (void)a; (void)r; (void)rc; }

UFSD_FLKTAB *
ufsd_flk_create(UFSD_FLKPOST post, UFSD_FLKSWEEP sweep, UFSD_FLKALIVE alive)
{
    (void)post; (void)sweep; (void)alive;
    return NULL;
}

int
ufsd_idr_load(UFSD_STC *stc, UFSD_IDTAB **out, UFSD_IDINFO *info)
{
    (void)stc; (void)out; (void)info;
    return 0;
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

int
main(void)
{
    test_nobody();
    test_late_caller();
    test_drain_ran_out();
    test_quiesce();
    return mbt_test_summary("TSTUFSST");
}
