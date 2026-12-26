/* UFSRIG.H - the part of the host rigs that every one of them needs
**
** The host tests that run libufs against the real file layer.  Only the two
** ends are stand-ins: libufs_transport() plays the SVC routine and ufsd_dispatch's
** response copying, and the block device is the includer's own.  What is here
** is the rest: the clock and 64-bit stubs, the global file table walk, the
** session the requests run in, and the SVC routine's stand-in.
**
** The includer defines TOKEN before including this file, and ufsd_blk_read,
** ufsd_blk_write and wtof itself.  Everything is a file static or a plain
** function of a test program; this is not an AC(1) module.
*/

#ifndef UFSRIG_H
#define UFSRIG_H

#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsfmt.h"
#include "ufsfmtf.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

static UFSD_STC     g_stc;
static UFSD_ANCHOR  g_anchor;
static UFSD_SESSION g_sess;
static UFSD_UFS     g_ufs;
static UFSD_SESSION *g_rig_sess;        /* the session the requests run in */
static UFSD_GFILE   g_gfiles[UFSD_MAX_GFILES];
static unsigned     g_rig_client_ascb;  /* the ASCB the next request comes from */
static UFSREQ      *g_rig_parked;       /* the FLOCK request that waits, if any */
#ifdef RIG_SESS_REAL
static int          g_rig_real_sess;    /* non-zero: ufsnew/ufsfree are real   */
#endif

void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }
void __64_from_u32(__64 *r, unsigned v) { (void)v; memset(r, 0, sizeof *r); }
void __64_mul_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }
void __64_add_u32(__64 *a, unsigned v, __64 *r) { (void)a; (void)v; (void)r; }

/* The real ufsd#gft.c enters supervisor state for its init; these two are
** its plain table walk. */
int
ufsd_gft_alloc(UFSD_ANCHOR *anchor, unsigned *out_idx)
{
    unsigned i;

    for (i = 0; i < anchor->max_gfiles; i++) {
        if (!(anchor->gfiles[i].flags & UFSD_GF_USED)) {
            memset(&anchor->gfiles[i], 0, sizeof(UFSD_GFILE));
            anchor->gfiles[i].flags = UFSD_GF_USED;
            *out_idx = i;
            return UFSD_RC_OK;
        }
    }
    return UFSD_RC_NOREQ;
}

void
ufsd_gft_release(UFSD_ANCHOR *anchor, unsigned idx)
{
    memset(&anchor->gfiles[idx], 0, sizeof(UFSD_GFILE));
}

/* The records of a RAM volume, for ufsfmt_f2_write(): img holds nrec records
** of bsz bytes. */
typedef struct rig_f2io {
    unsigned char *img;
    unsigned       nrec;
    unsigned       bsz;
} RIG_F2IO;

static int
rig_f2_read(void *arg, unsigned rec, void *buf)
{
    const RIG_F2IO *a = (const RIG_F2IO *)arg;

    if (rec >= a->nrec) return 1;
    memcpy(buf, a->img + (size_t)rec * a->bsz, a->bsz);
    return 0;
}

static int
rig_f2_write(void *arg, unsigned rec, void *buf)
{
    RIG_F2IO *a = (RIG_F2IO *)arg;

    if (rec >= a->nrec) return 1;
    memcpy(a->img + (size_t)rec * a->bsz, buf, a->bsz);
    return 0;
}

/* A format 2 volume of nrec records of bsz bytes (1,024-byte fragments, groups
** of 1 MB, one inode for each nbpi bytes), zeroed in img, written the way
** UFSFMT does it: the groups, the summaries, the root directory and the
** superblock.  Returns 0 when it is written, else the code of
** ufsfmt_f2_geometry() or ufsfmt_f2_write(). */
static inline int
rig_format2(unsigned char *img, unsigned nrec, unsigned bsz, unsigned nbpi)
{
    UFSFMT_F2    g;
    UFSFMT_F2_IO io;
    RIG_F2IO     a;
    int          rc;

    a.img  = img;
    a.nrec = nrec;
    a.bsz  = bsz;
    rc = ufsfmt_f2_geometry(&g, nrec, bsz, 1024U, 1U, nbpi);
    if (rc != UFSFMT_F2_OK) return rc;
    io.read  = rig_f2_read;
    io.write = rig_f2_write;
    io.arg   = &a;
    return ufsfmt_f2_write(&g, &io, 1U, 0, 0);
}

/* A client session at the root of disk 0: the file table, the anchor that
** points to g_stc, the libufs state and the server's session. */
static void
rig_session(void)
{
    unsigned i;

    memset(g_gfiles, 0, sizeof g_gfiles);
    memset(&g_anchor, 0, sizeof g_anchor);
    g_anchor.gfiles     = g_gfiles;
    g_anchor.max_gfiles = UFSD_MAX_GFILES;
    g_anchor.server_stc = &g_stc;
#ifdef RIG_SESS_FIND
    g_anchor.sessions     = &g_sess;
    g_anchor.max_sessions = 1U;
#endif

    memset(&g_ufs, 0, sizeof g_ufs);
    strcpy(g_ufs.cwd, "/");
    g_ufs.cwd_ino  = UFSD_ROOT_INO;
    g_ufs.disk_idx = 0;

    memset(&g_sess, 0, sizeof g_sess);
    g_rig_sess = &g_sess;
    memcpy(g_sess.eye, "UFSDSESS", 8);
    g_sess.token = TOKEN;
    g_sess.flags = UFSD_SESS_ACTIVE;
    g_sess.ufs   = &g_ufs;
    for (i = 0; i < UFSD_MAX_FD; i++)
        g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;
}

