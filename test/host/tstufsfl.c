/* TSTUFSFL.C - whole-file advisory locks: the lock table (ufsdflk.h, #290)
**
** Host-only.  Links the real src/ufsd#flk.c over a file table the test builds.
** The two functions the table calls are stand-ins: `post` records the answer
** to a parked request (on the target ufsd_flk_post posts the client's ECB),
** `sweep` plays ufsd_sess_cleanup.
**
** Cases: conflict and no conflict, wait and wake in arrival order, converting
** a lock, a downgrade that wakes, unlock, close of a locked file and of a
** waiting one, a session whose address space ended, the look at the owners,
** the wait limit, and what the table costs.
**
** The fixtures are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <string.h>
#include "ufsd.h"

#define NG 8
#define BIG 64

static UFSD_STC     g_stc;
static UFSD_ANCHOR  g_anchor;
static UFSD_GFILE   g_gf[NG];
static UFSD_GFILE   g_big[BIG];
static UFSREQ       g_req[UFSD_FLK_MAXWAIT + 4];

/* What `post` was told, in order. */
static UFSREQ  *g_post_req[64];
static int      g_post_rc[64];
static unsigned g_nposts;

/* What `sweep` does: nothing, or release the session of g_dead (the file
** table entry it held), as ufsd_sess_cleanup does for a session whose owner
** is gone. */
static unsigned g_sweeps;
static int      g_dead = -1;

/* What `alive` says: the sessions whose bit is set in g_gone have ended but
** the server has not looked yet. */
static unsigned g_gone;
static unsigned g_alive_calls;

static void
t_post(UFSD_ANCHOR *anchor, UFSREQ *req, int rc)
{
    (void)anchor;
    if (g_nposts < 64U) {
        g_post_req[g_nposts] = req;
        g_post_rc[g_nposts]  = rc;
    }
    g_nposts++;
}

static unsigned
t_sweep(UFSD_ANCHOR *anchor)
{
    g_sweeps++;
    if (g_dead >= 0) {
        unsigned d = (unsigned)g_dead;

        g_dead = -1;
        ufsd_flk_close(anchor, d);
        memset(&anchor->gfiles[d], 0, sizeof anchor->gfiles[d]);
        return 1U;
    }
    return 0U;
}

static int
t_alive(UFSD_ANCHOR *anchor, unsigned token)
{
    (void)anchor;
    g_alive_calls++;
    return !(g_gone & (1U << (token & 0xFFFFU)));
}

/* Entry i of table t names file (disk 0, inode ino). */
static void
gf(UFSD_GFILE *t, unsigned i, unsigned ino)
{
    memset(&t[i], 0, sizeof t[i]);
    memcpy(t[i].eye, "UFSDGFIL", 8);
    t[i].flags    = UFSD_GF_USED;
    t[i].disk_idx = 0;
    t[i].ino      = ino;
}

static void
setup(UFSD_GFILE *table, unsigned n)
{
    unsigned i;

    ufsd_flk_destroy(g_stc.flk);
    memset(&g_stc, 0, sizeof g_stc);
    memset(&g_anchor, 0, sizeof g_anchor);
    memset(g_req, 0, sizeof g_req);
    for (i = 0; i < sizeof g_req / sizeof g_req[0]; i++)
        g_req[i].session_token = 0x10000U + i;
    g_anchor.gfiles     = table;
    g_anchor.max_gfiles = n;
    g_anchor.server_stc = &g_stc;
    g_stc.flk           = ufsd_flk_create(t_post, t_sweep, t_alive);
    g_nposts = 0;
    g_sweeps = 0;
    g_dead   = -1;
    g_gone   = 0;
    g_alive_calls = 0;
}

/* The usual table: 0, 1 and 3 are the same file; 2 is another; 4 is a
** directory handle; 5 to 7 are free. */
static void
setup_small(void)
{
    memset(g_gf, 0, sizeof g_gf);
    setup(g_gf, NG);
    gf(g_gf, 0, 10); gf(g_gf, 1, 10); gf(g_gf, 2, 11); gf(g_gf, 3, 10);
    gf(g_gf, 4, 10);
    g_gf[4].flags |= UFSD_GF_DIR;
}

