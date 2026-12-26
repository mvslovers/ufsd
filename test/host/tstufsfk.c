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
**
** Also here, because this test has libufs, the file layer and the real session
** lookup together: a handle from before a restart of the server, with data
** still in its write buffer, used after the program has a new session (#467).
*/

/* The requests go through the session lookup of ufsd#ses.c, as in ufsd_dispatch:
** a token in the slot-and-serial layout, a table of one session. */
#define TOKEN         0x00010001U
#define RIG_SESS_FIND 1
#define RIG_SESS_REAL 1

#include "ufsvol.h"
#include <ext/time64.h>

/* Stand-ins for what ufsd#ses.c calls and this test does not run. */
static uclock64_t g_clock;              /* what the TOD clock shows */
uclock64_t uclock64(void) { return g_clock; }
void ufsd_trace(UFSD_ANCHOR *a, unsigned short f, unsigned x, unsigned short y)
{ (void)a; (void)f; (void)x; (void)y; }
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
    UFS *ufs = start_work(1024U);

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

/* One start of the server, as far as sessions and open files go: main()
** clears UFSD_STC, the tables are new.  The volume stays mounted.  `now` is
** what the clock shows. */
static void
server_start(uclock64_t now)
{
    ufsd_sess_free(&g_anchor);
    g_stc.sess_serial = 0;
    memset(g_gfiles, 0, sizeof g_gfiles);
    g_clock = now;
    CHECK_EQ(ufsd_sess_init(&g_anchor), 0, "restart: session table");
}

/* #467: a program keeps running while UFSD is restarted.  It takes a new
** session, opens another file, and then closes the handle it still has from
** before, whose write buffer is not empty. */
static void
test_restart(void)
{
    UFS     *old_ufs, *new_ufs;
    UFSFILE *old_fp, *new_fp, *fp;
    UFSDLIST st;
    char     buf[64];
    unsigned n;

    /* /w, writable for the sessions the server opens below (they are
    ** nobody's), then the rig's one session makes room for the real table. */
    old_ufs = start_work(1024U);
    CHECK(old_ufs != NULL, "restart: the volume and /w");
    if (!old_ufs) return;
    CHECK_EQ(ufs_chmod(old_ufs, "/w", 0777U), UFSD_RC_OK, "restart: /w is 0777");
    ufsfree(&old_ufs);
    g_anchor.sessions     = NULL;
    g_anchor.max_sessions = 0;
    g_rig_real_sess       = 1;

    server_start(1000000000ULL);
    old_ufs = ufsnew();
    CHECK(old_ufs != NULL, "restart: session of the first server");
    if (!old_ufs) return;
    old_fp = ufs_fopen(old_ufs, "/w/old", "w");
    CHECK(old_fp != NULL, "restart: /w/old is open for writing");
    if (!old_fp) return;
    /* fputs keeps the data in the handle until it is closed or flushed */
    CHECK_EQ(ufs_fputs("OLD-DATA", old_fp), 8, "restart: buffered");

    server_start(1090000000ULL);        /* 90 seconds later */
    new_ufs = ufsnew();
    CHECK(new_ufs != NULL, "restart: session of the second server");
    if (!new_ufs) return;
    CHECK(new_ufs->token != old_ufs->token,
          "restart: the new server does not issue the old token");
    new_fp = ufs_fopen(new_ufs, "/w/new", "w");
    CHECK(new_fp != NULL, "restart: /new is open for writing");
    if (!new_fp) return;
    CHECK_EQ(ufs_fwrite("new", 1, 3, new_fp), 3U, "restart: written to /new");

    ufs_fclose(&old_fp);                /* flush, then FCLOSE */
    ufs_fclose(&new_fp);
    fp = ufs_fopen(new_ufs, "/w/new", "r");
    CHECK(fp != NULL, "restart: /w/new can be read back");
    if (fp) {
        memset(buf, 0, sizeof buf);
        n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
        printf("  /w/new holds %u bytes: \"%s\"\n", n, buf);
        CHECK(n == 3U && memcmp(buf, "new", 3) == 0,
              "restart: the old handle wrote nothing into /w/new");
        ufs_fclose(&fp);
    }

    ufsfree(&old_ufs);                  /* SESS_CLOSE of the old session */
    CHECK_EQ(ufs_stat(new_ufs, "/w/new", &st), UFSD_RC_OK,
             "restart: ufsfree of the old session left the new one");
    ufsfree(&new_ufs);
    ufsd_sess_free(&g_anchor);
    g_rig_real_sess = 0;
}

int
main(void)
{
    printf("TSTUFSFK: FLOCK (#290), a handle from before a restart (#467)\n");
    test_conflict_and_close();
    test_names();
    test_parked();
    test_bad_requests();
    test_foreign_caller();
    test_restart();
    return mbt_test_summary("TSTUFSFK");
}
