/* TSTUFSCN.C - a caller that goes away while it is in the SVC routine (#307)
**
** MVS-only, against a RUNNING UFSD.  Not authorized (no AC(1), no APF),
** which is the point: any program can do what is done here.  A call holds a
** request block, a count in the anchor's inflight and, for a transfer, a
** pool buffer.  All of it has to come back when the calling task does not.
**
** Without a parameter (what `mbt test --mvs` runs):
**
**   A  a subtask is DETACHed while its FLOCK waits in the routine.  Its
**      block and its count come back, the rest of the job works on, and the
**      lock it waited for is not given to it afterwards.
**   B  a second task frees the parameter list of a call that waits: the
**      program check is in the routine, after the claim.  The task abends,
**      nothing stays claimed.
**   C  the same with the buffer of an FREAD, as often as the second task
**      gets in between the server and the copy.
**
** The modes of test/stc/abandon.sh:
**
**   HOLD       takes an exclusive lock and keeps it until cancelled
**   WAIT       asks for that lock: the call waits in the routine
**   TRY        asks for it without waiting; prints "TSTUFSCN TRY=rc"
**   LOOP n     writes and reads file n in a loop until the job is cancelled
**   POOLS      prints what the anchor says is claimed
**   TIME n     times n PINGs and n/10 4K reads, for the cost of a call
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mvs/apf.h>
#include <mvs/recovery.h>
#include <mvs/subsys.h>
#include <mvs/thread.h>

#include "ufsd.h"
#include "libufs.h"

#define HOME    "/u/ibmuser"
#define OWNER   "IBMUSER"
#define LOCKF   HOME "/CNLOCK"
#define READF   HOME "/CNREAD"
#define XFER    4096U
#define ROUNDS  40
#define SPINS   200

static unsigned g_svcn = UFSD_SVC_DEFAULT;

static UFSD_ANCHOR *
find_anchor(void)
{
    SSCT *ssct = ssct_find(UFSD_SSNAME);

    if (!ssct) return NULL;
    return (UFSD_ANCHOR *)ssct->ssctsuse;
}

static void __attribute__((noinline))
svc_issue(void *plist, unsigned n, unsigned *out)
{
    __asm__ __volatile__(
        "         LR    1,%1\n"
        "         LR    6,%2\n"
        "         EX    6,TCNSV0\n"
        "         B     TCNSVX\n"
        "TCNSV0   SVC   0\n"
        "TCNSVX   ST    15,0(,%0)\n"
        :
        : "r"(out), "r"(plist), "r"(n)
        : "0", "1", "6", "15", "memory");
}

/* 0.01 s units */
static void
pause_hs(unsigned hs)
{
    unsigned bintvl = hs;

    __asm__ __volatile__("STIMER WAIT,BINTVL=(%0)"
                         : : "r"(&bintvl) : "0", "1", "14", "15");
}

/* A whole page of subpool 0, which the subtasks share: freeing it takes the
** page away, so the next reference is a program check. */
static void *
page_get(void)
{
    void *p;

    __asm__ __volatile__("GETMAIN RU,LV=4096,SP=0,BNDRY=PAGE\n"
                         "         LR    %0,1"
                         : "=r"(p) : : "0", "1", "14", "15");
    memset(p, 0, 4096);
    return p;
}

static void
page_free(void *p)
{
    __asm__ __volatile__("FREEMAIN RU,LV=4096,A=(%0),SP=0"
                         : : "r"(p) : "0", "1", "14", "15");
}

/* DETACH without STAE=YES, as a program ends a subtask it no longer wants */
static int
detach_live(CTHDTASK *th)
{
    unsigned tcb = th->tcb;
    int      rc;

    __asm__ __volatile__("LR    1,%1\n"
                         "         SVC   62\n"
                         "         LR    %0,15"
                         : "=r"(rc) : "r"(&tcb) : "0", "1", "14", "15");
    th->tcb = 0;            /* cthread_delete() must not detach it again */
    return rc;
}

typedef struct pools {
    unsigned inflight;
    unsigned reqs;
    unsigned bufs;
} POOLS;

static void
snap(const UFSD_ANCHOR *a, POOLS *p)
{
    p->inflight = *(volatile const unsigned *)&a->inflight;
    p->reqs     = *(volatile const unsigned *)&a->free_count;
    p->bufs     = *(volatile const unsigned *)&a->buf_count;
}