static unsigned
waiting(void)
{
    return g_stc.flk ? g_stc.flk->nwait : 0U;
}

static int
lock(unsigned gidx, unsigned op, unsigned reqno)
{
    return ufsd_flk_op(&g_anchor, &g_req[reqno], gidx, op);
}

static unsigned
held(unsigned gidx)
{
    return g_anchor.gfiles[gidx].flags & UFSD_GF_LOCKED;
}

static void
test_cost(void)
{
    /* The size of the table itself is in pointers, so it is the target's:
    ** tools/mem-budget.py reports it from cc370 and checks it against 4,080.
    ** What does not depend on the pointer size is here. */
    CHECK(sizeof(UFSD_GFILE) == 32,
          "a held lock costs no byte in the file table entry");
    CHECK(UFSD_FLK_MAXWAIT * 2U <= UFSD_REQ_POOL_COUNT,
          "the parked requests leave half of the request blocks free");
}

static void
test_conflicts(void)
{
    setup_small();
    CHECK(lock(0, UFSD_LOCK_SH | UFSD_LOCK_NB, 0) == UFSD_RC_OK,
          "shared lock on a free file");
    CHECK(held(0) == UFSD_GF_LSHARED, "the entry holds a shared lock");
    CHECK(lock(1, UFSD_LOCK_SH | UFSD_LOCK_NB, 1) == UFSD_RC_OK,
          "a second shared lock of the same file");
    CHECK(lock(3, UFSD_LOCK_EX | UFSD_LOCK_NB, 2) == UFSD_RC_WOULDBLOCK,
          "exclusive without waiting against two shared locks");
    CHECK(held(3) == 0 && waiting() == 0,
          "a refusal holds nothing and parks nothing");
    CHECK(lock(2, UFSD_LOCK_EX | UFSD_LOCK_NB, 3) == UFSD_RC_OK,
          "another file is not in the way");
    CHECK(lock(0, UFSD_LOCK_UN, 4) == UFSD_RC_OK && held(0) == 0,
          "unlock");
    CHECK(lock(1, UFSD_LOCK_UN | UFSD_LOCK_NB, 4) == UFSD_RC_OK && held(1) == 0,
          "unlock with NB is an unlock");
    CHECK(lock(3, UFSD_LOCK_EX | UFSD_LOCK_NB, 5) == UFSD_RC_OK
          && held(3) == UFSD_GF_LEXCL, "exclusive on the freed file");
    CHECK(lock(0, UFSD_LOCK_SH | UFSD_LOCK_NB, 6) == UFSD_RC_WOULDBLOCK,
          "shared without waiting against an exclusive lock");
    CHECK(lock(3, UFSD_LOCK_EX, 7) == UFSD_RC_OK,
          "asking for the lock the entry holds is a no-op");
    CHECK(g_nposts == 0, "nothing was posted");
}

static void
test_wait_and_wake(void)
{
    setup_small();
    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "A holds exclusive");
    CHECK(lock(1, UFSD_LOCK_EX, 1) == UFSD_RC_PARKED, "B waits for exclusive");
    CHECK(waiting() == 1 && g_nposts == 0,
          "one parked request, nothing posted yet");
    CHECK(held(1) == 0, "B holds nothing while it waits");
    CHECK(lock(1, UFSD_LOCK_UN, 2) == UFSD_RC_BUSY,
          "a second request of a waiting entry is refused");
    CHECK(lock(0, UFSD_LOCK_UN, 3) == UFSD_RC_OK, "A unlocks");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_RC_OK, "B's request was answered OK");
    CHECK(held(1) == UFSD_GF_LEXCL && held(0) == 0, "B holds exclusive now");
    CHECK(waiting() == 0, "the table is empty");

    /* arrival order, and a waiter that still conflicts does not hold back
    ** a later one */
    setup_small();
    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "A holds exclusive");
    CHECK(lock(1, UFSD_LOCK_SH, 1) == UFSD_RC_PARKED, "B waits for shared");
    CHECK(lock(3, UFSD_LOCK_EX, 2) == UFSD_RC_PARKED, "D waits for exclusive");
    CHECK(lock(2, UFSD_LOCK_SH, 3) == UFSD_RC_OK, "an unrelated file is free");
    CHECK(lock(0, UFSD_LOCK_UN, 4) == UFSD_RC_OK, "A unlocks");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1],
          "B, the older, is granted");
    CHECK(held(1) == UFSD_GF_LSHARED && held(3) == 0,
          "B holds shared, D still waits for it");
    CHECK(waiting() == 1, "D is still parked");
    CHECK(lock(1, UFSD_LOCK_UN, 5) == UFSD_RC_OK, "B unlocks");
    CHECK(g_nposts == 2 && g_post_req[1] == &g_req[2]
          && held(3) == UFSD_GF_LEXCL, "D is granted exclusive");

    /* two shared waiters are granted by one release */
    setup_small();
    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "A holds exclusive");
    CHECK(lock(1, UFSD_LOCK_SH, 1) == UFSD_RC_PARKED, "B waits");
    CHECK(lock(3, UFSD_LOCK_SH, 2) == UFSD_RC_PARKED, "D waits");
    lock(0, UFSD_LOCK_UN, 3);
    CHECK(g_nposts == 2 && g_post_req[0] == &g_req[1]
          && g_post_req[1] == &g_req[2], "both answered, oldest first");
    CHECK(held(1) == UFSD_GF_LSHARED && held(3) == UFSD_GF_LSHARED,
          "both hold shared");
}

