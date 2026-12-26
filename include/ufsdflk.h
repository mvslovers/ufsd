/*
** UFSDFLK.H - whole-file advisory locks (FLOCK)
**
** A lock belongs to one open file of a session: the entry of the global file
** table that FOPEN made.  It is shared or exclusive; two entries that name
** the same file (disk and inode) conflict when either holds an exclusive lock
** or asks for one.  Nothing stops a client that does not ask (advisory), and
** there are no byte ranges.
**
** Where the state lives, and what it costs:
**   - A held lock is two flag bits of the file table entry (UFSD_GF_LSHARED,
**     UFSD_GF_LEXCL): no byte more per entry, no growth per session or per
**     open file.  The conflict test walks the file table.
**   - A request that has to wait is parked in the lock table, the one
**     allocation of this header (UFSD_STC.flk, made at start): 16 waiters of
**     12 bytes and a 20-byte header, 216 bytes asked for.  Each parked request
**     keeps its request block in CSA, so the limit leaves half of the 32
**     blocks to the requests that release locks; the 17th waiting FLOCK is
**     answered UFSD_RC_NOREQ.  So is the 5th of one session: a job cannot
**     take the places of the others.
**
** Parking: the dispatcher takes a request off the queue and, for a FLOCK that
** must wait, does not post the client.  The client sits in the SVC routine
** on the ECB of its request block until the lock is granted (or its file is
** closed from another thread, UFSD_RC_BADFD).  A parked request holds no cylinder group and no
** indirect buffer: FLOCK reads and writes no disk block.
**
** A lock ends with:
**   - FLOCK unlock, and FCLOSE of the file          ufsd_flk_op, ufsd_flk_close
**   - SESS_CLOSE                                    (it closes every file)
**   - the end of the client's address space         the session is released
**     (SESSIONS PRUNE, a new session of the same ASCB, and, while a FLOCK
**     conflicts or waits, the server's own look at the owners: `sweep`
**     below); its parked requests are dropped without a post
**     (ufsd_flk_abandon), because there is nobody to post to.
**   The look is at the address space, not at the task: a subtask that has
**   ended in an address space that lives on is not noticed, its waiter stays
**   parked until its file is closed or the address space ends.
**   A client can end while its request is parked and before the server has
**   looked: the ECB it waits on is storage of that address space (or of a job
**   step that is gone).  So a lock that frees is not granted to a waiter, and
**   a waiter whose file is closed is not told BADFD, until `alive` says the
**   owner of its session is there; such a waiter stays parked (or is dropped
**   without a post) and the next sweep removes it.
**
** Waiters are served in the order they arrived, each when it no longer
** conflicts; a waiter that still conflicts does not hold back a later one.
** The server does not guarantee that an exclusive waiter is not overtaken
** by a stream of shared requests.
**
** Converting a lock (shared to exclusive or back) on the same file: without
** waiting, a conflict leaves the old lock as it was; with waiting, the call
** gives the old lock up when it parks, as flock(2) does, so that two files
** that each want to convert cannot wait for each other.
**
** Portable, host-tested (TSTUFSFL).  The two functions the table calls are
** the only MVS-specific part and are set by whoever creates it.
*/

#ifndef UFSDFLK_H
#define UFSDFLK_H

/* FLOCK request, req->data: [0..3] fd (int), [4..7] op.  Answer: no data. */
#define UFSD_LOCK_SH        1U   /* a shared lock                          */
#define UFSD_LOCK_EX        2U   /* an exclusive lock                      */
#define UFSD_LOCK_NB        4U   /* with SH or EX: do not wait             */
#define UFSD_LOCK_UN        8U   /* release the lock of this file          */

#define UFSD_FLK_MAXWAIT    16U  /* parked requests, at most               */
#define UFSD_FLK_SESSWAIT   4U   /* parked requests of one session, at most:
                                 ** one job cannot hold the whole table   */
#define UFSD_FLK_SWEEP_HS   500U /* hundredths of a second between looks
                                 ** at the owners while a request is parked */
