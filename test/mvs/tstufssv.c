/* TSTUFSSV.C - the SVC transport, from an unauthorized caller (plan-2.0 C.10)
**
** MVS-only, against a RUNNING UFSD.  The program is not authorized (no
** AC(1), no APF library, problem state, key 8), which is the whole point
** of the SVC: everything that needs authority happens on the other side of
** it.  It checks, one by one, what C.10 asks of the transport:
**
**   - the routine is where the anchor says, in the table slot the anchor
**     names, as a type 3 entry that asks for no lock and no APF
**   - an unauthorized caller gets an answer
**   - a parameter list that is not the caller's to store into -- the anchor
**     itself, key 0 CSA, and page 0 -- ends the CALLER's task with S0C4
**     (caught here with try()), and UFSD keeps running: no request block,
**     no pool buffer and no in-flight count is left behind
**   - the same for the destination of an FREAD
**   - lengths over the limits are refused before anything is moved, with
**     a return code and the parameter list untouched
**
** Two modes serve the stop, abend and cancel script (test/stc/svcslot.sh):
**
**   PARM='PEEK n'      prints what the SVC table holds at slot n (238 if n is
**                      left out) and nothing else; UFSD need not run
**   PARM='HAMMER n'    PINGs through the SVC up to n times, as libufs would
**                      (it looks at the anchor before every call), and stops
**                      at the first refusal.  Run while UFSD is stopped or
**                      cancelled, it ends told "UFSD is going away", whether
**                      it was parked in the routine or came in after ACTIVE
**                      was cleared; the job ends with return code 0.  See
**                      hammer() for 4 and 8.
**
** The issue of the SVC is the one in client/libufs.c (libufs_svc), written
** out here so a fault in libufs cannot hide a fault in the routine.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include <mvs/recovery.h>
#include <mvs/subsys.h>
#include <ibm/mvs/cvt.h>
#include <ibm/mvs/ihascvt.h>

#include "ufsd.h"

/* Issue SVC n with R1 = plist; R15 comes back in *out.  RENT-safe: the
** number rides in R6 and EX ORs it into a stored "SVC 0". */
static void __attribute__((noinline))
svc_issue(void *plist, unsigned n, unsigned *out)
{
    __asm__ __volatile__(
        "         LR    1,%1\n"
        "         LR    6,%2\n"
        "         EX    6,TSVSV0\n"
        "         B     TSVSVX\n"
        "TSVSV0   SVC   0\n"
        "TSVSVX   ST    15,0(,%0)\n"
        :
        : "r"(out), "r"(plist), "r"(n)
        : "0", "1", "6", "15", "memory");
}

static unsigned g_svcn = UFSD_SVC_DEFAULT;

static unsigned
svc_call(void *plist)
{
    unsigned r15 = 0xDEADBEEFU;

    svc_issue(plist, g_svcn, &r15);
    return r15;
}

/* The function try() runs: the call, and the R15 it brought back */
static unsigned g_r15;

static int
call_in_try(void *plist)
{
    g_r15 = svc_call(plist);
    return 0;
}

static SVCENTRY *
slot_of(unsigned n)
{
    CVT  *cvt  = CVTPTR;
    SCVT *scvt = (SCVT *)cvt->cvtabend;

    return &((SVCTABLE *)scvt->scvtsvct)->svcentry[n];
}

static UFSD_ANCHOR *
find_anchor(void)
{
    SSCT *ssct = ssct_find(UFSD_SSNAME);

    if (!ssct) return NULL;
    return (UFSD_ANCHOR *)ssct->ssctsuse;
}

static void
fill(UFSCALL *u, unsigned func)
{
    memset(u, 0, sizeof(*u));
    memcpy(u->eye, UFSCALL_EYE, 4);
    u->func = func;
}

/* What a refused or failed call must not leave behind */
typedef struct pools {
    unsigned inflight;
    unsigned reqs;
    unsigned bufs;
} POOLS;

static void
snap(const UFSD_ANCHOR *a, POOLS *p)
{
    p->inflight = a->inflight;
    p->reqs     = a->free_count;
    p->bufs     = a->buf_count;
}

