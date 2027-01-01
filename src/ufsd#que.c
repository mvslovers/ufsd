/* UFSD#QUE.C - Server-Side Request Queue and Dispatch
**
** AP-1c: Dequeue, validate, and dispatch incoming UFSREQ blocks.
**        Called from the STC main loop (ufsd.c).
**
** All operations that touch CSA (key 0) use __super/__prob.
**
** IMPORTANT: ecb_post (SVC 2) causes S102 for cross-address-space
** POST.  All client ECB notifications use __xmpost (CVT0PT01 branch
** entry) from supervisor state.  __xmpost does not issue SVC 2.
**
** IMPORTANT: a request block must NOT be given back to its pool from
** dispatch.  The req block is owned by the SVC routine (client side) until after
** the client's WAIT returns.  The routine frees the block via
** CDS-push after copying the result.  Double-freeing causes pool
** corruption.  The exceptions are a caller that will not collect: its
** address space is gone (ufsd_complete), or its task ended in the routine
** and the recovery exit handed the block over (UFSREQ_S_ABANDONED,
** UFSREQ_S_ORPHANED, #307).  Then the server gives the block back, and the
** in-flight count with it.
**
** ufsd_server_ecb_reset  - zero server_ecb before WAIT
** ufsd_dequeue           - take the oldest request (UFSD#RQ)
** ufsd_dispatch          - validate + dispatch + post client ECB
** ufsd_sweep_orphans     - release answered blocks whose caller is gone
*/

#include "ufsd.h"
#include <string.h>
#include <stdlib.h>
#include <mvs/apf.h>
#include <mvs/xmem.h>
#include <mvs/ecb.h>
#include <mvs/wto.h>
#include <stddef.h>
#include <s370/atomic.h>

/* ============================================================
** ufsd_server_ecb_reset
**
** Clear anchor->server_ecb to 0 so the next WAIT blocks.
** Must be called (with anchor still valid) before each WAIT.
** ============================================================ */
void
ufsd_server_ecb_reset(UFSD_ANCHOR *anchor)
{
    unsigned char savekey;

    if (!anchor) return;
    if (__super(PSWKEY0, &savekey)) return;
    anchor->server_ecb = 0;
    __prob(savekey, NULL);
}

/* ============================================================
** ufsd_dequeue
**
** Pop one UFSREQ from the head of the active request queue.
** Returns NULL if the queue is empty.
**
** The server is the sole consumer (UFSD#RQ).  The queue words are in
** CSA, so the pop runs in a key-0 window.
** ============================================================ */
UFSREQ *
ufsd_dequeue(UFSD_ANCHOR *anchor)
{
    unsigned char   savekey;
    UFSREQ         *req;

    if (!anchor) return NULL;
    if (!anchor->req_ready && !anchor->req_head)
        return NULL;                     /* quick check, no key needed */

    if (__super(PSWKEY0, &savekey)) return NULL;

    req = ufsd_rq_pop(anchor);

    __prob(savekey, NULL);
    return req;
}

/* ============================================================
** ufsd_complete
**
** Hand an answered request back to its caller.  Key 0 held by the caller
** of this function.  The CS from UFSREQ_S_PARKED to UFSREQ_S_DONE decides
** against the stop's CS to UFSREQ_S_STOP: whoever wins moves the block,
** and a block already stopped is not posted -- its caller was told.
**
** post_due is set before that CS and cleared after the POST: a server that
** ends in between leaves a DONE block that says its POST may be missing,
** and ufsd_svc_wake issues it (ufsd#420).  Without the mark a DONE block
** whose ECB is not posted is one whose POST is on its way.
**
** The caller is posted only while its address space is there (a POST names
** an ASCB, and an ended one may be somebody else's).  When it is not, no
** routine is left to collect the answer, so the block goes back to the
** pool here and the in-flight count with it.  The same when the CS finds
** the block ABANDONED: the calling task ended while the request was with
** the server.
**
** Also the end of a parked FLOCK (ufsd_flk_post), when its lock is granted.
** ============================================================ */
static void
req_release(UFSD_ANCHOR *anchor, UFSREQ *req)
{
    if (req->buf != NULL) {
        ufsd_buf_free(anchor, req->buf);
        req->buf = NULL;
    }
    req->post_due = 0;
    req->state    = UFSREQ_S_FREE;
    ufsd_pool_push(&anchor->req_pool, req, (unsigned)offsetof(UFSREQ, next));
    __uinc(&anchor->free_count);
    __udec(&anchor->inflight);
}