static void
test_conversion(void)
{
    setup_small();
    lock(0, UFSD_LOCK_SH, 0);
    lock(1, UFSD_LOCK_SH, 1);
    CHECK(lock(0, UFSD_LOCK_EX | UFSD_LOCK_NB, 2) == UFSD_RC_WOULDBLOCK,
          "upgrade without waiting against another shared lock fails");
    CHECK(held(0) == UFSD_GF_LSHARED, "and A keeps its shared lock");

    CHECK(lock(0, UFSD_LOCK_EX, 3) == UFSD_RC_PARKED,
          "upgrade with waiting parks");
    CHECK(held(0) == 0, "A gave its shared lock up while it waits");
    CHECK(lock(1, UFSD_LOCK_UN, 4) == UFSD_RC_OK, "B unlocks");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[3]
          && held(0) == UFSD_GF_LEXCL, "A is granted exclusive");

    /* two entries that both want to upgrade do not wait for each other */
    setup_small();
    lock(0, UFSD_LOCK_SH, 0);
    lock(1, UFSD_LOCK_SH, 1);
    CHECK(lock(0, UFSD_LOCK_EX, 2) == UFSD_RC_PARKED, "A upgrades: parks");
    CHECK(lock(1, UFSD_LOCK_EX, 3) == UFSD_RC_OK,
          "B upgrades: nobody holds, it is granted at once");
    CHECK(held(1) == UFSD_GF_LEXCL && waiting() == 1,
          "B holds exclusive, A waits");
    lock(1, UFSD_LOCK_UN, 4);
    CHECK(held(0) == UFSD_GF_LEXCL && g_nposts == 1, "A follows");

    /* a downgrade wakes what the exclusive lock held back */
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    CHECK(lock(1, UFSD_LOCK_SH, 1) == UFSD_RC_PARKED, "B waits for shared");
    CHECK(lock(0, UFSD_LOCK_SH, 2) == UFSD_RC_OK, "A downgrades");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && held(0) == UFSD_GF_LSHARED && held(1) == UFSD_GF_LSHARED,
          "B is granted beside A");
    CHECK(lock(1, UFSD_LOCK_EX | UFSD_LOCK_NB, 3) == UFSD_RC_WOULDBLOCK,
          "and an upgrade of B would have to wait for A");
}

static void
test_close(void)
{
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    CHECK(lock(1, UFSD_LOCK_EX, 1) == UFSD_RC_PARKED, "B waits");
    ufsd_flk_close(&g_anchor, 0);
    CHECK(held(0) == 0, "closing A ends its lock");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_RC_OK && held(1) == UFSD_GF_LEXCL,
          "and B is granted");

    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    lock(1, UFSD_LOCK_EX, 1);
    ufsd_flk_close(&g_anchor, 1);
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_RC_BADFD,
          "closing a waiting entry answers its request BADFD");
    CHECK(waiting() == 0 && held(0) == UFSD_GF_LEXCL,
          "nothing waits, A is undisturbed");
    ufsd_flk_close(&g_anchor, 2);
    ufsd_flk_close(&g_anchor, NG + 5);
    CHECK(g_nposts == 1, "closing an entry without a lock does nothing");
}

