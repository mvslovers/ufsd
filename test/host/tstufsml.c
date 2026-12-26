/* TSTUFSML.C - the main loop reads its console under load (src/ufsd.c, ufsd#489)
**
** Host-only.  A client that is posted can queue its next request before the
** server has emptied the queue.  A main loop that serves until the queue is
** empty then never reads F UFSD or P UFSD.  Here the queue stays filled for
** CLIENT_REQUESTS requests and a command is waiting from the first one on.
**
** ufsd.c is included whole and main() is run; ufsd#svr.c is the real one and
** all other parts of the server are stand-ins.  The MVS assembler statements
** of main() are left out.  A parked FLOCK makes main() wait through
** ecb_timed_waitlist(), where the test sees a WAIT taken while requests are
** left.  The state is file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <ibm/mvs/ihascvt.h>

#define __asm__(...)                    /* STIMER and WAIT in main()         */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#define main ufsd_main
#include "../../src/ufsd.c"
#undef main

#define CLIENT_REQUESTS 10000U          /* then the clients are cancelled    */

static UFSD_ANCHOR g_anchor;
static UFSREQ      g_req;
static UFSD_FLKTAB g_flk;
static COM         g_com;
static unsigned    g_com_ecb;
static unsigned    g_cib;               /* only its address                  */

static unsigned    g_dispatched;
static unsigned    g_commands;
static unsigned    g_served_before_command;
static unsigned    g_waits_with_backlog;

/* ---- the clients and the operator ------------------------------- */

/* clients that queue their next request at once: the queue stays filled */
UFSREQ *
ufsd_dequeue(UFSD_ANCHOR *a)
{
    if (g_dispatched >= CLIENT_REQUESTS) {
        a->req_head = NULL;
        return NULL;
    }
    a->req_head = (g_dispatched + 1U < CLIENT_REQUESTS) ? &g_req : NULL;
    return &g_req;
}

void
ufsd_dispatch(UFSD_ANCHOR *a, UFSREQ *r)
{
    (void)a; (void)r;
    g_dispatched++;
}

/* the operator's command arrives once the first request has been served */
CIB *
__cibget(void)
{
    if (g_dispatched == 0U || g_commands > 0U) return NULL;
    return (CIB *)&g_cib;
}

int
ufsd_process_cib(UFSD_STC *u, CIB *cib)
{
    (void)cib;
    g_commands++;
    g_served_before_command = g_dispatched;
    u->flags &= ~UFSD_ACTIVE;               /* as P UFSD does */
    return 0;
}

int
ecb_timed_waitlist(ECB **ecblist, ECB *timeecb, unsigned bintvl,
                   unsigned postcode)
{
    (void)ecblist; (void)timeecb; (void)bintvl; (void)postcode;
    if (g_anchor.req_head != NULL) g_waits_with_backlog++;
    return 0;
}

/* ---- the rest of the server ------------------------------------- */

int
ecb_timed_wait(ECB *ecb, unsigned bintvl, unsigned postcode)
{
    (void)ecb; (void)bintvl; (void)postcode;
    return 0;
}

void wtof(const char *t, ...)               { (void)t; }

void ufsd_svc_unload(UFSD_ANCHOR *anchor)   { (void)anchor; }
void ufsd_csa_free(UFSD_ANCHOR *anchor)     { (void)anchor; }
void ufsd_anchor_free(UFSD_ANCHOR *anchor)  { (void)anchor; }
void ufsd_ssct_free(UFSD_ANCHOR *anchor)    { (void)anchor; }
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

void *__ascb(unsigned asid)          { (void)asid; return NULL; }
COM  *__gtcom(void)                  { return &g_com; }
int   __cibset(unsigned count)       { (void)count; return 0; }
int   __cibdel(CIB *cib)             { (void)cib; return 0; }
int   __isauth(void)                 { return 0; }
int   clib_apf_setup(const char *pgm) { (void)pgm; return 0; }
const char *libc370_version(void)    { return ""; }

UFSD_ANCHOR *ufsd_anchor_alloc(void)          { return &g_anchor; }
int  ufsd_csa_init(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_ssct_init(UFSD_ANCHOR *a)           { (void)a; return 0; }
int  ufsd_svc_load(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_svc_take(UFSD_ANCHOR *a, unsigned n) { (void)a; (void)n; return 0; }
int  ufsd_sess_init(UFSD_ANCHOR *a)           { (void)a; return 0; }
int  ufsd_gft_init(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_ufs_init(UFSD_STC *stc)             { (void)stc; return 0; }
int  ufsd_reclaim(int force)                  { (void)force; return 0; }
void ufsd_server_ecb_reset(UFSD_ANCHOR *a)    { (void)a; }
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
    return &g_flk;
}

int
ufsd_idr_load(UFSD_STC *stc, UFSD_IDTAB **out, UFSD_IDINFO *info)
{
    (void)stc; (void)out; (void)info;
    return 0;
}

int
main(void)
{
    char  name[] = "UFSD";
    char *argv[] = { name, NULL };

    g_com.comecbpt = &g_com_ecb;
    g_flk.nwait    = 1U;            /* a parked FLOCK: the WAIT has a timer */

    CHECK_EQ(ufsd_main(1, argv), 0, "the server starts and stops");
    CHECK_EQ((int)g_commands, 1, "the command is read");
    CHECK(g_served_before_command < 1000U,
          "the command is read while the clients still call");
    CHECK_EQ((int)g_waits_with_backlog, 0,
             "no WAIT while requests are left on the queue");
    return mbt_test_summary("TSTUFSML");
}
