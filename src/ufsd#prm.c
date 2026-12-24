/* UFSD#PRM.C - permission checks (plan-2.0 C.5, #289)
**
** The rules are in include/ufsdprm.h.  Nothing here touches the disk or any
** control block but the session's identity and the inode it is handed, so
** the decision is host-tested whole (TSTUFSPM).
**
** Every function fails closed: a NULL session or inode, an owner or group
** that is not a number, or a session whose ids do not fit are refused, never
** passed.
**
** No writable static data: the module is part of UFSD, which is linked AC(1)
** (CLAUDE.md, constraint 7).
*/

#include "ufsd.h"
#include "ufsdprm.h"
#include <string.h>

int
ufsd_prm_id(const char *text, unsigned *id)
{
    unsigned n = 0U;
    unsigned v = 0U;

    while (n < 9U && text[n] >= '0' && text[n] <= '9')
        v = v * 10U + (unsigned)(text[n++] - '0');
    if (n == 0U || n > 8U || text[n] != '\0') return 0;
    *id = v;
    return 1;
}

int
ufsd_prm_text(char *dst, unsigned id)
{
    char     tmp[9];
    unsigned n = 0U;
    unsigned i;

    dst[0] = '\0';
    if (id > UFSD_PRM_IDMAX) return 0;
    do {
        tmp[n++] = (char)('0' + (id % 10U));
        id /= 10U;
    } while (id != 0U);
    for (i = 0U; i < n; i++) dst[i] = tmp[n - 1U - i];
    dst[n] = '\0';
    return 1;
}

/* The owner and the group of an inode as numbers; one that is not a number
** is UFSD_PRM_NOID, which no uid or gid of a session is taken to be. */
static unsigned
owner_of(const UFSD_DINODE *d)
{
    unsigned id;

    return ufsd_prm_id(d->owner, &id) ? id : UFSD_PRM_NOID;
}

static unsigned
group_of(const UFSD_DINODE *d)
{
    unsigned id;

    return ufsd_prm_id(d->group, &id) ? id : UFSD_PRM_NOID;
}

/* The session is in group gid: its primary or one of the others. */
static int
in_group(const UFSD_SESSION *s, unsigned gid)
{
    unsigned i;

    if (gid == UFSD_PRM_NOID) return 0;
    if (s->gid == gid) return 1;
    for (i = 0U; i < (unsigned)s->ngroups && i < (unsigned)UFSD_ID_MAXGRP; i++)
        if (s->groups[i] == gid) return 1;
    return 0;
}

static int
is_owner(const UFSD_SESSION *s, const UFSD_DINODE *d)
{
    unsigned o = owner_of(d);

    return o != UFSD_PRM_NOID && o == s->uid;
}

int
ufsd_prm_check(const UFSD_SESSION *s, const UFSD_DINODE *d, unsigned want)
{
    unsigned bits;

    if (s == NULL || d == NULL) return UFSD_RC_EACCES;
    want &= 7U;

    if (s->uid == 0U) {
        /* Root may read and write anything and search any directory; it may
        ** execute a file only if somebody could. */
        if ((want & UFSD_PRM_X) != 0U
            && (d->mode & UFSD_IFMT) != UFSD_IFDIR
            && (d->mode & 0111U) == 0U)
            return UFSD_RC_EACCES;
        return UFSD_RC_OK;
    }

    if (is_owner(s, d))               bits = ((unsigned)d->mode >> 6) & 7U;
    else if (in_group(s, group_of(d))) bits = ((unsigned)d->mode >> 3) & 7U;
    else                              bits = (unsigned)d->mode & 7U;

    return (bits & want) == want ? UFSD_RC_OK : UFSD_RC_EACCES;
}

int
ufsd_prm_dirmod(const UFSD_SESSION *s, const UFSD_DINODE *dir,
                const UFSD_DINODE *entry)
{
    int rc = ufsd_prm_check(s, dir, UFSD_PRM_W | UFSD_PRM_X);

    if (rc != UFSD_RC_OK) return rc;
    if (entry == NULL || s->uid == 0U
        || (dir->mode & UFSD_PRM_ISVTX) == 0U)
        return UFSD_RC_OK;
    if (is_owner(s, dir) || is_owner(s, entry)) return UFSD_RC_OK;
    return UFSD_RC_PERM;
}

int
ufsd_prm_owner(const UFSD_SESSION *s, const UFSD_DINODE *d)
{
    if (s == NULL || d == NULL) return UFSD_RC_PERM;
    return s->uid == 0U || is_owner(s, d) ? UFSD_RC_OK : UFSD_RC_PERM;
}

int
ufsd_prm_new(const UFSD_SESSION *s, const UFSD_DINODE *parent,
             UFSD_DINODE *d, unsigned type, unsigned perm)
{
    if (s == NULL || parent == NULL || d == NULL) return UFSD_RC_EACCES;
    if (!ufsd_prm_text(d->owner, s->uid)) return UFSD_RC_EACCES;

    memcpy(d->group, parent->group, sizeof d->group);
    perm &= UFSD_PRM_BITS;
    if (s->uid != 0U && !in_group(s, group_of(parent)))
        perm &= ~UFSD_PRM_ISGID;   /* same rule as CHMOD */
    d->mode = (unsigned short)(type | perm);
    return UFSD_RC_OK;
}

int
ufsd_prm_chmod(const UFSD_SESSION *s, UFSD_DINODE *d, unsigned perm)
{
    int rc = ufsd_prm_owner(s, d);

    if (rc != UFSD_RC_OK) return rc;
    perm &= UFSD_PRM_BITS;
    if (s->uid != 0U && !in_group(s, group_of(d)))
        perm &= ~UFSD_PRM_ISGID;
    d->mode = (unsigned short)((d->mode & UFSD_IFMT) | perm);
    return UFSD_RC_OK;
}

int
ufsd_prm_chown(const UFSD_SESSION *s, UFSD_DINODE *d, unsigned uid,
               unsigned gid)
{
    char     otext[9];
    char     gtext[9];
    int      changed = 0;

    memset(otext, 0, sizeof otext);
    memset(gtext, 0, sizeof gtext);
    if (s == NULL || d == NULL) return UFSD_RC_PERM;

    if (uid != UFSD_PRM_NOID && uid > UFSD_PRM_IDMAX) return UFSD_RC_INVALID;
    if (gid != UFSD_PRM_NOID && gid > UFSD_PRM_IDMAX) return UFSD_RC_INVALID;

    if (s->uid != 0U) {
        /* The owner keeps the file and may hand it to a group it is in. */
        if (!is_owner(s, d)) return UFSD_RC_PERM;
        if (uid != UFSD_PRM_NOID && uid != s->uid) return UFSD_RC_PERM;
        if (gid != UFSD_PRM_NOID && !in_group(s, gid)) return UFSD_RC_PERM;
    }

    if (uid != UFSD_PRM_NOID) {
        (void)ufsd_prm_text(otext, uid);
        if (strcmp(otext, d->owner) != 0) changed = 1;
        memcpy(d->owner, otext, sizeof d->owner);
    }
    if (gid != UFSD_PRM_NOID) {
        (void)ufsd_prm_text(gtext, gid);
        if (strcmp(gtext, d->group) != 0) changed = 1;
        memcpy(d->group, gtext, sizeof d->group);
    }
    if (changed && (d->mode & UFSD_IFMT) == UFSD_IFREG)
        d->mode = (unsigned short)(d->mode
                                   & ~(UFSD_PRM_ISUID | UFSD_PRM_ISGID));
    return UFSD_RC_OK;
}