static void
test_session_end(void)
{
    /* A client whose address space ended: its waiters are dropped without
    ** a post to anybody who is there, and closing its files frees the rest */
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);                    /* session 0x10000 holds */
    lock(1, UFSD_LOCK_EX, 1);                    /* 0x10001 waits         */
    lock(3, UFSD_LOCK_SH, 2);                    /* 0x10002 waits         */
    CHECK(ufsd_flk_abandon(&g_anchor, 0x10001U) == 1, "one waiter dropped");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_FLK_ABANDON, "answered ABANDON");
    CHECK(waiting() == 1, "the other waiter stays");
    CHECK(ufsd_flk_abandon(&g_anchor, 0x10001U) == 0, "nothing more to drop");
    ufsd_flk_close(&g_anchor, 0);                /* its file is closed */
    CHECK(held(3) == UFSD_GF_LSHARED && g_nposts == 2
          && g_post_req[1] == &g_req[2] && g_post_rc[1] == UFSD_RC_OK,
          "the live waiter is granted when the holder's file is closed");
}

static void
test_look_at_owners(void)
{
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    g_dead = 0;
    CHECK(lock(1, UFSD_LOCK_EX | UFSD_LOCK_NB, 1) == UFSD_RC_OK,
          "a lock held by an address space that ended does not refuse");
    CHECK(g_sweeps == 1 && held(1) == UFSD_GF_LEXCL,
          "the owners were looked at");

    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    CHECK(lock(1, UFSD_LOCK_EX | UFSD_LOCK_NB, 1) == UFSD_RC_WOULDBLOCK
          && g_sweeps == 1, "a live holder: one look, then the refusal");

    setup_small();
    lock(0, UFSD_LOCK_SH, 0);
    CHECK(lock(1, UFSD_LOCK_SH, 1) == UFSD_RC_OK && g_sweeps == 0,
          "no conflict, no look");

    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    g_dead = 0;
    CHECK(lock(1, UFSD_LOCK_EX, 1) == UFSD_RC_OK && g_sweeps == 1,
          "a waiting request does not park behind a dead holder");

    /* the main loop's timer calls the sweep while a request is parked: the
    ** dead holder's file is closed and the waiter is granted */
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    lock(1, UFSD_LOCK_EX, 1);
    g_dead = 0;
    CHECK(t_sweep(&g_anchor) == 1, "the sweep released the dead session");
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_RC_OK && held(1) == UFSD_GF_LEXCL,
          "and the waiter of the dead holder is granted");
}

static void
test_client_ended_while_parked(void)
{
    /* The client of a parked request ended and the server has not looked
    ** yet: its ECB is storage that is gone.  Nothing may be granted to it
    ** or posted to it; the next sweep drops it. */
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);                    /* session 0x10000 holds */
    lock(1, UFSD_LOCK_EX, 1);                    /* 0x10001 waits         */
    g_gone = 1U << 1;                            /* ... and has ended     */
    lock(0, UFSD_LOCK_UN, 0);
    CHECK(g_nposts == 0, "unlock: the ended waiter is not posted");
    CHECK(held(1) == 0, "unlock: and does not get the lock");
    CHECK(waiting() == 1, "it stays parked until the sweep");
    CHECK(ufsd_flk_abandon(&g_anchor, 0x10001U) == 1 && g_nposts == 1
          && g_post_req[0] == &g_req[1] && g_post_rc[0] == UFSD_FLK_ABANDON,
          "the sweep drops it without a post to the client");

    /* a live waiter behind it is served, the ended one is skipped */
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    lock(1, UFSD_LOCK_EX, 1);                    /* 0x10001, ended        */
    lock(3, UFSD_LOCK_SH, 2);                    /* 0x10002, there        */
    g_gone = 1U << 1;
    lock(0, UFSD_LOCK_UN, 0);
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[2]
          && g_post_rc[0] == UFSD_RC_OK && held(3) == UFSD_GF_LSHARED
          && held(1) == 0, "the live waiter is granted past the ended one");

    /* close of the file of an ended waiter: no BADFD post to a dead ECB */
    setup_small();
    lock(0, UFSD_LOCK_EX, 0);
    lock(1, UFSD_LOCK_EX, 1);
    g_gone = 1U << 1;
    ufsd_flk_close(&g_anchor, 1);
    CHECK(g_nposts == 1 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_FLK_ABANDON && waiting() == 0,
          "closing the file of an ended waiter answers ABANDON, not BADFD");

    /* no way to look: every owner is taken to be there */
    setup_small();
    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = ufsd_flk_create(t_post, t_sweep, NULL);
    lock(0, UFSD_LOCK_EX, 0);
    lock(1, UFSD_LOCK_EX, 1);
    lock(0, UFSD_LOCK_UN, 0);
    CHECK(g_nposts == 1 && g_post_rc[0] == UFSD_RC_OK && held(1)
          == UFSD_GF_LEXCL, "without `alive` a waiter is granted as before");
}