/* The server gives an abandoned block back when it next comes by: wait for
** it, at most 5 seconds, then check. */
static void
check_pools(const UFSD_ANCHOR *a, const POOLS *was, const char *what)
{
    POOLS now;
    char  msg[96];
    int   i;

    for (i = 0; i < 50; i++) {
        snap(a, &now);
        if (now.inflight == was->inflight && now.reqs == was->reqs
            && now.bufs == was->bufs) break;
        pause_hs(10);
    }
    printf("  %s: inflight %u, free blocks %u, free buffers %u "
           "(before: %u, %u, %u)\n", what, now.inflight, now.reqs, now.bufs,
           was->inflight, was->reqs, was->bufs);
    snprintf(msg, sizeof msg, "%s: nothing left in flight", what);
    CHECK_EQ((int)now.inflight, (int)was->inflight, msg);
    snprintf(msg, sizeof msg, "%s: no request block lost", what);
    CHECK_EQ((int)now.reqs, (int)was->reqs, msg);
    snprintf(msg, sizeof msg, "%s: no pool buffer lost", what);
    CHECK_EQ((int)now.bufs, (int)was->bufs, msg);
}

/* Is a call of this function waiting in the routine? */
static int
parked(const UFSD_ANCHOR *a, unsigned func)
{
    const volatile UFSREQ *r = (const volatile UFSREQ *)a->req_pool_base;
    unsigned               i;

    for (i = 0; i < a->total_reqs; i++)
        if (r[i].state == UFSREQ_S_PARKED && r[i].func == func) return 1;
    return 0;
}

static UFS *
session(void)
{
    UFS *ufs = ufsnew();

    if (ufs) (void)ufs_setuser(ufs, OWNER, "SYS1");
    return ufs;
}

/* A: the subtask that will be DETACHed while it waits for the lock */
static int
waiter_task(void *arg1, void *arg2)
{
    UFSFILE *fp = (UFSFILE *)arg1;

    (void)arg2;
    (void)ufs_flock(fp, UFS_LOCK_EX);
    return 0;                           /* not reached: DETACHed */
}

static void
test_detach(const UFSD_ANCHOR *a)
{
    UFS      *ua;
    UFS      *ub;
    UFS      *uc = NULL;
    UFSFILE  *fa = NULL;
    UFSFILE  *fb = NULL;
    UFSFILE  *fc = NULL;
    CTHDTASK *th = NULL;
    POOLS     was;
    int       i;

    printf("\n--- A: a subtask DETACHed while its call waits ---\n");

    ua = session();
    ub = session();
    CHECK(ua != NULL && ub != NULL, "A: two sessions");
    if (!ua || !ub) goto out;

    fa = ufs_fopen(ua, LOCKF, "a");
    fb = ufs_fopen(ub, LOCKF, "r");
    CHECK(fa != NULL && fb != NULL, "A: the file, twice");
    if (!fa || !fb) goto out;
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_EX), UFSD_RC_OK, "A: the lock is held");

    snap(a, &was);
    th = cthread_create_ex((void *)&waiter_task, fb, NULL, 64U * 1024U);
    CHECK(th != NULL, "A: the subtask is attached");
    if (!th) goto out;

    for (i = 0; i < 500 && !parked(a, UFSREQ_FLOCK); i++) pause_hs(1);
    CHECK(parked(a, UFSREQ_FLOCK), "A: the subtask's FLOCK waits");
    pause_hs(20);

    printf("  A: DETACH rc %d\n", detach_live(th));
    cthread_delete(&th);
    check_pools(a, &was, "A: after the DETACH");

    CHECK_EQ(ufs_flock(fa, UFS_LOCK_UN), UFSD_RC_OK,
             "A: the rest of the job works on: unlock");
    uc = session();
    fc = uc ? ufs_fopen(uc, LOCKF, "r") : NULL;
    CHECK(fc != NULL, "A: a third handle");
    if (fc)
        CHECK_EQ(ufs_flock(fc, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
                 "A: the DETACHed waiter was not given the lock");

out:
    if (fc) ufs_fclose(&fc);
    if (fb) ufs_fclose(&fb);
    if (fa) ufs_fclose(&fa);
    if (uc) ufsfree(&uc);
    if (ub) ufsfree(&ub);
    if (ua) ufsfree(&ua);
}

