/* UFSD#FLK.C - whole-file advisory locks (FLOCK), see include/ufsdflk.h
**
** A held lock is two flag bits of the global file table entry; the table of
** this module holds only the requests that wait.  All of it runs in the
** server's one task, in problem state, and writes no CSA: the answer to a
** parked request is the `post` function the creator gave (ufsd#que.c does
** the key-0 window and the cross-address-space post).
**
** ufsd_flk_create   (UFSD@LKI)  the lock table, one allocation
** ufsd_flk_destroy  (UFSD@LKF)  free it
** ufsd_flk_op       (UFSD@LKO)  FLOCK: lock, convert, unlock, wait
** ufsd_flk_close    (UFSD@LKC)  an open file goes: its lock and waiter end
** ufsd_flk_disk_gone (UFSD@LKU) a disk is unmounted: its locks and waiters end
** ufsd_flk_abandon  (UFSD@LKD)  a session's address space ended
** ufsd_flk_drop_gone (UFSD@LKG) a waiting call's task ended
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>

static inline UFSD_FLKTAB *
flk_tab(const UFSD_ANCHOR *anchor)
{
    const UFSD_STC *stc = (const UFSD_STC *)anchor->server_stc;

    return stc ? stc->flk : NULL;
}

/* The lock an entry holds: 0, UFSD_LOCK_SH or UFSD_LOCK_EX. */
static inline unsigned
flk_held(const UFSD_GFILE *g)
{
    if (g->flags & UFSD_GF_LEXCL)   return UFSD_LOCK_EX;
    if (g->flags & UFSD_GF_LSHARED) return UFSD_LOCK_SH;
    return 0U;
}

static inline void
flk_set(UFSD_GFILE *g, unsigned mode)
{
    g->flags &= ~UFSD_GF_LOCKED;
    if (mode == UFSD_LOCK_EX)      g->flags |= UFSD_GF_LEXCL;
    else if (mode == UFSD_LOCK_SH) g->flags |= UFSD_GF_LSHARED;
}

/* Does another open file of the same file hold a lock that keeps `gidx` from
** having `want`?  An exclusive request conflicts with every lock, a shared
** one with an exclusive lock. */
static int
flk_conflict(const UFSD_ANCHOR *anchor, unsigned gidx, unsigned want)
{
    const UFSD_GFILE *me = &anchor->gfiles[gidx];
    const UFSD_GFILE *g;
    unsigned          i;

    for (i = 0; i < anchor->max_gfiles; i++) {
        g = &anchor->gfiles[i];
        if (i == gidx || !(g->flags & UFSD_GF_USED)) continue;
        if (!(g->flags & UFSD_GF_LOCKED)) continue;
        if (g->disk_idx != me->disk_idx || g->ino != me->ino) continue;
        if (want == UFSD_LOCK_EX || (g->flags & UFSD_GF_LEXCL)) return 1;
    }
    return 0;
}

/* How many requests of the session `token` wait. */
static unsigned
flk_session_waiters(const UFSD_FLKTAB *t, unsigned token)
{
    unsigned i;
    unsigned n = 0;

    for (i = 0; i < t->nwait; i++)
        if (t->wait[i].token == token) n++;
    return n;
}

/* The index of the waiter of file table entry `gidx`, or -1. */
static int
flk_find(const UFSD_FLKTAB *t, unsigned gidx)
{
    unsigned i;

    for (i = 0; i < t->nwait; i++)
        if (t->wait[i].gidx == gidx) return (int)i;
    return -1;
}

static void
flk_remove(UFSD_FLKTAB *t, unsigned i)
{
    t->nwait--;
    memmove(&t->wait[i], &t->wait[i + 1], (t->nwait - i) * sizeof(t->wait[0]));
}

/* Is the owner of the session of waiter `w` still there?  Without a way to
** look, yes. */
static int
flk_alive(UFSD_ANCHOR *anchor, const UFSD_FLKTAB *t, const UFSD_FLKWAIT *w)
{
    return t->alive == NULL || t->alive(anchor, w->token);
}

