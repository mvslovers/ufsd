/* TSTUFSSE.C - a session belongs to the job in the address space that opened
** it (#309, #313)
**
** Host-only.  Links the real src/ufsd#ses.c (and ufsd#own.c) and drives the
** session lookup, SESS_CLOSE and SETUSER the way ufsd_dispatch does: with a
** request that carries a token and the caller's ASCB and ASID.  The sessions
** are set up in the table by hand, as the open leaves them, so that the test
** does not read the ASVT through absolute storage; what the open records is
** (who.ascb, client_asid), and that is what the lookup compares.
**
** The case: a token that names an active session, presented by another
** address space -- another ASCB, another ASID, or both -- finds nothing, and
** neither does a close or a SETUSER with it, so that the session, its open
** files and its identity are unchanged.  The same token from the opening
** address space is accepted.  A wrong token from the right address space,
** a token of a closed session and a request that carries no token stay
** refused as before.
**
** #313: an address space can run more than one job (an initiator keeps its
** ASCB and ASID from job to job), so the session is bound to the job as well.
** The SVC routine stamps the job id of the caller on every request; the lookup
** refuses a request whose job id and the recorded one are both known and
** differ, also from the right ASCB and ASID.  When either side is unknown
** (all zero) the address space alone decides.  Refusals are counted per
** address space and a trace entry says so after a few of them.
**
** #467: a client that was running while UFSD was stopped and started again
** still holds its token.  Two starts of the server are played through
** ufsd_sess_init and ufsd_sess_open, with a clock the test sets: the second
** server must not issue the token of the first, and every use of the old one
** is refused.
**
** The table and the counters are file statics: this is a test, not an AC(1)
** module.
*/

#include <mbtcheck.h>
#include <stdlib.h>
#include <string.h>

#include "ufsd.h"
#include <ext/time64.h>

#define ASCB_A  0x00F01000U
#define ASCB_B  0x00F02000U
#define ASID_A  0x0021U
#define ASID_B  0x0022U

/* Stand-ins for what ufsd#ses.c calls and this test does not run. */
static uclock64_t g_clock;              /* what the TOD clock shows */
uclock64_t uclock64(void) { return g_clock; }
void wtof(const char *text, ...) { (void)text; }
static unsigned g_rept_n, g_rept_asid, g_rept_count;
void ufsd_trace(UFSD_ANCHOR *a, unsigned short f, unsigned x, unsigned short y)
{
    (void)a;
    if (f == UFSD_T_BADREPT) {
        g_rept_n++;
        g_rept_asid  = x;
        g_rept_count = y;
    }
}
int  ufsd_nam_close(UFSD_ANCHOR *a, unsigned gidx)
{ (void)a; (void)gidx; return 0; }
void ufsd_gft_release(UFSD_ANCHOR *a, unsigned idx) { (void)a; (void)idx; }
void ufsd_flk_close(UFSD_ANCHOR *a, unsigned gidx) { (void)a; (void)gidx; }
unsigned ufsd_flk_abandon(UFSD_ANCHOR *a, unsigned token)
{ (void)a; (void)token; return 0; }
int  __super(unsigned char key, unsigned char *save)
{ (void)key; (void)save; return 0; }
int  __prob(unsigned char key, unsigned char *save)
{ (void)key; (void)save; return 0; }

/* ufsd#ses.c keeps an ASCB in an unsigned, as the 31-bit target does; the host
** has 64-bit pointers, and the ASCB values here are small enough to survive it.
** There is no CVT on the host. */
#define UFSD_CVT ((CVT *)0)
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#include "../../src/ufsd#ses.c"

static UFSD_ANCHOR g_anchor;
static UFSD_SESSION g_tab[4];
static UFSD_STC     g_stc;

/* A session as the open of a client in ASCB `ascb`, ASID `asid` leaves it. */
static unsigned
make_session(unsigned slot, unsigned serial, unsigned ascb, unsigned asid,
             const char *user)
{
    UFSD_SESSION *s = &g_tab[slot];
    int           j;

    memset(s, 0, sizeof(*s));
    memcpy(s->eye, "UFSDSESS", 8);
    s->token       = ((slot + 1U) << 16) | serial;
    s->client_asid = asid;
    s->who.ascb    = ascb;
    s->flags       = UFSD_SESS_ACTIVE;
    s->ufs         = calloc(1, sizeof(UFSD_UFS));
    strcpy(s->owner, user);
    for (j = 0; j < UFSD_MAX_FD; j++)
        s->fd_table[j].gfile_idx = UFSD_FD_UNUSED;
    return s->token;
}

static UFSREQ
req(unsigned token, unsigned ascb, unsigned asid)
{
    UFSREQ r;

    memset(&r, 0, sizeof(r));
    r.session_token = token;
    r.client_ascb   = (void *)(size_t)ascb;
    r.client_asid   = asid;
    return r;
}

/* The same, with the JES job id the SVC routine stamped on the request. */
static UFSREQ
req_job(unsigned token, unsigned ascb, unsigned asid, const char *jobid)
{
    UFSREQ r = req(token, ascb, asid);

    if (jobid) memcpy(r.client_jobid, jobid, 8);
    return r;
}