/* The task of a parked request ended in the routine (#307): its session
** and address space are there, the lock must not go to it. */
static void
test_task_ended_while_parked(void)
{
    setup_small();
    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "A holds exclusive");
    CHECK(lock(1, UFSD_LOCK_EX, 1) == UFSD_RC_PARKED, "B waits");
    CHECK(lock(3, UFSD_LOCK_EX, 2) == UFSD_RC_PARKED, "D waits behind B");
    g_req[1].state = UFSREQ_S_ABANDONED;
    CHECK(lock(0, UFSD_LOCK_UN, 3) == UFSD_RC_OK, "A unlocks");
    CHECK(held(1) == 0, "B, whose task has ended, is granted nothing");
    CHECK(held(3) == UFSD_GF_LEXCL, "D gets the lock");
    CHECK(ufsd_flk_drop_gone(&g_anchor) == 1,
          "the server is told of it, so it looks at the owners");
    CHECK(ufsd_flk_drop_gone(&g_anchor) == 0, "once");
    CHECK(g_nposts == 2 && g_post_req[0] == &g_req[1]
          && g_post_rc[0] == UFSD_FLK_ABANDON,
          "B's request is dropped, its block handed back");
    CHECK(waiting() == 0, "the table is empty");

    /* the recovery exit posts the server: dropped with no unlock */
    setup_small();
    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "A holds exclusive");
    CHECK(lock(1, UFSD_LOCK_SH, 1) == UFSD_RC_PARKED, "B waits");
    CHECK(ufsd_flk_drop_gone(&g_anchor) == 0 && waiting() == 1,
          "a caller that is there stays");
    g_req[1].state = UFSREQ_S_ABANDONED;
    CHECK(ufsd_flk_drop_gone(&g_anchor) == 1, "one waiter dropped");
    CHECK(waiting() == 0 && g_nposts == 1 && g_post_rc[0] == UFSD_FLK_ABANDON,
          "and its block handed back");

    /* the same open file asks again before the server has looked */
    setup_small();
    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "A holds exclusive");
    CHECK(lock(1, UFSD_LOCK_EX, 1) == UFSD_RC_PARKED, "B waits");
    g_req[1].state = UFSREQ_S_ABANDONED;
    CHECK(lock(1, UFSD_LOCK_EX, 4) == UFSD_RC_PARKED,
          "the handle is not BUSY for a task that has ended");
    CHECK(waiting() == 1, "one waiter: the new one");
}

static void
test_limit(void)
{
    unsigned n;

    memset(g_big, 0, sizeof g_big);
    setup(g_big, BIG);
    for (n = 0; n < BIG; n++) gf(g_big, n, 77);

    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "holder");
    for (n = 1; n <= UFSD_FLK_MAXWAIT; n++)
        CHECK(lock(n, UFSD_LOCK_EX, n % 4U) == UFSD_RC_PARKED,
              "waiter up to the limit parks");
    CHECK(lock(UFSD_FLK_MAXWAIT + 1U, UFSD_LOCK_EX, 0) == UFSD_RC_NOREQ,
          "the 17th waiter is refused NOREQ");
    CHECK(lock(UFSD_FLK_MAXWAIT + 1U, UFSD_LOCK_EX | UFSD_LOCK_NB, 0)
          == UFSD_RC_WOULDBLOCK, "without waiting it is the usual refusal");
    CHECK(waiting() == UFSD_FLK_MAXWAIT, "16 are parked");
    lock(0, UFSD_LOCK_UN, 0);
    CHECK(g_nposts == 1 && waiting() == UFSD_FLK_MAXWAIT - 1U,
          "one release grants one exclusive waiter, the oldest");
    CHECK(g_post_req[0] == &g_req[1 % 4U] && held(1) == UFSD_GF_LEXCL,
          "it is the first to have parked");
}