/* Drop the waiters whose calling task has ended in the routine (#307):
** the recovery exit marked their blocks, and the lock must not go to them. */
static unsigned
flk_drop_gone(UFSD_ANCHOR *anchor, UFSD_FLKTAB *t)
{
    UFSREQ  *req;
    unsigned i = 0;
    unsigned n = 0;

    while (i < t->nwait) {
        req = t->wait[i].req;
        if (req->state != UFSREQ_S_ABANDONED) {
            i++;
            continue;
        }
        flk_remove(t, i);
        t->post(anchor, req, UFSD_FLK_ABANDON);
        n++;
    }
    t->ngone += n;
    return n;
}

/* A lock was given up: grant the waiters that can have theirs now, oldest
** first, and answer them.  A waiter whose client has ended is neither
** granted nor posted (its ECB is storage of an address space or a job step
** that is gone): it stays parked and the next sweep drops it.  Cheap when
** nobody waits. */
static void
flk_wake(UFSD_ANCHOR *anchor, UFSD_FLKTAB *t)
{
    UFSREQ  *req;
    unsigned i;

    (void)flk_drop_gone(anchor, t);

    i = 0;
    while (i < t->nwait) {
        if (flk_conflict(anchor, t->wait[i].gidx, t->wait[i].want)) {
            i++;
            continue;
        }
        if (!flk_alive(anchor, t, &t->wait[i])) {
            i++;
            continue;
        }
        flk_set(&anchor->gfiles[t->wait[i].gidx], t->wait[i].want);
        req = t->wait[i].req;
        flk_remove(t, i);
        t->post(anchor, req, UFSD_RC_OK);
    }
}

UFSD_FLKTAB *
ufsd_flk_create(UFSD_FLKPOST post, UFSD_FLKSWEEP sweep, UFSD_FLKALIVE alive)
{
    UFSD_FLKTAB *t;

    if (!post) return NULL;
    t = (UFSD_FLKTAB *)calloc(1, sizeof(UFSD_FLKTAB));
    if (!t) return NULL;
    memcpy(t->eye, "UFSDFLK_", 8);
    t->post  = post;
    t->sweep = sweep;
    t->alive = alive;
    return t;
}

void
ufsd_flk_destroy(UFSD_FLKTAB *tab)
{
    if (tab) free(tab);
}

int
ufsd_flk_op(UFSD_ANCHOR *anchor, UFSREQ *req, unsigned gidx, unsigned op)
{
    UFSD_FLKTAB  *t;
    UFSD_GFILE   *g;
    UFSD_FLKWAIT *w;
    unsigned      mode;
    unsigned      cur;
    int           busy;

    t = flk_tab(anchor);
    if (!t || !req) return UFSD_RC_NOTIMPL;

    mode = op & ~UFSD_LOCK_NB;
    if ((op & ~15U) || (mode != UFSD_LOCK_SH && mode != UFSD_LOCK_EX
                        && mode != UFSD_LOCK_UN))
        return UFSD_RC_INVALID;

    if (gidx >= anchor->max_gfiles) return UFSD_RC_BADFD;
    g = &anchor->gfiles[gidx];
    if (!(g->flags & UFSD_GF_USED) || (g->flags & UFSD_GF_DIR))
        return UFSD_RC_BADFD;
    /* Its filesystem is unmounted (ufsd#umn.c): there is nothing to lock. */
    if (g->disk_idx < 0) return UFSD_RC_IO;

    /* One request per file waits at a time; one whose task has ended does
    ** not count, and does not take up a place among the waiters. */
    (void)flk_drop_gone(anchor, t);
    if (flk_find(t, gidx) >= 0) return UFSD_RC_BUSY;

    cur = flk_held(g);
    if (cur == mode) return UFSD_RC_OK;

    busy = 0;
    if (mode != UFSD_LOCK_UN) {
        busy = flk_conflict(anchor, gidx, mode);
        /* A holder whose address space has ended must not make this call
        ** fail or wait: look at the owners before judging a conflict. */
        if (busy && t->sweep != NULL) {
            (void)t->sweep(anchor);
            if (!(g->flags & UFSD_GF_USED)) return UFSD_RC_BADFD;
            busy = flk_conflict(anchor, gidx, mode);
        }
        if (busy) {
            if (op & UFSD_LOCK_NB) return UFSD_RC_WOULDBLOCK;
            if (t->nwait >= UFSD_FLK_MAXWAIT) return UFSD_RC_NOREQ;
            if (flk_session_waiters(t, req->session_token)
                >= UFSD_FLK_SESSWAIT)
                return UFSD_RC_NOREQ;
            w        = &t->wait[t->nwait++];
            w->req   = req;
            w->token = req->session_token;
            w->gidx  = (unsigned short)gidx;
            w->want  = (unsigned char)mode;
            mode     = UFSD_LOCK_UN;    /* converting: the old lock goes */
        }
    }

    flk_set(g, mode);
    flk_wake(anchor, t);
    return busy ? UFSD_RC_PARKED : UFSD_RC_OK;
}

