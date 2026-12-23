/* TSTUFSFK - FLOCK through libufs and the real file layer (#290)
**
** Host-only.  The fixture is ufsvol.h: libufs over the real file layer and
** the real lock table (src/ufsd#flk.c), a RAM volume under them; only
** iefssreq() and the block device are stand-ins, and so is the one function
** that answers a parked request (on the target ufsd_flk_post posts the
** client's ECB; here it records the answer and frees the request).
**
** TSTUFSFL tests the table on its own; this tests what is around it: the fd
** to file table entry step of the request, the data length, a lock that goes
** with FCLOSE, a parked request that is answered by the close that frees it,
** the same file under two names, a directory handle, and a file table entry
** that is used again.  Locks belong to open files, not to sessions, so two
** handles of one session conflict.
*/

/* The requests go through the session lookup of ufsd#ses.c, as in ufsd_dispatch:
** a token in the slot-and-serial layout, a table of one session. */
#define TOKEN         0x00010001U
#define RIG_SESS_FIND 1

#include "ufsvol.h"

/* Stand-ins for what ufsd#ses.c calls and this test does not run. */
void ufsd_trace(UFSD_ANCHOR *a, unsigned short f, unsigned x, unsigned short y)
{ (void)a; (void)f; (void)x; (void)y; }
int  __super(unsigned char key, unsigned char *save)
{ (void)key; (void)save; return 0; }
int  __prob(unsigned char key, unsigned char *save)
{ (void)key; (void)save; return 0; }

/* ufsd#ses.c keeps an ASCB in an unsigned, as the 31-bit target does; the host
** has 64-bit pointers, and the paths that do it (the open, the ASVT read) are
** not run here. */
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#include "../../src/ufsd#ses.c"

static UFSREQ  *g_parked;                /* the request the stand-in rig kept */
static UFSREQ  *g_post_req[8];
static int      g_post_rc[8];
static unsigned g_nposts;

static void
fk_post(UFSD_ANCHOR *anchor, UFSREQ *req, int rc)
{
    (void)anchor;
    if (g_nposts < 8U) {
        g_post_req[g_nposts] = req;
        g_post_rc[g_nposts]  = rc;
    }
    g_nposts++;
    free(req);
}

static UFS *
start(void)
{
    UFS *ufs = start_work(512U, 400U, 1, 50.0);

    g_nposts = 0;
    if (ufs != NULL) g_stc.flk = ufsd_flk_create(fk_post, NULL, NULL);
    return ufs;
}

static void
finish(UFS **ufs)
{
    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = NULL;
    ufsfree(ufs);
}

/* One FLOCK request on the wire; `dlen` is the data length it carries.  A
** parked one leaves its request block in g_parked-to-be: the rig keeps it,
** so the test fetches it from the table. */
static int
srv_flock_raw(int fd, unsigned op, unsigned dlen)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FLOCK;
    u.token = TOKEN;
    *(int *)u.data = fd;
    *(unsigned *)(u.data + 4) = op;
    u.data_len = dlen;
    serve(&u);
    return u.rc;
}

static unsigned
lockbits(UFSFILE *fp)
{
    return g_anchor.gfiles[g_sess.fd_table[fp->fd].gfile_idx].flags
           & UFSD_GF_LOCKED;
}