/* One session cannot take more than UFSD_FLK_SESSWAIT places. */
static void
test_session_limit(void)
{
    unsigned n;

    memset(g_big, 0, sizeof g_big);
    setup(g_big, BIG);
    for (n = 0; n < BIG; n++) gf(g_big, n, 77);

    CHECK(lock(0, UFSD_LOCK_EX, 0) == UFSD_RC_OK, "holder");
    for (n = 1; n <= UFSD_FLK_SESSWAIT; n++)
        CHECK(lock(n, UFSD_LOCK_EX, 1) == UFSD_RC_PARKED,
              "one session parks up to its limit");
    CHECK(lock(UFSD_FLK_SESSWAIT + 1U, UFSD_LOCK_EX, 1) == UFSD_RC_NOREQ,
          "its next waiter is refused NOREQ");
    CHECK(lock(UFSD_FLK_SESSWAIT + 1U, UFSD_LOCK_EX, 2) == UFSD_RC_PARKED,
          "another session still finds room");
    CHECK(lock(UFSD_FLK_SESSWAIT + 2U, UFSD_LOCK_EX | UFSD_LOCK_NB, 1)
          == UFSD_RC_WOULDBLOCK, "without waiting it is the usual refusal");
    lock(0, UFSD_LOCK_UN, 0);
    CHECK(lock(UFSD_FLK_SESSWAIT + 6U, UFSD_LOCK_EX, 1) == UFSD_RC_PARKED,
          "a place that frees is free again");
}

static void
test_errors(void)
{
    setup_small();
    CHECK(lock(0, 0, 0) == UFSD_RC_INVALID, "op 0 is invalid");
    CHECK(lock(0, UFSD_LOCK_NB, 0) == UFSD_RC_INVALID, "NB alone is invalid");
    CHECK(lock(0, UFSD_LOCK_SH | UFSD_LOCK_EX, 0) == UFSD_RC_INVALID,
          "SH and EX together are invalid");
    CHECK(lock(0, UFSD_LOCK_UN | UFSD_LOCK_SH, 0) == UFSD_RC_INVALID,
          "UN and SH together are invalid");
    CHECK(lock(0, 16U | UFSD_LOCK_SH, 0) == UFSD_RC_INVALID,
          "an unknown bit is invalid");
    CHECK(lock(4, UFSD_LOCK_SH, 0) == UFSD_RC_BADFD, "a directory handle");
    CHECK(lock(7, UFSD_LOCK_SH, 0) == UFSD_RC_BADFD, "an unused entry");
    CHECK(lock(NG + 1U, UFSD_LOCK_SH, 0) == UFSD_RC_BADFD,
          "an entry past the table");
    CHECK(held(0) == 0 && g_nposts == 0, "none of it changed anything");

    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = NULL;
    CHECK(lock(0, UFSD_LOCK_SH, 0) == UFSD_RC_NOTIMPL,
          "no table: not implemented");
    ufsd_flk_close(&g_anchor, 0);
    CHECK(ufsd_flk_abandon(&g_anchor, 1U) == 0,
          "no table: close and abandon are harmless");
    CHECK(ufsd_flk_create(NULL, NULL, NULL) == NULL,
          "a table needs its post function");
}

int
main(void)
{
    test_cost();
    test_conflicts();
    test_wait_and_wake();
    test_conversion();
    test_close();
    test_session_end();
    test_look_at_owners();
    test_client_ended_while_parked();
    test_task_ended_while_parked();
    test_limit();
    test_session_limit();
    test_errors();
    return mbt_test_summary("TSTUFSFL");
}