/* One raw call in a subtask, so that its storage is the other task's to
** free.  R15 goes into the subtask's own word; the subtask may not return. */
static int
raw_task(void *arg1, void *arg2)
{
    unsigned r15 = 0xDEADBEEFU;

    svc_issue(arg1, g_svcn, &r15);
    *(unsigned *)arg2 = r15;
    return 0;
}

static void
test_list_freed(const UFSD_ANCHOR *a)
{
    UFS      *ua;
    UFS      *ub;
    UFSFILE  *fa = NULL;
    UFSFILE  *fb = NULL;
    CTHDTASK *th = NULL;
    UFSCALL  *u;
    POOLS     was;
    unsigned  r15 = 0xDEADBEEFU;
    int       i;

    printf("\n--- B: the parameter list freed while the call waits ---\n");

    ua = session();
    ub = session();
    CHECK(ua != NULL && ub != NULL, "B: two sessions");
    if (!ua || !ub) goto out;
    fa = ufs_fopen(ua, LOCKF, "a");
    fb = ufs_fopen(ub, LOCKF, "r");
    CHECK(fa != NULL && fb != NULL, "B: the file, twice");
    if (!fa || !fb) goto out;
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_EX), UFSD_RC_OK, "B: the lock is held");

    u = (UFSCALL *)page_get();
    memcpy(u->eye, UFSCALL_EYE, 4);
    u->func     = UFSREQ_FLOCK;
    u->token    = ub->token;
    u->data_len = 8U;
    *(unsigned *)u->data       = (unsigned)fb->fd;
    *(unsigned *)(u->data + 4) = UFS_LOCK_EX;

    snap(a, &was);
    th = cthread_create_ex((void *)&raw_task, u, &r15, 64U * 1024U);
    CHECK(th != NULL, "B: the subtask is attached");
    if (!th) goto out;
    for (i = 0; i < 500 && !parked(a, UFSREQ_FLOCK); i++) pause_hs(1);
    CHECK(parked(a, UFSREQ_FLOCK), "B: the subtask's FLOCK waits");

    page_free(u);
    CHECK_EQ(ufs_flock(fa, UFS_LOCK_UN), UFSD_RC_OK, "B: unlock, the call is answered");
    cthread_wait(&th->termecb);
    CHECK_EQ((int)r15, (int)0xDEADBEEFU, "B: the call did not return: the task abended");
    cthread_delete(&th);
    check_pools(a, &was, "B: after the abend");

out:
    if (fb) ufs_fclose(&fb);
    if (fa) ufs_fclose(&fa);
    if (ub) ufsfree(&ub);           /* it was granted the lock */
    if (ua) ufsfree(&ua);
}

/* C: the second task.  Posted right before the call, and one priority below
** the caller, it runs when the caller waits in the routine; if the call is
** still unanswered then, it takes the buffer away.  For that the server has
** to wait itself: each call reads the next block of a file that is longer
** than the server's block buffer, so every one of them goes to disk.
** With a second CPU the task can be there before the caller has queued its
** call: it looks again for a moment (SPINS) instead of giving the round up. */
typedef struct freer {
    ECB                go;
    ECB                ack;
    const UFSD_ANCHOR *a;
    void              *page;
    int                over;
    int                freed;
} FREER;

static int
soon_parked(const UFSD_ANCHOR *a, unsigned func)
{
    int left = SPINS;

    while (left > 0 && !parked(a, func)) left--;
    return left > 0;
}

static int
freer_task(void *arg1, void *arg2)
{
    FREER *f = (FREER *)arg1;

    (void)arg2;
    for (;;) {
        cthread_wait(&f->go);
        f->go = 0;
        if (f->over) break;
        if (soon_parked(f->a, UFSREQ_FREAD)) {
            page_free(f->page);
            f->freed = 1;
        }
        cthread_post(&f->ack, 0);
    }
    return 0;
}

static unsigned g_r15;

static int
call_in_try(void *plist)
{
    g_r15 = 0xDEADBEEFU;
    svc_issue(plist, g_svcn, &g_r15);
    return 0;
}

#define TRY_S0C4  0x000C4000