void
ufsd_flk_close(UFSD_ANCHOR *anchor, unsigned gidx)
{
    UFSD_FLKTAB *t;
    UFSREQ      *req;
    int          i;
    int          rc;

    t = flk_tab(anchor);
    if (!t || gidx >= anchor->max_gfiles) return;

    i = flk_find(t, gidx);
    if (i >= 0) {
        req = t->wait[i].req;
        rc  = flk_alive(anchor, t, &t->wait[i]) ? UFSD_RC_BADFD
                                                : UFSD_FLK_ABANDON;
        flk_remove(t, (unsigned)i);
        t->post(anchor, req, rc);
    }
    flk_set(&anchor->gfiles[gidx], 0U);
    flk_wake(anchor, t);
}

void
ufsd_flk_disk_gone(UFSD_ANCHOR *anchor, int disk_idx)
{
    UFSD_FLKTAB *t;
    UFSREQ      *req;
    unsigned     i;
    int          rc;

    t = flk_tab(anchor);
    if (!t || !anchor->gfiles) return;

    (void)flk_drop_gone(anchor, t);

    /* All waiters of the disk are answered before any lock goes, so that
    ** none of them is granted on the way. */
    i = 0;
    while (i < t->nwait) {
        if (anchor->gfiles[t->wait[i].gidx].disk_idx != disk_idx) {
            i++;
            continue;
        }
        req = t->wait[i].req;
        rc  = flk_alive(anchor, t, &t->wait[i]) ? UFSD_RC_IO
                                                : UFSD_FLK_ABANDON;
        flk_remove(t, i);
        t->post(anchor, req, rc);
    }

    /* A waiter conflicts only with a lock of its own file, so there is nobody
    ** left to wake. */
    for (i = 0; i < anchor->max_gfiles; i++) {
        UFSD_GFILE *g = &anchor->gfiles[i];

        if ((g->flags & UFSD_GF_USED) && g->disk_idx == disk_idx)
            flk_set(g, 0U);
    }
}

unsigned
ufsd_flk_drop_gone(UFSD_ANCHOR *anchor)
{
    UFSD_FLKTAB *t = flk_tab(anchor);
    unsigned     n;

    if (!t) return 0U;
    (void)flk_drop_gone(anchor, t);
    n = t->ngone;
    t->ngone = 0U;
    return n;
}

unsigned
ufsd_flk_abandon(UFSD_ANCHOR *anchor, unsigned token)
{
    UFSD_FLKTAB *t;
    UFSREQ      *req;
    unsigned     i;
    unsigned     n;

    t = flk_tab(anchor);
    if (!t) return 0U;

    n = 0;
    i = 0;
    while (i < t->nwait) {
        if (t->wait[i].token != token) {
            i++;
            continue;
        }
        req = t->wait[i].req;
        flk_remove(t, i);
        t->post(anchor, req, UFSD_FLK_ABANDON);
        n++;
    }
    return n;
}