static void
check_pools(const UFSD_ANCHOR *a, const POOLS *was, const char *what)
{
    POOLS now;
    char  msg[96];

    snap(a, &now);
    snprintf(msg, sizeof msg, "%s: nothing left in flight", what);
    CHECK_EQ((int)now.inflight, (int)was->inflight, msg);
    snprintf(msg, sizeof msg, "%s: no request block lost", what);
    CHECK_EQ((int)now.reqs, (int)was->reqs, msg);
    snprintf(msg, sizeof msg, "%s: no pool buffer lost", what);
    CHECK_EQ((int)now.bufs, (int)was->bufs, msg);
}

/* S0C4 as try() reports it: 0x00sssuuu */
#define TRY_S0C4  0x000C4000

/* Where the abend happened: the PSW try() recorded, printed so that the log
** shows the instruction was inside UFSDSVC and not in this program. */
static void
say_where(const char *what, const UFSD_ANCHOR *a)
{
    const TRYINFO *ti = tryinfo();
    unsigned       ia = ti->psw[1] & 0x00FFFFFFU;
    unsigned       lo = (unsigned)a->svc_epa;
    unsigned       hi = lo + a->svc_size;

    printf("  %s: abend PSW %08X %08X, SVC routine at %08X-%08X: %s\n",
           what, ti->psw[0], ti->psw[1], lo, hi,
           (ia >= lo && ia < hi) ? "inside the routine" : "OUTSIDE it");
}

static void
test_bad_pointer(UFSD_ANCHOR *a)
{
    POOLS    was;
    int      rc;
    UFSCALL  u;

    printf("\n--- a parameter list the caller may not store into ---\n");

    snap(a, &was);
    g_r15 = 0xDEADBEEFU;
    rc = try(call_in_try, (void *)a);               /* key 0 CSA */
    CHECK_EQ(rc, TRY_S0C4, "R1 in key 0 CSA: S0C4 in the caller's own task");
    CHECK_EQ((int)g_r15, (int)0xDEADBEEFU, "R1 in key 0 CSA: the call did not return");
    say_where("R1 in key 0 CSA", a);
    check_pools(a, &was, "R1 in key 0 CSA");

    g_r15 = 0xDEADBEEFU;
    rc = try(call_in_try, (void *)0);                 /* page 0 */
    CHECK_EQ(rc, TRY_S0C4, "R1 = 0: S0C4 in the caller's own task");
    say_where("R1 = 0", a);
    check_pools(a, &was, "R1 = 0");

    /* FREAD into key 0 storage: a valid list, a destination that is not
    ** the caller's to store into */
    fill(&u, UFSREQ_FREAD);
    u.data_len = 8U;
    *(unsigned *)u.data       = 1U;
    *(unsigned *)(u.data + 4) = 4096U;
    u.buf_ptr = (void *)&a->flags;
    u.buf_len = 4096U;
    g_r15 = 0xDEADBEEFU;
    rc = try(call_in_try, (void *)&u);
    CHECK_EQ(rc, TRY_S0C4, "FREAD buf_ptr in key 0 CSA: S0C4 in the caller's own task");
    say_where("FREAD buf_ptr in key 0 CSA", a);
    CHECK_EQ(u.rc, 0, "FREAD buf_ptr in key 0 CSA: nothing stored into the list");
    check_pools(a, &was, "FREAD buf_ptr in key 0 CSA");
}

static void
test_answers(const UFSD_ANCHOR *a)
{
    POOLS    was;
    UFSCALL  u;
    unsigned r15;

    printf("\n--- an unauthorized caller is answered ---\n");

    snap(a, &was);
    fill(&u, UFSREQ_PING);
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, 0, "PING: R15 0, the server answered");
    CHECK_EQ(u.rc, UFSD_RC_OK, "PING: rc OK");
    check_pools(a, &was, "PING");

    fill(&u, UFSREQ_SESS_OPEN);
    r15 = svc_call(&u);
    CHECK(r15 == 0 && u.rc == UFSD_RC_OK && u.data_len == 4U,
          "SESS_OPEN: a token comes back");
    if (r15 == 0 && u.rc == UFSD_RC_OK) {
        unsigned token = *(unsigned *)u.data;

        fill(&u, UFSREQ_SESS_CLOSE);
        u.token = token;
        r15 = svc_call(&u);
        CHECK(r15 == 0 && u.rc == UFSD_RC_OK, "SESS_CLOSE: closed");
    }
    check_pools(a, &was, "SESS_OPEN, SESS_CLOSE");
}

