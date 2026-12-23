/* UFSD#FLP.C - answering a parked FLOCK request (the MVS side of ufsdflk.h)
**
** The lock table (ufsd#flk.c) is portable and decides who is granted what;
** this is the one function it calls to answer a request, and the only part
** that touches CSA.  It is a file of its own so that the host tests of the
** lock table and of the request files do not need the key-0 window.
**
** ufsd_flk_post  (UFSD@FKP)  answer a parked request, or drop it
*/

#include "ufsd.h"
#include <stddef.h>
#include <mvs/apf.h>
#include <mvs/xmem.h>
#include <s370/atomic.h>

/* ============================================================
** ufsd_flk_post
**
** Answer a FLOCK request that was parked (UFSD_FLKPOST, ufsdflk.h): the
** result goes into the request block and the client's ECB is posted, as at
** the end of ufsd_dispatch.  UFSD_FLK_ABANDON: the client's address space has
** ended.  Nobody is posted; the router that owned the request block never
** ran its exit, so the block goes back to the pool here and the in-flight
** count the router took is given back.
** ============================================================ */
void
ufsd_flk_post(UFSD_ANCHOR *anchor, UFSREQ *req, int rc)
{
    unsigned char savekey;
    unsigned      token;

    if (!anchor || !req) return;
    token = req->session_token;

    if (__super(PSWKEY0, &savekey)) return;
    if (rc == UFSD_FLK_ABANDON) {
        ufsd_pool_push(&anchor->req_pool, req,
                       (unsigned)offsetof(UFSREQ, next));
        __uinc(&anchor->free_count);
        __udec(&anchor->inflight);
    } else {
        req->rc        = rc;
        req->errno_val = 0;
        req->data_len  = 0;
        anchor->stat_requests++;
        __xmpost(req->client_ascb, req->client_ecb_ptr, 0);
    }
    __prob(savekey, NULL);

    ufsd_trace(anchor, UFSD_T_COMPLETE, token,
               (unsigned short)(rc == UFSD_FLK_ABANDON ? UFSD_RC_BADSESS : rc));
}
