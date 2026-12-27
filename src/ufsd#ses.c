/* UFSD#SES.C - Session Table Management
**
** AP-1d Step 1: Session infrastructure without UFS disk.
**   session->ufs is NULL in this step; filled in AP-1d Step 2.
**
** Token scheme: ((slot_index + 1) << 16) | (serial & 0xFFFF)
**   - Slot 0 produces tokens 0x0001xxxx
**   - serial counts up in UFSD_STC (stc->sess_serial), wraps at 0xFFFF;
**     every start of UFSD takes its first value from the TOD clock
**   - Token 0 is never issued (slot+1 ensures non-zero high word)
**
** Memory layout:
**   Session table: STC heap (calloc), NOT CSA.
**   anchor->sessions / anchor->max_sessions: CSA pointers,
**   written once at init inside a key-0 supervisor window.
**
** All session-table reads/writes run from problem state in the
** STC (single consumer).  No locking required in Phase 1.
**
** ufsd_sess_init   - allocate session table, store ptr in anchor
** ufsd_sess_free   - release session table
** ufsd_sess_open   - allocate slot, generate token, return token
** ufsd_sess_close  - validate token, release slot
** ufsd_sess_list   - WTO for each active session (SESSIONS cmd)
** ufsd_sess_find   - validate token and caller, return UFSD_SESSION * or NULL
** ufsd_sess_cleanup - release the sessions whose owner is gone (SESSIONS PRUNE,
**                     and the look a FLOCK takes at the owners, ufsdflk.h)
** ufsd_sess_alive   - is the owner of one session still there (no release)
**
** Who owns a session (#228): the open records the ASCB of the client, and for
** a batch job ASCBJBNI with the job and step name of its CSCB, and the JES job
** id the SVC routine read in the client's address space.  A batch job runs in
** its initiator's address space, which stays when the job ends, so the ASID
** is not enough.  The decision is in ufsd#own.c (portable, host-tested).
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>
#include <mvs/apf.h>
#include <mvs/wto.h>
#include <ext/time64.h>
#include <ibm/mvs/cvt.h>
#include <ibm/mvs/ihaasvt.h>

/* Offsets the owner of a session is read from (#228).  ASCBJBNI points at
** CHKEY of the CSCB of the job that runs in the address space: the job name,
** and CHSTEP, the step name, 56 bytes on (IEECHAIN). */
#define ASCB_JBNI    0xAC
#define CSCB_STEPK   56
#define ASVT_AVAIL   0x80000000U

/* Where MVS keeps the CVT pointer.  A host test, which has nothing at that
** address, defines this as no CVT: the open of a session then records what the
** request says and nothing from common storage. */
#ifndef UFSD_CVT
#define UFSD_CVT     (*(CVT **)16)
#endif

/* The serial counter lives in UFSD_STC (stc->sess_serial), reached through
** anchor->server_stc.  It must not be a C static: UFSD is linked AC(1), and
** fetched from an APF-authorized library the module lands in subpool 252
** KEY 0 while the STC runs problem state key 8 -- a store into module
** storage then abends S0C4 (#64).  UFSD_STC is a main() local, hence key 8.
** Accessed only from the STC (problem state, single-threaded in Phase 1);
** it is not in CSA, so no key-0 window is needed. */

/* ============================================================
** owner_read
**
** What common storage says now about the address space at `asid`: its ASCB
** from the ASVT (0 if the ASID is not assigned), and ASCBJBNI.  The CSCB is
** read only when `rec` is NULL (a session is being opened, the job is
** running) or when ASCBJBNI still points at the CSCB recorded in `rec`, so
** that storage given back is never followed.  Reads only; the JES job id is
** private to the client and is not read here.
** ============================================================ */
static void
owner_read(unsigned asid, const UFSD_OWNER *rec, UFSD_OWNER *now)
{
    CVT      *cvt;
    ASVT     *asvt;
    unsigned  entry;
    char     *jbni;

    memset(now, 0, sizeof(*now));

    cvt  = UFSD_CVT;
    asvt = cvt ? (ASVT *)cvt->cvtasvt : NULL;
    if (!asvt || asid == 0U || asid > asvt->asvtmaxu) return;

    entry = *(unsigned *)&asvt->asvtenty[asid - 1U];
    if (entry & ASVT_AVAIL) return;
    now->ascb = entry;

    jbni = *(char * volatile *)((char *)entry + ASCB_JBNI);
    now->jbni = (unsigned)jbni;
    if (jbni != NULL && (rec == NULL || now->jbni == rec->jbni)) {
        memcpy(now->job,     jbni,             8);
        memcpy(now->job + 8, jbni + CSCB_STEPK, 8);
    }
}

/* ============================================================
** sess_release
**
** Release one active session whose owner is gone: close its open file
** descriptors (the last close of an unnamed file frees it, #213), free the
** UFS handle, say so, and give the slot back.  `slot` is the 0-based index.
** ============================================================ */
static void
sess_release(UFSD_ANCHOR *anchor, UFSD_SESSION *sess, unsigned slot)
{
    int j;

    /* The address space is gone: a FLOCK of this session that waits has
    ** nobody to be answered to.  Its files' locks end with the close below. */
    (void)ufsd_flk_abandon(anchor, sess->token);

    for (j = 0; j < UFSD_MAX_FD; j++) {
        if (sess->fd_table[j].gfile_idx != UFSD_FD_UNUSED) {
            ufsd_flk_close(anchor, sess->fd_table[j].gfile_idx);
            (void)ufsd_nam_close(anchor, sess->fd_table[j].gfile_idx);
            sess->fd_table[j].gfile_idx = UFSD_FD_UNUSED;
            sess->fd_table[j].flags     = 0;
        }
    }

    /* Free per-session UFS handle */
    if (sess->ufs) {
        free(sess->ufs);
        sess->ufs = NULL;
    }

    wtof("UFSD052I CLEANUP: SESSION #%u TOKEN=%08X ASID=%04X"
         " (%.8s) RELEASED",
         slot + 1U, sess->token, sess->client_asid,
         sess->owner[0] ? sess->owner : "(none)");

    ufsd_trace(anchor, UFSD_T_SESS_ABEND, sess->token, 0);

    sess->flags = 0;
    sess->token = 0;
}

/* ============================================================
** ufsd_sess_init
**
** Allocate the session table in STC heap and store the pointer
** in the CSA anchor.  Called once at STC startup.
** Returns 0 on success, 8 on failure.
** ============================================================ */
int
ufsd_sess_init(UFSD_ANCHOR *anchor)
{
    UFSD_SESSION   *sessions;
    UFSD_STC       *stc;
    unsigned char   savekey;
    unsigned        i;
    int             j;

    if (!anchor) return 8;

    /* A program that runs on while UFSD is restarted still holds its token,
    ** and the lookup cannot tell it from a new one of the same job (#467).
    ** So the serial must not start at the same value every time: take the
    ** clock in microseconds, of which the token keeps the low 16 bits.  They
    ** turn over every 65 ms, so where one start begins has nothing to do with
    ** how far the server before counted; seconds would, once more sessions
    ** had been opened than seconds had passed.  16 bits: a repeat is
    ** unlikely, not impossible. */
    stc = (UFSD_STC *)anchor->server_stc;
    if (stc) stc->sess_serial = (unsigned)uclock64();

    sessions = (UFSD_SESSION *)calloc(UFSD_MAX_SESSIONS,
                                      sizeof(UFSD_SESSION));
    if (!sessions) {
        wtof("UFSD045E CANNOT ALLOCATE SESSION TABLE");
        return 8;
    }

    /* Initialise every slot to the unused state */
    for (i = 0; i < UFSD_MAX_SESSIONS; i++) {
        memcpy(sessions[i].eye, "UFSDSESS", 8);
        sessions[i].flags = 0;
        for (j = 0; j < UFSD_MAX_FD; j++) {
            sessions[i].fd_table[j].gfile_idx = UFSD_FD_UNUSED;
            sessions[i].fd_table[j].flags     = 0;
        }
    }

    /* Store pointer in CSA anchor (key-0 write) */
    if (__super(PSWKEY0, &savekey)) {
        free(sessions);
        wtof("UFSD046E CANNOT ENTER SUPERVISOR STATE FOR SESSION INIT");
        return 8;
    }
    anchor->sessions     = sessions;
    anchor->max_sessions = UFSD_MAX_SESSIONS;
    __prob(savekey, NULL);

    return 0;
}

/* ============================================================
** ufsd_sess_free
**
** Release the session table.  All active sessions are abandoned
** (no ufsfree in Step 1; no UFS handles exist yet).
** Called at STC shutdown before ufsd_csa_free.
** ============================================================ */
void
ufsd_sess_free(UFSD_ANCHOR *anchor)
{
    UFSD_SESSION   *sessions;
    unsigned char   savekey;
    unsigned        i;

    if (!anchor) return;

    /* Read and clear pointer in key-0 window */
    if (__super(PSWKEY0, &savekey)) return;
    sessions             = anchor->sessions;
    anchor->sessions     = NULL;
    anchor->max_sessions = 0;
    __prob(savekey, NULL);

    if (sessions) {
        /* Release any UFS handles left on active sessions */
        for (i = 0; i < UFSD_MAX_SESSIONS; i++) {
            if (sessions[i].flags & UFSD_SESS_ACTIVE) {
                int j;
                /* Release open file descriptors */
                for (j = 0; j < UFSD_MAX_FD; j++) {
                    if (sessions[i].fd_table[j].gfile_idx != UFSD_FD_UNUSED) {
                        ufsd_gft_release(anchor, sessions[i].fd_table[j].gfile_idx);
                        sessions[i].fd_table[j].gfile_idx = UFSD_FD_UNUSED;
                        sessions[i].fd_table[j].flags     = 0;
                    }
                }
                if (sessions[i].ufs) {
                    free(sessions[i].ufs);
                    sessions[i].ufs = NULL;
                }
            }
        }
        free(sessions);
    }
}

/* The active session `token` names, or NULL.  Token layout: high 16 bits =
** (slot_index + 1), low 16 = serial. */
static UFSD_SESSION *
sess_by_token(UFSD_ANCHOR *anchor, unsigned token)
{
    unsigned      slot;
    UFSD_SESSION *sess;

    if (!anchor || !anchor->sessions) return NULL;
    if (token == 0) return NULL;

    slot = (token >> 16);
    if (slot == 0 || slot > anchor->max_sessions) return NULL;
    slot--;                         /* convert to 0-based index */

    sess = &anchor->sessions[slot];
    if (!(sess->flags & UFSD_SESS_ACTIVE)) return NULL;
    if (sess->token != token) return NULL;
    return sess;
}

/* ============================================================
** sess_refuse
**
** The lookup found no session for `req`: count it for the address space the
** request came from and, after a few, say so in the trace (#313).  The
** counters are in UFSD_STC (see the note at the top of this file); a lookup
** without one (a unit test, a server not yet started) only refuses.
** Returns NULL, so that a refusal reads `return sess_refuse(...)`.
** ============================================================ */
static UFSD_SESSION *
sess_refuse(UFSD_ANCHOR *anchor, const UFSREQ *req)
{
    UFSD_STC *stc = (UFSD_STC *)anchor->server_stc;
    unsigned  count;

    if (!stc) return NULL;
    count = ufsd_badsess_note(stc->badsess, UFSD_BADSESS_SLOTS,
                              req->client_asid);
    if (count != 0U)
        ufsd_trace(anchor, UFSD_T_BADREPT, req->client_asid,
                   (unsigned short)(count > 0xFFFFU ? 0xFFFFU : count));
    return NULL;
}

/* ============================================================
** ufsd_sess_find
**
** Validate the session token in `req` and return the active session slot,
** or NULL if the token is invalid, the slot is not active, or the request
** does not come from the job in the address space that opened the session.
**
** A session belongs to the address space that opened it (#309): the token
** alone is not enough.  The ASCB and the ASID the open recorded
** (who.ascb, client_asid) must be those the request carries; the SVC routine
** stamps them from the caller's own address space, not from anything the
** caller sends.  An address space can run more than one job, so it belongs
** to the job as well (#313): the SVC routine stamps the JES job id of the
** caller on every request, and a request whose job id
** and the recorded one are both known and differ is refused.  When either is
** unknown (all zero) the address space alone decides.  Every function that
** takes a session reaches it through here, so no handler checks the caller
** itself.  A refusal is counted per address space (sess_refuse).
** ============================================================ */
UFSD_SESSION *
ufsd_sess_find(UFSD_ANCHOR *anchor, const UFSREQ *req)
{
    UFSD_SESSION *sess;

    if (!anchor || !anchor->sessions || !req) return NULL;
    sess = sess_by_token(anchor, req->session_token);
    if (!sess) return sess_refuse(anchor, req);

    /* The right token from another address space is no session. */
    if ((unsigned)(size_t)req->client_ascb != sess->who.ascb)
        return sess_refuse(anchor, req);
    if (req->client_asid != sess->client_asid)
        return sess_refuse(anchor, req);

    /* Nor is it one from another job in the same address space. */
    if (ufsd_owner_otherjob(&sess->who, req->client_jobid))
        return sess_refuse(anchor, req);

    return sess;
}

/* ============================================================
** ufsd_sess_open
**
** Allocate a free session slot, generate a token, and return
** the token via *out_token.  Called from ufsd_dispatch (problem
** state, STC address space); reads req->client_asid (CSA read
** is always permitted).
**
** Returns UFSD_RC_OK on success, UFSD_RC_NOREQ if no free slot.
** ============================================================ */
int
ufsd_sess_open(UFSD_ANCHOR *anchor, UFSREQ *req, unsigned *out_token)
{
    unsigned      i;
    unsigned      slot;
    UFSD_SESSION *sess;
    unsigned      token;
    UFSD_UFS     *ufs;
    UFSD_STC     *stc;
    int           j;

    if (!anchor || !anchor->sessions || !out_token) return UFSD_RC_CORRUPT;

    /* Set at startup, before the SVC slot is taken -- so by the time
    ** a client can reach us it is there.  Without it there is no writable
    ** home for the serial (see the note at the top of this file). */
    stc = (UFSD_STC *)anchor->server_stc;
    if (!stc) return UFSD_RC_CORRUPT;

    *out_token = 0;

    /* An address space runs one job at a time: a session recorded from the
    ** same ASCB under another JES job id belongs to a job that has ended,
    ** also when the new job has the name and step of the old one (#228).
    ** Released before a slot is looked for, so a full table can take this
    ** open. */
    if (req && req->client_ascb) {
        for (i = 0; i < anchor->max_sessions; i++) {
            sess = &anchor->sessions[i];
            if (!(sess->flags & UFSD_SESS_ACTIVE)) continue;
            if (ufsd_owner_superseded(&sess->who, (unsigned)req->client_ascb,
                                      req->client_jobid))
                sess_release(anchor, sess, i);
        }
    }

    /* Find the first inactive slot */
    slot = anchor->max_sessions;               /* sentinel */
    for (i = 0; i < anchor->max_sessions; i++) {
        if (!(anchor->sessions[i].flags & UFSD_SESS_ACTIVE)) {
            slot = i;
            break;
        }
    }
    if (slot >= anchor->max_sessions) return UFSD_RC_NOREQ;

    /* Generate token */
    stc->sess_serial++;
    token = ((slot + 1U) << 16) | (stc->sess_serial & 0xFFFFU);

    /* Allocate per-session UFS handle */
    ufs = (UFSD_UFS *)calloc(1, sizeof(UFSD_UFS));
    if (!ufs) {
        wtof("UFSD070E CANNOT ALLOCATE UFS HANDLE");
        return UFSD_RC_NOREQ;
    }
    memcpy(ufs->eye, "UFSD_UFS", 8);
    ufs->flags    = 0;
    ufs->cwd[0]   = '/';
    ufs->cwd[1]   = '\0';
    ufs->cwd_ino  = UFSD_ROOT_INO;
    ufs->disk_idx = 0;

    sess = &anchor->sessions[slot];
    memcpy(sess->eye, "UFSDSESS", 8);
    sess->token        = token;
    sess->client_asid  = req ? req->client_asid : 0;
    owner_read(sess->client_asid, NULL, &sess->who);
    if (sess->who.ascb == 0U && req)
        sess->who.ascb = (unsigned)req->client_ascb;
    if (req)
        memcpy(sess->who.jobid, req->client_jobid, sizeof(sess->who.jobid));
    sess->flags        = UFSD_SESS_ACTIVE;
    sess->ufs          = (void *)ufs;

    /* The identity comes from the request (stamped by the SVC routine) and
    ** /etc/passwd, never from the caller's data (#288). */
    ufsd_ident_open(stc, sess, req);

    /* Initialise fd_table */
    for (j = 0; j < UFSD_MAX_FD; j++) {
        sess->fd_table[j].gfile_idx = UFSD_FD_UNUSED;
        sess->fd_table[j].flags     = 0;
    }

    *out_token = token;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_sess_close
**
** Validate the session token in req->session_token and mark the
** slot inactive.  Called from ufsd_dispatch (problem state).
** Returns UFSD_RC_OK or UFSD_RC_BADSESS.
** ============================================================ */
int
ufsd_sess_close(UFSD_ANCHOR *anchor, UFSREQ *req)
{
    UFSD_SESSION *sess;
    int           j;

    if (!anchor || !req) return UFSD_RC_CORRUPT;

    sess = ufsd_sess_find(anchor, req);
    if (!sess) return UFSD_RC_BADSESS;

    /* Release any still-open file descriptors.  The last close of a file
    ** that has lost its last name frees it (#213); a failure there leaves the
    ** inode in use until UFSFSCK repairs the disk. */
    for (j = 0; j < UFSD_MAX_FD; j++) {
        if (sess->fd_table[j].gfile_idx != UFSD_FD_UNUSED) {
            ufsd_flk_close(anchor, sess->fd_table[j].gfile_idx);
            (void)ufsd_nam_close(anchor, sess->fd_table[j].gfile_idx);
            sess->fd_table[j].gfile_idx = UFSD_FD_UNUSED;
            sess->fd_table[j].flags     = 0;
        }
    }

    /* Free per-session UFS handle */
    if (sess->ufs) {
        free(sess->ufs);
        sess->ufs = NULL;
    }
    sess->flags = 0;
    sess->token = 0;

    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_sess_setuser
**
** SETUSER: an authorized caller sets the identity of its session; anybody
** else is refused with UFSD_RC_PERM.  The forms of the request, the mapping
** and the check are in UFSD#IDS.
** Returns UFSD_RC_OK, UFSD_RC_BADSESS, UFSD_RC_PERM or UFSD_RC_INVALID.
** ============================================================ */
int
ufsd_sess_setuser(UFSD_ANCHOR *anchor, UFSREQ *req)
{
    UFSD_SESSION *sess;

    if (!anchor || !req) return UFSD_RC_CORRUPT;

    sess = ufsd_sess_find(anchor, req);
    if (!sess) return UFSD_RC_BADSESS;

    return ufsd_ident_setuser((UFSD_STC *)anchor->server_stc, sess, req);
}

/* ============================================================
** ufsd_sess_list
**
** Issue WTOs listing all active sessions.
** Called from the SESSIONS operator command handler.
** ============================================================ */
void
ufsd_sess_list(UFSD_ANCHOR *anchor)
{
    unsigned      i;
    unsigned      count;
    unsigned      fd_count;
    int           j;
    UFSD_SESSION *sess;

    if (!anchor || !anchor->sessions) {
        wtof("UFSD050I ACTIVE SESSIONS: 0");
        return;
    }

    count = 0;
    for (i = 0; i < anchor->max_sessions; i++) {
        if (anchor->sessions[i].flags & UFSD_SESS_ACTIVE) count++;
    }
    wtof("UFSD050I ACTIVE SESSIONS: %u", count);

    for (i = 0; i < anchor->max_sessions; i++) {
        sess = &anchor->sessions[i];
        if (!(sess->flags & UFSD_SESS_ACTIVE)) continue;

        fd_count = 0;
        for (j = 0; j < UFSD_MAX_FD; j++) {
            if (sess->fd_table[j].gfile_idx != UFSD_FD_UNUSED) fd_count++;
        }

        wtof("UFSD051I   #%u TOKEN=%08X ASID=%04X"
             " OWNER=%-8.8s GROUP=%-8.8s FDS=%u/%u",
             i + 1U,
             sess->token,
             sess->client_asid,
             sess->owner[0] ? sess->owner : "(none)",
             sess->group[0] ? sess->group : "(none)",
             fd_count,
             (unsigned)UFSD_MAX_FD);
    }
}

/* ============================================================
** ufsd_sess_cleanup
**
** Walk all active sessions and release those whose owner is gone: the
** address space no longer exists, another one has taken its ASID, or, for a
** batch job, the job (or the step) that opened the session no longer runs in
** the initiator (ufsd_owner_gone, #228).
**
** Returns the number of sessions cleaned up.
** ============================================================ */
unsigned
ufsd_sess_cleanup(UFSD_ANCHOR *anchor)
{
    CVT          *cvt;
    ASVT         *asvt;
    unsigned      i;
    unsigned      cleaned;
    UFSD_OWNER    now;
    UFSD_SESSION *sess;

    if (!anchor || !anchor->sessions) return 0;

    cvt  = UFSD_CVT;
    asvt = (ASVT *)cvt->cvtasvt;
    if (!asvt) return 0;

    cleaned = 0;

    for (i = 0; i < anchor->max_sessions; i++) {
        sess = &anchor->sessions[i];
        if (!(sess->flags & UFSD_SESS_ACTIVE)) continue;

        owner_read(sess->client_asid, &sess->who, &now);
        if (!ufsd_owner_gone(&sess->who, &now))
            continue;               /* the owner is still there */

        sess_release(anchor, sess, i);
        cleaned++;
    }

    return cleaned;
}

/* ============================================================
** ufsd_sess_alive
**
** Is the owner of the session `token` still there?  The same test as
** ufsd_sess_cleanup, for one session, and nothing is released.  A token
** that no longer names an active session is not alive.
** ============================================================ */
int
ufsd_sess_alive(UFSD_ANCHOR *anchor, unsigned token)
{
    UFSD_SESSION *sess;
    UFSD_OWNER    now;

    sess = sess_by_token(anchor, token);
    if (!sess) return 0;

    owner_read(sess->client_asid, &sess->who, &now);
    return !ufsd_owner_gone(&sess->who, &now);
}