/* A buffer the caller never touched is the caller's all the same.  The pages
** of a fresh GETMAIN are not backed until somebody references them, and TPROT
** answers "translation not available" (CC 3) for a page that is not in real
** storage; refusing the caller for that would turn a valid FREAD into an error
** the first time its buffer is cold.  The routine makes the page present, in
** the caller's key, before it decides.
**
** Every call gets pages of its own that nothing has referenced, and the
** offsets are chosen so that a 4096-byte buffer spans two blocks (+0x000: one
** page), three blocks in two pages (+0x200, +0x800, +0xA00), and so that the
** probes of the routine have to reach the second page whichever 2K block the
** buffer starts in.  The short buffer sits at the end of its pages: a probe
** past its last byte would fall outside what the caller offered. */
static void
cold_call(const UFSD_ANCHOR *a, unsigned func, char *where, unsigned len,
          const char *what)
{
    POOLS    was;
    UFSCALL  u;
    unsigned r15;
    char     msg[96];

    snap(a, &was);
    fill(&u, func);
    u.token    = 0x7FFF0001U;                   /* no such session: the server says so */
    u.data_len = 8U;
    *(unsigned *)u.data       = 1U;
    *(unsigned *)(u.data + 4) = len;
    u.buf_ptr  = where;
    u.buf_len  = len;
    r15 = svc_call(&u);
    snprintf(msg, sizeof msg, "%s: not refused", what);
    CHECK_EQ((int)r15, 0, msg);
    snprintf(msg, sizeof msg, "%s: the server answers", what);
    CHECK_EQ(u.rc, UFSD_RC_BADSESS, msg);
    check_pools(a, &was, what);
}

#define COLD_SLOT  (16U * 1024U)

static void
test_cold_buffer(const UFSD_ANCHOR *a)
{
    static const unsigned offs[] = { 0x000U, 0x200U, 0x800U, 0xA00U };
    char    *big;
    char    *base;
    unsigned slot = 0;
    char     what[64];

    printf("\n--- a buffer that was never touched ---\n");

    big = (char *)malloc(64U * 1024U + 18U * COLD_SLOT + 8192U);
    CHECK(big != NULL, "memory for the test");
    if (!big) return;

    /* a page boundary, and well away from the header malloc touched */
    base = big + (4096U - ((size_t)big & 4095U)) % 4096U + 64U * 1024U;

    /* each offset in the first page of an 8K pair and in the second */
    for (size_t i = 0; i < sizeof offs / sizeof offs[0]; i++) {
        for (unsigned par = 0; par < 2U; par++) {
            unsigned off = offs[i] + par * 4096U;

            snprintf(what, sizeof what, "FREAD 4096 bytes cold at +0x%04X", off);
            cold_call(a, UFSREQ_FREAD, base + (slot++) * COLD_SLOT + off, 4096U, what);
            snprintf(what, sizeof what, "FWRITE 4096 bytes cold at +0x%04X", off);
            cold_call(a, UFSREQ_FWRITE, base + (slot++) * COLD_SLOT + off, 4096U, what);
        }
    }

    /* 100 bytes that end where their page ends */
    cold_call(a, UFSREQ_FREAD, base + (slot++) * COLD_SLOT + 4096U - 100U, 100U,
              "FREAD 100 bytes cold at the end of a page");
    cold_call(a, UFSREQ_FWRITE, base + (slot++) * COLD_SLOT + 4096U - 100U, 100U,
              "FWRITE 100 bytes cold at the end of a page");

    free(big);
}