static void
set_job(unsigned slot, const char *jobid)
{
    memset(g_tab[slot].who.jobid, 0, 8);
    if (jobid) memcpy(g_tab[slot].who.jobid, jobid, 8);
}

static void
setuser_data(UFSREQ *r, const char *user)
{
    memset(r->data, 0, 18);
    strcpy((char *)r->data, user);
    r->data_len = 18U;
}

/* One start of the server, as far as sessions go: main() clears UFSD_STC,
** then the session table is set up.  `now` is what the clock shows. */
static void
server_start(uclock64_t now)
{
    memset(&g_stc, 0, sizeof(g_stc));
    memset(&g_anchor, 0, sizeof(g_anchor));
    g_anchor.server_stc = &g_stc;
    g_clock = now;
    CHECK(ufsd_sess_init(&g_anchor) == 0, "restart: the session table is set up");
}

/* The open of the job JOB00041 in ASCB_A; returns the token, 0 on failure. */
static unsigned
open_session(void)
{
    UFSREQ   r = req_job(0, ASCB_A, ASID_A, "JOB00041");
    unsigned token = 0;

    CHECK(ufsd_sess_open(&g_anchor, &r, &token) == UFSD_RC_OK,
          "restart: a session is opened");
    return token;
}

/* #467: the same job, in the same address space, before and after a restart. */
static void
test_token_after_restart(void)
{
    UFSD_SESSION *sess;
    unsigned      old, token;
    UFSREQ        r;

    server_start(1000000000ULL);
    old = open_session();
    ufsd_sess_free(&g_anchor);

    server_start(1090000000ULL);        /* 90 seconds later */
    token = open_session();
    printf("  token before the restart %08X, after it %08X\n", old, token);
    CHECK((token >> 16) == (old >> 16), "restart: the same slot again");
    CHECK(token != old, "restart: the new server does not issue the old token");

    r = req_job(token, ASCB_A, ASID_A, "JOB00041");
    sess = ufsd_sess_find(&g_anchor, &r);
    CHECK(sess != NULL, "restart: the new token finds the new session");
    if (sess == NULL) return;

    r = req_job(old, ASCB_A, ASID_A, "JOB00041");
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL,
          "restart: the old token finds no session");
    setuser_data(&r, "MALLORY");
    r.client_flags = UFSREQ_CF_AUTH;
    CHECK(ufsd_sess_setuser(&g_anchor, &r) == UFSD_RC_BADSESS,
          "restart: SETUSER with the old token is refused");
    r = req_job(old, ASCB_A, ASID_A, "JOB00041");
    CHECK(ufsd_sess_close(&g_anchor, &r) == UFSD_RC_BADSESS,
          "restart: SESS_CLOSE with the old token is refused");
    CHECK((sess->flags & UFSD_SESS_ACTIVE) != 0 && sess->token == token
          && sess->ufs != NULL && strcmp(sess->owner, "MALLORY") != 0,
          "restart: the new session is unchanged");
    ufsd_sess_free(&g_anchor);
}