/* Take an abandoned block: 1 = it was one, and it is this caller's to
** release.  A CS, because the stop claims the same blocks. */
static int
take_abandoned(UFSREQ *req)
{
    unsigned have = UFSREQ_S_ABANDONED;

    return __cas((unsigned *)&req->state, &have, UFSREQ_S_FREE) == 0;
}

void
ufsd_complete(UFSD_ANCHOR *anchor, UFSREQ *req)
{
    unsigned have = UFSREQ_S_PARKED;

    req->post_due = 1U;                 /* before DONE can be seen */
    if (__cas((unsigned *)&req->state, &have, UFSREQ_S_DONE) != 0) {
        req->post_due = 0;
        if (take_abandoned(req))
            req_release(anchor, req);
        return;
    }

    if (ufsd_client_alive(req)) {
        __xmpost(req->client_ascb, (void *)req->client_ecb_ptr, 0);
        req->post_due = 0;
        return;
    }
    req_release(anchor, req);
}

/* ============================================================
** ufsd_abandon
**
** The client of a parked FLOCK has ended, as the lock table found out by
** the owner of its session (not by the ASVT alone: the ASCB may have been
** taken by a later job), or its calling task has (ABANDONED).  Nobody is
** posted.  The same CS as ufsd_complete decides against the stop; the
** winner gives the block back.  Key 0 held by the caller.
** ============================================================ */
void
ufsd_abandon(UFSD_ANCHOR *anchor, UFSREQ *req)
{
    unsigned have = UFSREQ_S_PARKED;

    if (__cas((unsigned *)&req->state, &have, UFSREQ_S_DONE) != 0
        && !take_abandoned(req))
        return;
    req_release(anchor, req);
}

/* ============================================================
** ufsd_sweep_orphans
**
** An answered request whose caller ended before the answer's POST had
** arrived (ORPHANED).  The block goes back once the ECB says posted --
** until then the POST is still on its way and would post the ECB of the
** block's next owner -- or once the address space is gone, and its POST
** with it.  Returns the number of blocks that have to wait, so that the
** main loop looks again.  Problem state on entry.
** ============================================================ */
unsigned
ufsd_sweep_orphans(UFSD_ANCHOR *anchor)
{
    UFSREQ         *req;
    unsigned char   savekey;
    unsigned        have;
    unsigned        i;
    unsigned        waiting = 0;

    if (!anchor || !anchor->req_pool_base) return 0;

    req = anchor->req_pool_base;
    for (i = 0; i < anchor->total_reqs; i++, req++) {
        if (req->state != UFSREQ_S_ORPHANED) continue;
        if (!(*(volatile unsigned *)&req->ecb & ECB_POSTED_BIT)
            && ufsd_client_alive(req)) {
            waiting++;
            continue;
        }
        if (__super(PSWKEY0, &savekey)) return waiting + 1U;
        have = UFSREQ_S_ORPHANED;
        if (__cas((unsigned *)&req->state, &have, UFSREQ_S_FREE) == 0)
            req_release(anchor, req);
        __prob(savekey, NULL);
    }
    return waiting;
}