static void
test_refusals(const UFSD_ANCHOR *a)
{
    POOLS    was;
    UFSCALL  u;
    unsigned r15;

    printf("\n--- lengths and eye catcher are checked before anything moves ---\n");

    snap(a, &was);

    fill(&u, UFSREQ_PING);
    memcpy(u.eye, "XXXX", 4);
    u.rc = 0x7777;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "wrong eye catcher: INVALID");
    CHECK_EQ(u.rc, 0x7777, "wrong eye catcher: the list is untouched");

    fill(&u, UFSREQ_PING);
    u.data_len = 257U;
    u.rc = 0x7777;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "data_len 257: INVALID");
    CHECK_EQ(u.rc, 0x7777, "data_len 257: the list is untouched");

    fill(&u, UFSREQ_PING);
    u.data_len = 0xFFFFFFFFU;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "data_len 0xFFFFFFFF: INVALID (unsigned compare)");

    fill(&u, UFSREQ_FREAD);
    u.data_len = 8U;
    u.buf_ptr  = &u;
    u.buf_len  = 4097U;
    u.rc = 0x7777;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "buf_len 4097: INVALID");
    CHECK_EQ(u.rc, 0x7777, "buf_len 4097: the list is untouched");

    fill(&u, UFSREQ_FWRITE);
    u.data_len = 8U;
    u.buf_ptr  = &u;
    u.buf_len  = 0xFFFFFFFFU;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "buf_len 0xFFFFFFFF: INVALID (unsigned compare)");

    /* a range that is no range for 24-bit addressing: refused as invalid,
    ** with nothing probed and no abend */
    fill(&u, UFSREQ_FREAD);
    u.data_len = 8U;
    u.buf_ptr  = (void *)0x00FFFF80U;               /* ends past 16 MB */
    u.buf_len  = 256U;
    u.rc = 0x7777;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "buffer that reaches 16 MB: INVALID");
    CHECK_EQ(u.rc, 0x7777, "buffer that reaches 16 MB: the list is untouched");

    fill(&u, UFSREQ_FREAD);
    u.data_len = 8U;
    u.buf_ptr  = (void *)0xFFFFFFF0U;               /* wraps */
    u.buf_len  = 256U;
    r15 = svc_call(&u);
    CHECK_EQ((int)r15, UFSD_RC_INVALID, "buffer that wraps: INVALID");

    check_pools(a, &was, "refused calls");
}

static int
peek(unsigned n)
{
    SVCENTRY *s = slot_of(n);
    unsigned  w0;
    unsigned  w1;

    memcpy(&w0, s, 4);
    memcpy(&w1, (char *)s + 4, 4);
    printf("TSTUFSSV PEEK SVC %u ENTRY %08X %08X\n", n, w0, w1);
    return 0;
}

