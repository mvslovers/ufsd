/* UFSRIG.H - the part of the host rigs that every one of them needs
**
** TSTUFSBA and TSTUFSSL run libufs against the real file layer.  Only the two
** ends are stand-ins: libufs_transport() plays the SVC routine and ufsd_dispatch's
** response copying, and the block device is the includer's own.  What is here
** is the rest: the clock and 64-bit stubs, the global file table walk, the
** session the requests run in, and the router.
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
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

static UFSD_STC     g_stc;
static UFSD_ANCHOR  g_anchor;
static UFSD_SESSION g_sess;
static UFSD_UFS     g_ufs;
static UFSD_GFILE   g_gfiles[UFSD_MAX_GFILES];
static unsigned     g_rig_client_ascb;  /* the ASCB the next request comes from */
static UFSREQ      *g_rig_parked;       /* the FLOCK request that waits, if any */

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

/* The superblock UFSFMT writes for the geometry g: the counts, the layout and
** the free block and inode caches. */
static void
rig_superblock(UFSD_SB *sb, const UFSFMT_GEOM *g)
{
    unsigned i;

    sb->datablock_start  = g->datablock_start;
    sb->volume_size      = g->total_blocks;
    sb->total_freeblock  = g->total_freeblock;
    sb->total_freeinode  = g->total_freeinode;
    sb->nfreeblock       = g->nfreeblock;
    sb->nfreeinode       = g->nfreeinode;
    sb->inodes_per_block = g->inodes_per_block;
    sb->blksize_shift    = g->blksize_shift;
    sb->ilist_sector     = UFSFMT_ILIST_SECTOR;
    for (i = 0; i < UFSFMT_MAX_FREEBLOCK; i++) sb->freeblock[i] = g->freeblock[i];
    for (i = 0; i < UFSFMT_MAX_FREEINODE; i++) sb->freeinode[i] = g->freeinode[i];
}

/* A format 1 volume of nblk blocks of bsz bytes, zeroed in img, formatted the way
** UFSFMT does it: the free chain, the root inode and directory, the superblock.
** Returns the result of ufsfmt_geometry(), UFSFMT_GEOM_OK when it is written. */
static inline int
rig_format1(unsigned char *img, unsigned nblk, unsigned bsz)
{
    UFSFMT_GEOM  g;
    UFSD_DINODE *root;
    UFSD_DIRENT *de;
    struct { unsigned n; unsigned blk[UFSFMT_MAX_FREEBLOCK]; } ch;
    unsigned     b, cs;
    int          rc = ufsfmt_geometry(&g, nblk, bsz, 50.0);

    if (rc != UFSFMT_GEOM_OK) return rc;

    memset(img + (size_t)UFSFMT_ILIST_SECTOR * bsz, 0xFF, 2U * UFSFMT_INODE_SIZE);

    cs = g.datablock_start;
    memset(&ch, 0, sizeof ch);
    for (b = g.chain_start; b < g.total_blocks; b++) {
        ch.blk[ch.n++] = b;
        if (ch.n == UFSFMT_MAX_FREEBLOCK || b + 1U == g.total_blocks) {
            memcpy(img + (size_t)cs * bsz, &ch, sizeof ch);
            cs = ch.blk[0];
            memset(&ch, 0, sizeof ch);
        }
    }

    root = (UFSD_DINODE *)(img + (size_t)UFSFMT_ILIST_SECTOR * bsz + UFSFMT_INODE_SIZE);
    memset(root, 0, sizeof *root);
    root->mode     = (unsigned short)(UFSD_IFDIR | 0755U);
    root->nlink    = 2;
    root->filesize = 2U * UFSFMT_DIRENT_SIZE;
    root->addr[0]  = g.root_block;
    de = (UFSD_DIRENT *)(img + (size_t)g.root_block * bsz);
    de[0].ino = UFSFMT_ROOT_INO;  strcpy(de[0].name, ".");
    de[1].ino = UFSFMT_ROOT_INO;  strcpy(de[1].name, "..");

    rig_superblock((UFSD_SB *)(img + bsz), &g);
    return UFSFMT_GEOM_OK;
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
    memcpy(g_sess.eye, "UFSDSESS", 8);
    g_sess.token = TOKEN;
    g_sess.flags = UFSD_SESS_ACTIVE;
    g_sess.ufs   = &g_ufs;
    for (i = 0; i < UFSD_MAX_FD; i++)
        g_sess.fd_table[i].gfile_idx = UFSD_FD_UNUSED;
}

/* ============================================================
** The SVC routine stand-in: what ufsd_dispatch and the router do with a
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
    rc = ufsd_fil_dispatch(&g_anchor, &g_sess, req, resp, &rlen);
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