/* ============================================================
** ufsd_dispatch
**
** Validate a dequeued UFSREQ, execute the function, write the
** result into the request block (key 0), then post the client
** ECB via __xmpost (CVT0PT01) from supervisor state.
**
** The req block is NOT freed here.  The SVC routine (client side)
** frees it after copying the result from req back to the caller's
** parameter list (UFSCALL).
**
** Trace events are recorded around the dispatch window.
** ============================================================ */
void
ufsd_dispatch(UFSD_ANCHOR *anchor, UFSREQ *req)
{
    unsigned char   savekey;
    int             rc;
    unsigned        out_token;  /* SESS_OPEN response token */
    char            resp_data[UFSREQ_MAX_INLINE];
    unsigned        resp_data_len;
    UFSD_SESSION   *sess;
    char           *stg_free;   /* staging buffer to free after key-0 exit */
    int             keep_buf;   /* FREAD: reserved buffer carries the data */

    if (!anchor || !req) return;
    out_token     = 0;
    resp_data_len = 0;
    sess          = NULL;
    stg_free      = NULL;
    keep_buf      = 1;
    /* An inline FREAD that hits EOF also answers with resp_data_len == 4 and
    ** never writes resp_data[4..7]; zero means "no staging buffer" below. */
    memset(resp_data, 0, sizeof resp_data);

    /* --- Eye-catcher check --- */
    if (memcmp(req->eye, "UFSREQ__", 8) != 0) {
        wtof("UFSD150E CORRUPT REQUEST BLOCK (EYE CATCHER MISMATCH)");
        ufsd_trace(anchor, UFSD_T_CORRUPT, 0, (unsigned short)UFSD_RC_CORRUPT);
        /* Write error stat and post client ECB (key 0 for CSA write) */
        if (!__super(PSWKEY0, &savekey)) {
            anchor->stat_errors++;
            __xmpost(req->client_ascb, req->client_ecb_ptr, 0);
            __prob(savekey, NULL);
        }
        /* Do NOT return corrupt block to pool: unknown state */
        return;
    }

    /* --- A caller that has gone (#307) --------------------------------
    ** Its task ended while the request was queued: nothing is carried out
    ** (nobody would see the answer, and a session or a lock opened for
    ** nobody stays), the block goes back. */
    if (req->state == UFSREQ_S_ABANDONED) {
        if (!__super(PSWKEY0, &savekey)) {
            ufsd_abandon(anchor, req);
            __prob(savekey, NULL);
        }
        return;
    }

    /* --- Function code check --- */
    if (req->func < UFSREQ_MIN || req->func > UFSREQ_MAX) {
        wtof("UFSD151E INVALID FUNCTION CODE %04X", req->func);
        ufsd_trace(anchor, UFSD_T_BADFUNC, req->session_token,
                   (unsigned short)UFSD_RC_BADFUNC);
        if (!__super(PSWKEY0, &savekey)) {
            req->rc = UFSD_RC_BADFUNC;
            req->errno_val = 0;
            anchor->stat_errors++;
            ufsd_complete(anchor, req);
            __prob(savekey, NULL);
        }
        return;
    }

    ufsd_trace(anchor, UFSD_T_REQUEST, req->session_token,
               (unsigned short)req->func);

    /* --- FREAD above the inline size: reserve the CSA buffer up front ---
    ** do_fread decides on req->buf whether it may stage 4K or must answer
    ** inline (clamped to 252 bytes).  Reserving after the read would leave
    ** nothing to answer with once the pool is empty, and the file position
    ** would already have moved.  Only this task reserves for FREAD, so at
    ** most one buffer is held for the duration of a read. */
    if (req->func == UFSREQ_FREAD && req->data_len >= 8U
        && *(unsigned *)(req->data + 4) > UFSREQ_MAX_INLINE - 4U) {
        if (!__super(PSWKEY0, &savekey)) {
            req->buf = ufsd_buf_alloc(anchor);
            __prob(savekey, NULL);
        }
    }

    /* --- Dispatch by function code --- */
    switch (req->func) {

    case UFSREQ_PING:
        rc = UFSD_RC_OK;
        break;

    case UFSREQ_SESS_OPEN:
        rc = ufsd_sess_open(anchor, req, &out_token);
        if (rc == UFSD_RC_OK)
            ufsd_trace(anchor, UFSD_T_SESS_OPEN, out_token, 0);
        break;

    case UFSREQ_SESS_CLOSE:
        rc = ufsd_sess_close(anchor, req);
        if (rc == UFSD_RC_OK)
            ufsd_trace(anchor, UFSD_T_SESS_CLOSE, req->session_token, 0);
        break;

    case UFSREQ_SETUSER:
        sess = ufsd_sess_find(anchor, req);
        if (!sess) {
            rc = UFSD_RC_BADSESS;
            ufsd_trace(anchor, UFSD_T_BADSESS, req->session_token,
                       (unsigned short)UFSD_RC_BADSESS);
        } else {
            rc = ufsd_sess_setuser(anchor, req);
        }
        break;

    case UFSREQ_GETUSER:
        sess = ufsd_sess_find(anchor, req);
        if (!sess) {
            rc = UFSD_RC_BADSESS;
            ufsd_trace(anchor, UFSD_T_BADSESS, req->session_token,
                       (unsigned short)UFSD_RC_BADSESS);
        } else {
            memcpy(resp_data, &sess->uid, UFSD_GETUSER_RLEN);
            resp_data_len = UFSD_GETUSER_RLEN;
            rc = UFSD_RC_OK;
        }
        break;

    case UFSREQ_FOPEN:
    case UFSREQ_FCLOSE:
    case UFSREQ_FREAD:
    case UFSREQ_FWRITE:
    case UFSREQ_FTRUNCATE:
    case UFSREQ_FLOCK:
    case UFSREQ_MKDIR:
    case UFSREQ_RMDIR:
    case UFSREQ_RMDIRAT:
    case UFSREQ_CHGDIR:
    case UFSREQ_REMOVE:
    case UFSREQ_REMOVEAT:
    case UFSREQ_GETCWD:   /* AP-1f */
    case UFSREQ_DIROPEN:  /* AP-1f */
    case UFSREQ_LDIROPEN:
    case UFSREQ_DIROPENAT:
    case UFSREQ_DIRREAD:  /* AP-1f */
    case UFSREQ_DIRCLOSE: /* AP-1f */
    case UFSREQ_DIRNAME:
    case UFSREQ_STAT:
    case UFSREQ_LSTAT:
    case UFSREQ_SYMLINK:
    case UFSREQ_READLINK:
    case UFSREQ_RENAME:
    case UFSREQ_LINK:
    case UFSREQ_UTIME:
    case UFSREQ_STATFS:
    case UFSREQ_CHMOD:
    case UFSREQ_CHOWN:
        sess = ufsd_sess_find(anchor, req);
        if (!sess) {
            rc = UFSD_RC_BADSESS;
            ufsd_trace(anchor, UFSD_T_BADSESS, req->session_token,
                       (unsigned short)UFSD_RC_BADSESS);
            break;
        }
        rc = ufsd_fil_dispatch(anchor, sess, req, resp_data, &resp_data_len);
        /* The group cache holds one group at a time and never across a
        ** request (plan-2.0, "The group cache"): one found held is a defect
        ** of the code that took it. */
        if (ufsd_cg_release(anchor->server_stc))
            wtof("UFSD166E A CYLINDER GROUP WAS STILL HELD AT THE END OF"
                 " A REQUEST (FUNC=%04X)", (unsigned)req->func);

        /* A FLOCK that has to wait is answered when the lock is granted
        ** (ufsd_flk_post): no result and no post now.  The request block
        ** stays PARKED; the client waits in the SVC routine on its ECB. */
        if (rc == UFSD_RC_PARKED) {
            ufsd_trace(anchor, UFSD_T_FLKPARK, req->session_token, 0);
            return;
        }
        break;

    default:
        rc = UFSD_RC_NOTIMPL;
        break;
    }

    /* --- Write result + post client ECB (key 0 for CSA write + __xmpost) ---
    ** __xmpost uses CVT0PT01 (POST branch entry), not SVC 2.
    ** It works for cross-AS POST and must be called from supervisor state.
    ** req->client_ecb_ptr -> the ECB in the request block itself (CSA), on
    ** which the SVC routine WAITs in the caller's address space.
    ** req->client_ascb is the caller's ASCB, stored by the SVC routine.
    */
    if (!__super(PSWKEY0, &savekey)) {
        req->rc        = rc;
        req->errno_val = 0;
        req->data_len  = 0;

        /* SESS_OPEN: return the new token in data[0..3] */
        if (req->func == UFSREQ_SESS_OPEN && rc == UFSD_RC_OK) {
            req->data_len          = (unsigned)sizeof(unsigned);
            *(unsigned *)req->data = out_token;
        } else if (req->func == UFSREQ_FREAD && rc == UFSD_RC_OK
                   && resp_data_len == 4U) {
            /* 4K FREAD path: staging buffer pointer in resp_data[4..7],
            ** or none (EOF).  Copy from heap staging into the buffer
            ** reserved before the dispatch. */
            unsigned bread;
            char    *stg;

            bread = *(unsigned *)resp_data;
            stg   = *(char **)(resp_data + 4);
            req->data_len = resp_data_len;
            memcpy(req->data, resp_data, 4U);  /* bytes_read count */
            if (stg && bread > 0 && req->buf)
                memcpy(req->buf->data, stg, bread);
            else
                keep_buf = 0;
            /* do_fread hands the staging buffer over even for 0 bytes. */
            stg_free = stg;  /* defer free() until after __prob */
        } else if (resp_data_len > 0) {
            /* Inline FREAD reply or other file op response: copy from the
            ** STC stack to the CSA block (AP-1e). */
            req->data_len = resp_data_len;
            memcpy(req->data, resp_data, resp_data_len);
            keep_buf = 0;
        } else {
            keep_buf = 0;
        }

        /* Reserved FREAD buffer that carries no data (error, EOF, inline
        ** answer, no staging): back to the pool, and the SVC routine must
        ** not see it. */
        if (req->func == UFSREQ_FREAD && req->buf != NULL && !keep_buf) {
            ufsd_buf_free(anchor, req->buf);
            req->buf = NULL;
        }

        /* FWRITE 4K path: free the CSA buffer after dispatch consumed it */
        if (req->func == UFSREQ_FWRITE && req->buf != NULL) {
            ufsd_buf_free(anchor, req->buf);
            req->buf = NULL;
        }

        if (rc == UFSD_RC_OK) {
            anchor->stat_requests++;
        } else if (rc == UFSD_RC_IO      ||
                   rc == UFSD_RC_NOSPACE ||
                   rc == UFSD_RC_NOINODES||
                   rc == UFSD_RC_CORRUPT ||
                   rc == UFSD_RC_BADFUNC ||
                   rc == UFSD_RC_BADSESS ||
                   rc == UFSD_RC_INVALID) {
            /* Hard errors only: I/O failures and protocol violations.
            ** Soft filesystem responses (NOFILE, ISDIR, EXIST, etc.)
            ** are normal outcomes and do not increment the error counter. */
            anchor->stat_errors++;
        } else {
            anchor->stat_requests++;
        }

        ufsd_complete(anchor, req);
        __prob(savekey, NULL);
    }

    /* Free staging buffer in problem state (key 8).
    ** free() issues FREEMAIN SVC which requires the caller's PSW key
    ** to match the storage key.  The staging buffer was malloc'd in
    ** do_fread (problem state, key 8), so it must be freed here,
    ** NOT inside the key-0 block above (S378 abend). */
    if (stg_free) free(stg_free);

    ufsd_trace(anchor, UFSD_T_COMPLETE, req->session_token,
               (unsigned short)rc);

    /* req block is freed by the SVC routine after WAIT returns */
}