/* HAMMER: PING until the routine says no.  It behaves as libufs does: the
** SSCT and the anchor are looked at before every call, and the call is made
** only while the anchor is there, active and has taken the slot.  What is
** left is the window between that look and the SVC instruction: a caller the
** dispatcher holds back there for as long as UFSD needs to give the slot
** back reaches the system's invalid-SVC routine (abend FEE on MVS/CE, S0D3
** elsewhere) in its own task.  No design of a dynamic SVC can close it; the
** return code says so (4) instead of calling it a failure of the routine.
**
**   0   UFSD went away and the caller was told: the anchor said so, or the
**       routine answered UFSD_RC_CORRUPT (it was parked in the routine, or
**       got in after ACTIVE was cleared)
**   4   all n calls were answered, or the window above was hit
**   8   anything else, an abend in particular */
static int
hammer(unsigned n)
{
    UFSD_ANCHOR *a;
    UFSCALL      u;
    unsigned     i;
    unsigned     r15 = 0;
    int          rc = 0;

    a = find_anchor();
    if (!a || a->svc_no < 200U || a->svc_no > 255U) {
        /* the job began after UFSD had gone: told, by the anchor's absence */
        printf("TSTUFSSV HAMMER: 0 call(s), UFSD is not there\n");
        return 0;
    }
    g_svcn = a->svc_no;
    for (i = 0; i < n; i++) {
        int ab;

        a = find_anchor();
        if (!a || memcmp(a->eye, "UFSDANCR", 8) != 0
            || !(a->flags & UFSD_ANCHOR_ACTIVE) || !a->svc_taken) {
            printf("TSTUFSSV HAMMER: %u call(s), UFSD went away (the anchor says so)\n", i);
            return 0;
        }
        fill(&u, UFSREQ_PING);
        g_r15 = 0xDEADBEEFU;
        ab = try(call_in_try, (void *)&u);
        if (ab != 0) {
            const TRYINFO *ti = tryinfo();
            SVCENTRY      *s  = slot_of(g_svcn);
            int            gone = (s->svcepa != a->svc_epa);

            /* the caller abended in its own call: say where, and what the
            ** slot held at that moment */
            printf("TSTUFSSV HAMMER: abend %06X after %u call(s), PSW %08X %08X, "
                   "slot %08X %02X\n", (unsigned)ab, i, ti->psw[0], ti->psw[1],
                   (unsigned)s->svcepa, ((unsigned char *)s)[4]);
            if (gone && (ab == 0xFEE000 || ab == 0x0D3000)) {
                printf("TSTUFSSV HAMMER: the slot was given back between the "
                       "caller's look at the anchor and its SVC\n");
                return 4;
            }
            return 8;
        }
        r15 = g_r15;
        rc  = u.rc;
        if (r15 != 0 || rc != UFSD_RC_OK) break;
    }
    printf("TSTUFSSV HAMMER: %u call(s), %s R15=%u rc=%d\n", i,
           i == n ? "all answered," : "stopped at", r15, rc);
    if (i == n) return 4;
    return (r15 == UFSD_RC_CORRUPT) ? 0 : 8;
}

int
main(int argc, char **argv)
{
    UFSD_ANCHOR *a;
    SVCENTRY    *s;

    if (argc > 1 && strcmp(argv[1], "HAMMER") == 0)
        return hammer((argc > 2) ? (unsigned)atoi(argv[2]) : 1000000U);

    if (argc > 1 && strcmp(argv[1], "PEEK") == 0) {
        unsigned n = (argc > 2) ? (unsigned)atoi(argv[2]) : UFSD_SVC_DEFAULT;

        if (n < 200U || n > 255U) {
            printf("TSTUFSSV PEEK: %u is not in 200-255\n", n);
            return 8;
        }
        return peek(n);
    }

    printf("TSTUFSSV: the SVC transport, from an unauthorized caller\n");

    CHECK(!__isauth(), "the test runs unauthorized");

    a = find_anchor();
    CHECK(a != NULL, "UFSD is registered (SSCT " UFSD_SSNAME ")");
    if (!a) return mbt_test_summary("TSTUFSSV");
    CHECK(memcmp(a->eye, "UFSDANCR", 8) == 0 && a->version == UFSD_ANCHOR_VERSION,
          "the anchor is of this layout");
    CHECK((a->flags & UFSD_ANCHOR_ACTIVE) != 0, "the anchor is active");
    CHECK(a->svc_taken == 1, "the anchor says the SVC slot is taken");
    if (a->svc_no < 200U || a->svc_no > 255U || !a->svc_taken)
        return mbt_test_summary("TSTUFSSV");
    g_svcn = a->svc_no;

    s = slot_of(g_svcn);
    printf("  SVC %u: entry %08X, type byte %02X, lock %02X; routine at %08X, %u bytes\n",
           g_svcn, (unsigned)s->svcepa, ((unsigned char *)s)[4],
           (unsigned)s->svclock, (unsigned)a->svc_epa, a->svc_size);
    CHECK(s->svcepa == a->svc_epa, "the slot names the routine in CSA");
    CHECK_EQ(((unsigned char *)s)[4], 0xC0, "type 3, no APF");
    CHECK_EQ(s->svclock, 0, "no lock requested");
    CHECK(a->svc_size < 4096U, "the routine is under 4 KB of CSA");

    test_answers(a);
    test_refusals(a);
    test_cold_buffer(a);
    test_bad_pointer(a);

    /* the server is still there: the same answers as at the start */
    test_answers(a);

    return mbt_test_summary("TSTUFSSV");
}
