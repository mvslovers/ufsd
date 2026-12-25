/* UFSD#UMN.C - a disk leaves the server's tables (#400)
**
** Portable C, host-tested (TSTUFSNM).  UNMOUNT itself (ufsd#ini.c) closes the
** filesystem and frees the data set; this is the part that only moves what
** the server holds in storage.
**
** ufsd_disk_remove  (UFSD@UMN)  take one slot out of the table of disks
**
** The table has no holes: every disk after the removed one moves down a slot.
** An open file or directory and the current directory of a session name their
** disk by its slot, so they have to move with it.  Those on the removed disk
** name no slot any more (-1), and no later MOUNT can give them one back: an
** open file answers every access with UFSD_RC_IO until it is closed
** (ufsd#fil.c), and the session has no current directory until the next
** CHGDIR, as after the removal of that directory.
*/

#include "ufsd.h"

/* The slot `idx` names after slot `removed` is gone; -1: it was that one. */
static inline int
slot_after(int idx, unsigned removed)
{
    if (idx == (int)removed) return -1;
    return idx > (int)removed ? idx - 1 : idx;
}

/* ============================================================
** ufsd_disk_remove
**
** Take slot `removed` out of the table of disks.  The disk in it is closed
** already.
** ============================================================ */
void
ufsd_disk_remove(UFSD_ANCHOR *anchor, UFSD_STC *stc, unsigned removed)
{
    if (!stc || removed >= stc->ndisks) return;

    if (anchor) {
        /* The locks first, while the open files still name their disk. */
        ufsd_flk_disk_gone(anchor, (int)removed);

        for (unsigned i = 0; anchor->gfiles && i < anchor->max_gfiles; i++) {
            UFSD_GFILE *g = &anchor->gfiles[i];

            if (g->flags & UFSD_GF_USED)
                g->disk_idx = slot_after(g->disk_idx, removed);
        }

        for (unsigned i = 0; anchor->sessions && i < anchor->max_sessions;
             i++) {
            const UFSD_SESSION *s = &anchor->sessions[i];
            UFSD_UFS           *ufs;

            if (!(s->flags & UFSD_SESS_ACTIVE) || !s->ufs) continue;
            ufs = (UFSD_UFS *)s->ufs;
            ufs->disk_idx = slot_after(ufs->disk_idx, removed);
            if (ufs->disk_idx < 0) ufs->cwd_ino = 0U;
        }
    }

    /* The mount point table is indexed like disks[], so it moves with it
    ** (issue #52) -- before ndisks drops, which is its own bound. */
    ufsd_mount_remove(stc->mountpt, stc->ndisks, removed);

    for (unsigned i = removed; i + 1U < stc->ndisks; i++)
        stc->disks[i] = stc->disks[i + 1U];
    stc->disks[--stc->ndisks] = NULL;
}