/* ============================================================
** The SVC routine stand-in: what ufsd_dispatch and the SVC routine do with a
** request, minus the key-0 window and the cross-address-space post.
** ============================================================ */

static int
serve(UFSCALL *u)
{
    UFSREQ  *req;
    char     resp[UFSREQ_MAX_INLINE];
    unsigned rlen = 0;
    int      rc;
#ifdef RIG_SESS_FIND
    UFSD_SESSION *sess;
#endif

#ifdef RIG_SESS_REAL
    /* The open and the close of ufsd#ses.c, as ufsd_dispatch calls them, once
    ** the test has asked for them (g_rig_real_sess). */
    if (g_rig_real_sess
        && (u->func == UFSREQ_SESS_OPEN || u->func == UFSREQ_SESS_CLOSE)) {
        UFSREQ   r;
        unsigned token = 0;

        memset(&r, 0, sizeof r);
        r.session_token = u->token;
        r.client_ascb   = (void *)(size_t)g_rig_client_ascb;
        if (u->func == UFSREQ_SESS_OPEN) {
            u->rc = ufsd_sess_open(&g_anchor, &r, &token);
            *(unsigned *)u->data = token;
            u->data_len = (unsigned)sizeof(unsigned);
        } else {
            u->rc       = ufsd_sess_close(&g_anchor, &r);
            u->data_len = 0;
        }
        return 0;
    }
#endif
    if (u->func == UFSREQ_SESS_OPEN) {
        *(unsigned *)u->data = TOKEN;
        u->data_len = (unsigned)sizeof(unsigned);
        u->rc       = UFSD_RC_OK;
        return 0;
    }
    if (u->func == UFSREQ_SESS_CLOSE) {
        u->data_len = 0;
        u->rc       = UFSD_RC_OK;
        return 0;
    }

    req = (UFSREQ *)calloc(1, sizeof *req);
    memcpy(req->eye, "UFSREQ__", 8);
    req->func          = u->func;
    req->session_token = u->token;
    req->client_ascb   = (void *)(size_t)g_rig_client_ascb;
    req->data_len      = u->data_len;
    memcpy(req->data, u->data, sizeof req->data);

    if (u->func == UFSREQ_FWRITE && u->buf_ptr != NULL) {
        req->buf = (UFSBUF *)calloc(1, sizeof(UFSBUF));
        memcpy(req->buf->data, u->buf_ptr, u->buf_len);
    }
    if (u->func == UFSREQ_FREAD && u->data_len >= 8U
        && *(unsigned *)(u->data + 4) > UFSREQ_MAX_INLINE - 4U)
        req->buf = (UFSBUF *)calloc(1, sizeof(UFSBUF));

    memset(resp, 0, sizeof resp);
    g_stc.busy = 1U;                    /* as the main loop of ufsd.c does */
#ifdef RIG_SESS_FIND
    /* The lookup ufsd_dispatch does: the token and the caller's address space. */
    sess = ufsd_sess_find(&g_anchor, req);
    rc   = sess != NULL ? ufsd_fil_dispatch(&g_anchor, sess, req, resp, &rlen)
                        : UFSD_RC_BADSESS;
#else
    rc = ufsd_fil_dispatch(&g_anchor, g_rig_sess, req, resp, &rlen);
#endif
    g_stc.busy = 0U;

    /* A FLOCK that waits: the dispatcher does not answer it.  The request
    ** block stays with its parker until the includer's post function (the
    ** table's) answers it and frees it. */
    if (rc == UFSD_RC_PARKED) {
        g_rig_parked = req;
        u->rc        = rc;
        u->data_len  = 0;
        free(req->buf);
        return SSRTOK;
    }

    u->rc       = rc;
    u->data_len = 0;
    if (u->func == UFSREQ_FREAD && rc == UFSD_RC_OK && rlen == 4U) {
        unsigned bread = *(unsigned *)resp;
        char    *stg   = *(char **)(resp + 4);

        memcpy(u->data, resp, 4U);
        u->data_len = 4U;
        if (stg != NULL && bread > 0 && u->buf_ptr != NULL)
            memcpy(u->buf_ptr, stg, bread);
        free(stg);
    } else if (rlen > 0) {
        u->data_len = rlen;
        memcpy(u->data, resp, rlen);
    }

    free(req->buf);
    free(req);
    return 0;
}

int
libufs_transport(UFSCALL *u)
{
    return serve(u);
}

#endif /* UFSRIG_H */