int
main(void)
{
    unsigned tok_a, tok_b, tok, i;
    UFSREQ   r;

    memset(&g_anchor, 0, sizeof(g_anchor));
    g_anchor.sessions     = g_tab;
    g_anchor.max_sessions = 4U;
    g_anchor.server_stc   = &g_stc;

    tok_a = make_session(0, 0x1234U, ASCB_A, ASID_A, "ALICE");
    tok_b = make_session(1, 0x1235U, ASCB_B, ASID_B, "BOB");

    /* The lookup */
    r = req(tok_a, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[0], "the opening address space finds its session");
    r = req(tok_b, ASCB_B, ASID_B);
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[1], "a second client finds its own session");

    r = req(tok_a, ASCB_B, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "the right token from another ASCB finds nothing");
    r = req(tok_a, ASCB_A, ASID_B);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "the right token from another ASID finds nothing");
    r = req(tok_a, ASCB_B, ASID_B);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "the right token from another address space finds nothing");
    r = req(tok_b, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "the token of the second session from the first address space");

    r = req(0, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "token 0 finds nothing");
    r = req(tok_a + 1U, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "a wrong serial from the right address space finds nothing");
    r = req(0x00090001U, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "a slot beyond the table finds nothing");
    r = req(((3U) << 16) | 1U, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "an inactive slot finds nothing");
    CHECK(ufsd_sess_find(&g_anchor, NULL) == NULL, "no request finds nothing");

    /* SETUSER */
    r = req(tok_a, ASCB_B, ASID_B);
    setuser_data(&r, "MALLORY");
    CHECK(ufsd_sess_setuser(&g_anchor, &r) == UFSD_RC_BADSESS, "SETUSER from another address space is refused");
    CHECK(strcmp(g_tab[0].owner, "ALICE") == 0, "... and the identity of the session is unchanged");
    r = req(tok_a, ASCB_A, ASID_A);
    setuser_data(&r, "CAROL");
    CHECK(ufsd_sess_setuser(&g_anchor, &r) == UFSD_RC_PERM,
          "SETUSER from the opening address space but not authorized is EPERM (#288)");
    CHECK(strcmp(g_tab[0].owner, "ALICE") == 0, "... and the identity is unchanged");
    r.client_flags = UFSREQ_CF_AUTH;
    CHECK(ufsd_sess_setuser(&g_anchor, &r) == UFSD_RC_OK, "SETUSER from the opening address space, authorized, is accepted");
    CHECK(strcmp(g_tab[0].owner, "CAROL") == 0, "... and takes effect");

    /* SESS_CLOSE */
    r = req(tok_a, ASCB_B, ASID_B);
    CHECK(ufsd_sess_close(&g_anchor, &r) == UFSD_RC_BADSESS, "SESS_CLOSE from another address space is refused");
    CHECK((g_tab[0].flags & UFSD_SESS_ACTIVE) != 0 && g_tab[0].ufs != NULL, "... and the session is still open");
    r = req(tok_a, ASCB_A, ASID_A);
    CHECK(ufsd_sess_close(&g_anchor, &r) == UFSD_RC_OK, "SESS_CLOSE from the opening address space is accepted");
    r = req(tok_a, ASCB_A, ASID_A);
    CHECK(ufsd_sess_close(&g_anchor, &r) == UFSD_RC_BADSESS, "the token of a closed session is refused");

    /* #313: the same address space, another job */
    tok_a = make_session(0, 0x2000U, ASCB_A, ASID_A, "ALICE");
    set_job(0, "JOB00041");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00041");
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[0], "the job that opened the session finds it");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "the same address space under another job finds nothing");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
    setuser_data(&r, "MALLORY");
    CHECK(ufsd_sess_setuser(&g_anchor, &r) == UFSD_RC_BADSESS, "SETUSER from another job is refused");
    CHECK(strcmp(g_tab[0].owner, "ALICE") == 0, "... and the identity of the session is unchanged");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
    CHECK(ufsd_sess_close(&g_anchor, &r) == UFSD_RC_BADSESS, "SESS_CLOSE from another job is refused");
    CHECK((g_tab[0].flags & UFSD_SESS_ACTIVE) != 0, "... and the session is still open");
    r = req_job(tok_a, ASCB_B, ASID_B, "JOB00041");
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "the right job id from another address space finds nothing");

    /* an unknown job id on either side leaves the address space to decide */
    r = req(tok_a, ASCB_A, ASID_A);
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[0], "no job id on the request: the address space decides");
    r = req(tok_a, ASCB_B, ASID_B);
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "... and refuses another address space");
    set_job(0, NULL);
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00099");
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[0], "no job id recorded: the address space decides");
    r = req_job(tok_a, ASCB_B, ASID_A, "JOB00099");
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "... and refuses another address space");

    /* the same token from the same job under SESS_CLOSE */
    set_job(0, "JOB00041");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00041");
    CHECK(ufsd_sess_close(&g_anchor, &r) == UFSD_RC_OK, "SESS_CLOSE from the job that opened the session is accepted");

    /* #313: refusals are counted per address space, and said once in a while.
    ** What the checks above refused came from ASID_A and ASID_B in some
    ** number; count from a clean table. */
    memset(g_stc.badsess, 0, sizeof(g_stc.badsess));
    g_rept_n = 0U;
    tok_a = make_session(0, 0x3000U, ASCB_A, ASID_A, "ALICE");
    set_job(0, "JOB00041");
    for (i = 1U; i <= 4U; i++) {
        r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
        (void)ufsd_sess_find(&g_anchor, &r);
    }
    CHECK(g_rept_n == 0U, "four refusals from one address space: no trace entry yet");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00041");
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[0], "an accepted request is not counted");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
    (void)ufsd_sess_find(&g_anchor, &r);
    CHECK(g_rept_n == 1U && g_rept_asid == ASID_A && g_rept_count == 5U, "the fifth: a trace entry with the ASID and the count");
    for (i = 6U; i <= 10U; i++) {
        r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
        (void)ufsd_sess_find(&g_anchor, &r);
    }
    CHECK(g_rept_n == 2U && g_rept_count == 10U, "and again at the tenth, not in between");
    r = req(tok_b, ASCB_A, ASID_B);
    (void)ufsd_sess_find(&g_anchor, &r);
    CHECK(g_rept_n == 2U, "another address space has a count of its own");
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00041");
    CHECK(ufsd_sess_find(&g_anchor, &r) == &g_tab[0], "the session is untouched by the refusals");

    /* no STC block: refused all the same */
    g_anchor.server_stc = NULL;
    r = req_job(tok_a, ASCB_A, ASID_A, "JOB00042");
    CHECK(ufsd_sess_find(&g_anchor, &r) == NULL, "without counters the request is refused all the same");
    g_anchor.server_stc = &g_stc;

    /* The other session was never touched */
    tok = g_tab[1].token;
    CHECK(tok == tok_b && strcmp(g_tab[1].owner, "BOB") == 0, "the second session is unchanged");

    test_token_after_restart();

    return mbt_test_summary("TSTUFSSE");
}