static void
test_buffer_freed(const UFSD_ANCHOR *a)
{
    UFS      *ua;
    UFSFILE  *fp = NULL;
    CTHDTASK *th = NULL;
    FREER     f;
    UFSCALL   call;
    POOLS     was;
    char      data[XFER];
    char     *page;
    int       rc;
    int       n = 0;
    int       freed = 0;
    int       abends = 0;

    printf("\n--- C: the buffer of an FREAD freed while the call waits ---\n");

    ua = session();
    CHECK(ua != NULL, "C: a session");
    if (!ua) return;
    fp = ufs_fopen(ua, READF, "w");
    CHECK(fp != NULL, "C: the file");
    if (!fp) goto out;
    memset(data, 'C', sizeof data);
    for (n = 0; n < ROUNDS; n++)
        if (ufs_fwrite(data, 1, XFER, fp) != XFER) break;
    CHECK_EQ(n, ROUNDS, "C: written, one block for each round");
    ufs_fclose(&fp);
    fp = ufs_fopen(ua, READF, "r");     /* read once, block after block */
    CHECK(fp != NULL, "C: opened for reading");
    if (!fp) goto out;

    memset(&f, 0, sizeof f);
    f.a = a;
    th = cthread_create_ex((void *)&freer_task, &f, NULL, 64U * 1024U);
    CHECK(th != NULL, "C: the second task is attached");
    if (!th) goto out;

    snap(a, &was);
    for (n = 0; n < ROUNDS; n++) {
        page = (char *)page_get();
        memset(&call, 0, sizeof call);
        memcpy(call.eye, UFSCALL_EYE, 4);
        call.func     = UFSREQ_FREAD;
        call.token    = ua->token;
        call.data_len = 8U;
        *(unsigned *)call.data       = (unsigned)fp->fd;
        *(unsigned *)(call.data + 4) = XFER;
        call.buf_ptr = page;
        call.buf_len = XFER;
        f.page  = page;
        f.freed = 0;

        cthread_post(&f.go, 0);
        rc = try(call_in_try, (void *)&call);
        cthread_wait(&f.ack);
        f.ack = 0;

        if (f.freed) freed++;
        else page_free(page);
        if (rc == TRY_S0C4) abends++;
    }
    f.over = 1;
    cthread_post(&f.go, 0);
    cthread_wait(&th->termecb);
    cthread_delete(&th);

    printf("  C: the buffer was freed in %d of %d calls, %d of them abended\n",
           freed, n, abends);
    CHECK_EQ(n, ROUNDS, "C: all rounds ran");
    CHECK(abends > 0, "C: the program check inside the routine was produced");
    check_pools(a, &was, "C: after the rounds");

out:
    if (fp) ufs_fclose(&fp);
    (void)ufs_remove(ua, READF);
    ufsfree(&ua);
}

/* LOOP n: something to cancel.  Writes and reads file n for ever. */
static int
loop(const char *n)
{
    UFS     *ufs = session();
    UFSFILE *fp;
    char     path[40];
    char     data[XFER];
    unsigned i;

    if (!ufs) return 8;
    snprintf(path, sizeof path, HOME "/CNL%s", n);
    memset(data, 'L', sizeof data);
    printf("TSTUFSCN LOOPING %s\n", path);
    fflush(stdout);
    for (i = 0; i < 1000000U; i++) {
        fp = ufs_fopen(ufs, path, "w");
        if (!fp) break;
        (void)ufs_fwrite(data, 1, XFER, fp);
        ufs_fclose(&fp);
        fp = ufs_fopen(ufs, path, "r");
        if (!fp) break;
        (void)ufs_fread(data, 1, XFER, fp);
        ufs_fclose(&fp);
    }
    printf("TSTUFSCN LOOP ended after %u rounds, rc %d\n", i, ufs->last_rc);
    return 8;
}

/* HOLD, WAIT, TRY: the lock test/stc/abandon.sh parks its jobs behind */
static int
lockjob(const char *mode)
{
    UFS     *ufs = session();
    UFSFILE *fp;
    int      rc;

    if (!ufs) return 8;
    fp = ufs_fopen(ufs, LOCKF, "a");
    if (!fp) return 8;
    printf("TSTUFSCN %s authorized=%d\n", mode, __isauth());
    fflush(stdout);
    if (strcmp(mode, "TRY") == 0) {
        printf("TSTUFSCN TRY=%d\n", ufs_flock(fp, UFS_LOCK_EX | UFS_LOCK_NB));
        ufs_fclose(&fp);
        ufsfree(&ufs);
        return 0;
    }
    rc = ufs_flock(fp, UFS_LOCK_EX);
    printf("TSTUFSCN %s flock=%d\n", mode, rc);
    fflush(stdout);
    if (strcmp(mode, "HOLD") == 0) sleep(900);
    return rc == UFSD_RC_OK ? 0 : 8;
}