static void
test_conflict_and_close(void)
{
    UFS     *ufs = start();
    UFSFILE *a, *b, *c;

    CHECK(ufs != NULL, "session and /w");
    if (!ufs) return;
    a = ufs_fopen(ufs, "/w/f", "w");
    b = ufs_fopen(ufs, "/w/f", "r");
    CHECK(a != NULL && b != NULL, "two handles of one file");
    if (!a || !b) { finish(&ufs); return; }

    CHECK_EQ(ufs_flock(a, UFS_LOCK_EX), UFSD_RC_OK, "A: exclusive");
    CHECK_EQ(lockbits(a), UFSD_GF_LEXCL, "A: the file table entry says so");
    CHECK_EQ(ufs_flock(b, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "B: shared without waiting is refused");
    CHECK_EQ(ufs_flock(b, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "B: exclusive without waiting is refused");
    CHECK_EQ(lockbits(b), 0U, "B: holds nothing");

    /* the lock goes with the close of the file that holds it */
    ufs_fclose(&a);
    CHECK_EQ(ufs_flock(b, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
             "B: exclusive after A is closed");

    /* a file table entry that is used again starts without a lock */
    c = ufs_fopen(ufs, "/w/g", "w");
    CHECK(c != NULL, "C: another file, perhaps in A's old entry");
    if (c) {
        CHECK_EQ(lockbits(c), 0U, "C: a new entry holds no lock");
        CHECK_EQ(ufs_flock(c, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
                 "C: another file is not in the way");
        ufs_fclose(&c);
    }
    ufs_fclose(&b);
    finish(&ufs);
}

static void
test_names(void)
{
    UFS     *ufs = start();
    UFSFILE *a, *b;

    CHECK(ufs != NULL, "session and /w");
    if (!ufs) return;
    a = ufs_fopen(ufs, "/w/one", "w");
    CHECK(a != NULL, "created /w/one");
    if (!a) { finish(&ufs); return; }
    CHECK_EQ(ufs_link(ufs, "/w/one", "/w/two"), UFSD_RC_OK, "hard link");
    b = ufs_fopen(ufs, "/w/two", "r");
    CHECK(b != NULL, "opened by the other name");
    if (b) {
        CHECK_EQ(ufs_flock(a, UFS_LOCK_EX), UFSD_RC_OK, "one: exclusive");
        CHECK_EQ(ufs_flock(b, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
                 "two: the same file, so refused");
        /* a lock outlives the name */
        CHECK_EQ(ufs_remove(ufs, "/w/one"), UFSD_RC_OK, "removed one");
        CHECK_EQ(ufs_flock(b, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
                 "still locked after the name is gone");
        CHECK_EQ(ufs_flock(a, UFS_LOCK_UN), UFSD_RC_OK, "one: unlock");
        CHECK_EQ(ufs_flock(b, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_OK,
                 "two: now free");
        ufs_fclose(&b);
    }
    ufs_fclose(&a);
    finish(&ufs);
}

/* A request that waits is not answered by the dispatcher (the rig returns
** UFSD_RC_PARKED, which the real dispatcher turns into "no post"), and the
** close that frees the lock answers it. */
static void
test_parked(void)
{
    UFS     *ufs = start();
    UFSFILE *a, *b;
    int      fdb, rc;

    CHECK(ufs != NULL, "session and /w");
    if (!ufs) return;
    a = ufs_fopen(ufs, "/w/f", "w");
    b = ufs_fopen(ufs, "/w/f", "r");
    if (!a || !b) { CHECK(0, "two handles"); finish(&ufs); return; }
    fdb = b->fd;

    CHECK_EQ(ufs_flock(a, UFS_LOCK_EX), UFSD_RC_OK, "A: exclusive");
    rc = ufs_flock(b, UFS_LOCK_SH);
    CHECK_EQ(rc, UFSD_RC_PARKED, "B: shared with waiting is parked");
    CHECK_EQ(g_stc.flk->nwait, 1U, "one request in the table");
    CHECK_EQ(g_nposts, 0U, "nothing answered yet");
    g_parked = g_stc.flk->wait[0].req;
    CHECK_EQ(srv_flock_raw(fdb, UFSD_LOCK_SH, 8U), UFSD_RC_BUSY,
             "a second request of B's entry is refused while one waits");

    ufs_fclose(&a);
    CHECK_EQ(g_nposts, 1U, "closing A answered B's request");
    CHECK(g_post_req[0] == g_parked && g_post_rc[0] == UFSD_RC_OK,
          "it is the parked request, answered OK");
    CHECK_EQ(lockbits(b), UFSD_GF_LSHARED, "B holds a shared lock now");
    CHECK_EQ(g_stc.flk->nwait, 0U, "the table is empty");

    /* a waiter whose file is closed from outside is answered BADFD */
    a = ufs_fopen(ufs, "/w/f", "w");
    CHECK_EQ(ufs_flock(a, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
             "A again: B's shared lock is in the way");
    CHECK_EQ(ufs_flock(b, UFS_LOCK_UN), UFSD_RC_OK, "B: unlock");
    CHECK_EQ(ufs_flock(a, UFS_LOCK_EX), UFSD_RC_OK, "A: exclusive");
    CHECK_EQ(ufs_flock(b, UFS_LOCK_EX), UFSD_RC_PARKED, "B waits for exclusive");
    g_parked = g_stc.flk->wait[0].req;
    g_nposts = 0;
    ufs_fclose(&b);
    CHECK_EQ(g_nposts, 1U, "closing B answered its waiting request");
    CHECK(g_post_req[0] == g_parked && g_post_rc[0] == UFSD_RC_BADFD,
          "with BADFD");
    CHECK_EQ(lockbits(a), UFSD_GF_LEXCL, "A is undisturbed");
    ufs_fclose(&a);
    finish(&ufs);
}

static void
test_bad_requests(void)
{
    UFS      *ufs = start();
    UFSFILE  *a;
    UFSDDESC *d;
    int       dirfd;

    CHECK(ufs != NULL, "session and /w");
    if (!ufs) return;
    a = ufs_fopen(ufs, "/w/f", "w");
    if (!a) { CHECK(0, "a file"); finish(&ufs); return; }

    CHECK_EQ(srv_flock_raw(a->fd, UFSD_LOCK_SH, 7U), UFSD_RC_INVALID,
             "a request without its op is INVALID");
    CHECK_EQ(srv_flock_raw(a->fd, UFSD_LOCK_SH, 0U), UFSD_RC_INVALID,
             "an empty request is INVALID");
    CHECK_EQ(srv_flock_raw(-1, UFSD_LOCK_SH, 8U), UFSD_RC_BADFD, "fd -1");
    CHECK_EQ(srv_flock_raw(UFSD_MAX_FD, UFSD_LOCK_SH, 8U), UFSD_RC_BADFD,
             "fd past the table");
    CHECK_EQ(srv_flock_raw(a->fd + 1, UFSD_LOCK_SH, 8U), UFSD_RC_BADFD,
             "an fd that is not open");
    CHECK_EQ(srv_flock_raw(a->fd, 0U, 8U), UFSD_RC_INVALID, "op 0");
    CHECK_EQ(srv_flock_raw(a->fd, UFSD_LOCK_SH | UFSD_LOCK_EX, 8U),
             UFSD_RC_INVALID, "SH and EX");
    CHECK_EQ(lockbits(a), 0U, "nothing was locked by any of them");

    d = ufs_diropen(ufs, "/w", NULL);
    CHECK(d != NULL, "a directory handle");
    if (d) {
        dirfd = (int)d->rec;
        CHECK_EQ(srv_flock_raw(dirfd, UFSD_LOCK_SH, 8U), UFSD_RC_BADFD,
                 "a directory handle is not a file");
        ufs_dirclose(&d);
    }

    /* no lock table: FLOCK is not there */
    ufsd_flk_destroy(g_stc.flk);
    g_stc.flk = NULL;
    CHECK_EQ(srv_flock_raw(a->fd, UFSD_LOCK_SH, 8U), UFSD_RC_NOTIMPL,
             "no table: not implemented");
    g_stc.flk = ufsd_flk_create(fk_post, NULL, NULL);

    ufs_fclose(&a);
    finish(&ufs);
}

/* A parked request is answered by a post to the ASCB of the caller, and the
** server judges the owner of the session.  The lookup (#309) ties the two: a
** FLOCK from another address space finds no session and is refused before any
** lock is looked at, so nothing of it is parked. */
static void
test_foreign_caller(void)
{
    UFS     *ufs = start();
    UFSFILE *a, *b;
    int      rc;

    CHECK(ufs != NULL, "session and /w");
    if (!ufs) return;
    a = ufs_fopen(ufs, "/w/f", "w");
    b = ufs_fopen(ufs, "/w/f", "r");
    if (!a || !b) { CHECK(0, "two handles"); finish(&ufs); return; }

    g_sess.who.ascb = 0x00FA1000U;
    g_rig_client_ascb = 0x00FA1000U;
    CHECK_EQ(ufs_flock(a, UFS_LOCK_EX), UFSD_RC_OK,
             "from the address space of the session: allowed");

    g_rig_client_ascb = 0x00FB2000U;
    rc = ufs_flock(b, UFS_LOCK_SH);
    CHECK_EQ(rc, UFSD_RC_BADSESS, "waiting from another address space: refused");
    CHECK_EQ(g_stc.flk->nwait, 0U, "nothing is parked");
    CHECK_EQ(ufs_flock(b, UFS_LOCK_SH | UFS_LOCK_NB), UFSD_RC_BADSESS,
             "not waiting: refused too");
    CHECK_EQ(ufs_flock(a, UFS_LOCK_UN), UFSD_RC_BADSESS,
             "an unlock from another address space does not release");
    CHECK_EQ(lockbits(a), UFSD_GF_LEXCL, "the lock of A is untouched");
    CHECK_EQ(g_nposts, 0U, "nobody was posted");

    g_rig_client_ascb = 0x00FA1000U;
    CHECK_EQ(ufs_flock(a, UFS_LOCK_UN), UFSD_RC_OK, "the owner can release");
    g_rig_client_ascb = 0U;
    g_sess.who.ascb   = 0U;
    ufs_fclose(&a);
    ufs_fclose(&b);
    finish(&ufs);
}

int
main(void)
{
    printf("TSTUFSFK: FLOCK (#290)\n");
    test_conflict_and_close();
    test_names();
    test_parked();
    test_bad_requests();
    test_foreign_caller();
    return mbt_test_summary("TSTUFSFK");
}