#define UFSD_FLK_GONE_LOOKS 12U  /* and how many more such looks follow a
                                 ** waiter whose task ended (#307): a
                                 ** cancelled job's address space outlives
                                 ** its task for a moment, and with no
                                 ** waiter left nothing else would look     */

/* The answer value of a parked request whose client is gone: UFSD_FLKPOST
** gives the request block back and posts nobody. */
#define UFSD_FLK_ABANDON    (-1)

typedef struct ufsd_flkwait UFSD_FLKWAIT;

/* Answer a parked request: rc is a UFSD_RC_* value, or UFSD_FLK_ABANDON. */
typedef void (*UFSD_FLKPOST)(UFSD_ANCHOR *anchor, UFSREQ *req, int rc);

/* Look at the owners of all sessions and release those whose address space
** has ended (ufsd_sess_cleanup).  Returns the number released. */
typedef unsigned (*UFSD_FLKSWEEP)(UFSD_ANCHOR *anchor);

/* Is the owner of the session `token` still there?  Reads only, releases
** nothing.  A waiter whose owner is gone is not granted and not posted. */
typedef int (*UFSD_FLKALIVE)(UFSD_ANCHOR *anchor, unsigned token);

struct ufsd_flkwait {
    UFSREQ         *req;            /* the parked request                   */
    unsigned        token;          /* its session                          */
    unsigned short  gidx;           /* the file table entry that waits      */
    unsigned char   want;           /* UFSD_LOCK_SH or UFSD_LOCK_EX         */
    unsigned char   pad;
};                                  /* 12 bytes                             */

struct ufsd_flktab {
    char            eye[8];         /* "UFSDFLK_"                           */
    unsigned        nwait;          /* parked requests, wait[0..nwait-1],
                                    ** oldest first                        */
    UFSD_FLKPOST    post;
    UFSD_FLKSWEEP   sweep;          /* NULL = never look                    */
    UFSD_FLKALIVE   alive;          /* NULL = every owner is there          */
    unsigned        ngone;          /* waiters dropped for an ended task,
                                    ** not yet asked for                    */
    UFSD_FLKWAIT    wait[UFSD_FLK_MAXWAIT];
};                                  /* 220 bytes                            */

/* The table: one allocation. NULL when storage is short. */
UFSD_FLKTAB *ufsd_flk_create(UFSD_FLKPOST post, UFSD_FLKSWEEP sweep,
                             UFSD_FLKALIVE alive)                           asm("UFSD@LKI");
void         ufsd_flk_destroy(UFSD_FLKTAB *tab)                             asm("UFSD@LKF");

/* Run a FLOCK of the open file `gidx` for `req`.  Returns UFSD_RC_OK (the
** lock is as asked), UFSD_RC_WOULDBLOCK (UFSD_LOCK_NB and it conflicts),
** UFSD_RC_PARKED (the request is in the table; the answer comes through
** `post`), UFSD_RC_NOREQ (the table is full), UFSD_RC_BUSY (a request of
** this file already waits), UFSD_RC_INVALID (a bad op), UFSD_RC_BADFD (not
** a file) or UFSD_RC_NOTIMPL (no table). */
int          ufsd_flk_op(UFSD_ANCHOR *anchor, UFSREQ *req, unsigned gidx,
                         unsigned op)                                       asm("UFSD@LKO");

/* The open file `gidx` is about to be released: its lock ends, a request of
** it that waits is answered UFSD_RC_BADFD, and what can be granted now is.
** Call before the file table entry is cleared. */
void         ufsd_flk_close(UFSD_ANCHOR *anchor, unsigned gidx)             asm("UFSD@LKC");

/* The disk in slot `disk_idx` is unmounted: its open files give up their
** locks, and a request that waits for one is answered UFSD_RC_IO.  Call
** while the file table entries still name the slot. */
void         ufsd_flk_disk_gone(UFSD_ANCHOR *anchor, int disk_idx)          asm("UFSD@LKU");

/* The address space of the session `token` has ended: drop its parked
** requests without a post.  Returns how many.  Call before closing its
** files. */
unsigned     ufsd_flk_abandon(UFSD_ANCHOR *anchor, unsigned token)          asm("UFSD@LKD");

/* The calling task of a parked request has ended (UFSREQ_S_ABANDONED,
** #307), though its session and address space may well be there: drop the
** request, without granting it anything.  Returns how many were dropped since
** the last call, here or on the way through ufsd_flk_op and _close. */
unsigned     ufsd_flk_drop_gone(UFSD_ANCHOR *anchor)                        asm("UFSD@LKG");

#endif /* UFSDFLK_H */