static unsigned
microseconds(void)
{
    unsigned long long t = 0;

    __asm__ __volatile__("STCK 0(%0)" : : "a"(&t) : "cc", "memory");
    return (unsigned)(t >> 12);
}

/* TIME n: what a call costs */
static int
timing(const UFSD_ANCHOR *a, unsigned n)
{
    UFS     *ufs = session();
    UFSFILE *fp;
    UFSCALL  u;
    char     data[XFER];
    unsigned r15 = 0;
    unsigned i;
    unsigned t0;
    unsigned us;
    int      round;

    (void)a;
    if (!ufs) return 8;
    if (n < 10U) n = 10U;       /* the write rounds run n / 10 times */
    for (round = 1; round <= 5; round++) {
        t0 = microseconds();
        for (i = 0; i < n; i++) {
            memset(&u, 0, sizeof u);
            memcpy(u.eye, UFSCALL_EYE, 4);
            u.func = UFSREQ_PING;
            svc_issue(&u, g_svcn, &r15);
            if (r15 || u.rc) return 8;
        }
        us = microseconds() - t0;
        printf("TSTUFSCN TIME PING  round %d: %u calls, %u us, %u.%02u us/call\n",
               round, n, us, us / n, (us % n) * 100U / n);
    }
    memset(data, 'T', sizeof data);
    for (round = 1; round <= 5; round++) {
        unsigned m = n / 10U;

        t0 = microseconds();
        for (i = 0; i < m; i++) {
            fp = ufs_fopen(ufs, READF, "w");
            if (!fp) return 8;
            (void)ufs_fwrite(data, 1, XFER, fp);
            ufs_fclose(&fp);
        }
        us = microseconds() - t0;
        printf("TSTUFSCN TIME WRITE round %d: %u open/write 4K/close, %u us, "
               "%u.%02u us each\n",
               round, m, us, us / m, (us % m) * 100U / m);
    }
    (void)ufs_remove(ufs, READF);
    ufsfree(&ufs);
    return 0;
}

int
main(int argc, char **argv)
{
    UFSD_ANCHOR *a;
    const char  *mode = (argc > 1) ? argv[1] : "RUN";

    /* The second step of `mbt test --mvs` (under TSO) gets "skip": cases A
    ** to C abend subtasks on purpose, and the TMP takes that for the end of
    ** the whole command.  TSO folds the argument to upper case. */
    if (strcmp(mode, "skip") == 0 || strcmp(mode, "SKIP") == 0) {
        printf("TSTUFSCN: skipped under TSO (run in the batch step)\n");
        CHECK(1, "the TSO step does nothing");
        return mbt_test_summary("TSTUFSCN");
    }

    a = find_anchor();
    if (strcmp(mode, "POOLS") == 0) {
        if (!a) { printf("TSTUFSCN POOLS: no UFSD\n"); return 8; }
        printf("TSTUFSCN POOLS inflight=%u reqs=%u bufs=%u\n",
               a->inflight, a->free_count, a->buf_count);
        return 0;
    }
    if (strcmp(mode, "LOOP") == 0)
        return loop((argc > 2) ? argv[2] : "0");
    if (strcmp(mode, "HOLD") == 0 || strcmp(mode, "WAIT") == 0
        || strcmp(mode, "TRY") == 0)
        return lockjob(mode);

    if (!a || a->svc_no < 200U || a->svc_no > 255U) {
        printf("TSTUFSCN: UFSD is not there\n");
        return 8;
    }
    g_svcn = a->svc_no;
    if (strcmp(mode, "TIME") == 0)
        return timing(a, (argc > 2) ? (unsigned)atoi(argv[2]) : 10000U);

    printf("TSTUFSCN: a caller that goes away while it is in the SVC routine\n");
    CHECK(!__isauth(), "the test runs unauthorized");

    test_detach(a);
    test_list_freed(a);
    test_buffer_freed(a);

    return mbt_test_summary("TSTUFSCN");
}
