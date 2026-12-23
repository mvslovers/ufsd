/* UFSD#IDS.C - the identity of a session (plan-2.0 C.3, #288)
**
** Each session carries a uid, a primary gid and up to 16 supplementary gids,
** besides the owner and group names the session keeps for a mount's OWNER()
** check and for the inode UFSD builds.  They come
** from one of two places:
**
**   an unauthorized caller   the user id the SVC routine read from the
**                            caller's ACEE and stamped into the request
**                            (UFSREQ.client_user: the caller supplies none
**                            of it), mapped through /etc/passwd; no ACEE, or
**                            a user id with no entry, is nobody
**   an authorized caller     whatever it sets with SETUSER; until it does,
**                            nobody.  Its ACEE is not read: ASXBSENV is one
**                            slot of the address space that every thread of
**                            an authorized server may swap (ufsd#10), and the
**                            routine does not follow a pointer another task
**                            can free
**
** ufsd_ident_open     set the identity of a session that was just opened
** ufsd_ident_setuser  SETUSER: authorized callers only, EPERM for the rest
**
** F UFSD,REFRESH reads the files again; a session that is open keeps the
** identity it was given, the next open gets the new one.
**
** GETUSER answers the run of the session from uid to group as it stands
** (UFSD_GETUSER_RLEN bytes, checked below).
**
** The session owner and group names (what the owner check of a mount compares
** and the inode UFSD builds carries; the disk stores the numbers) are the ACEE's user id, whether it has
** an entry or not, and empty for a group; SETUSER sets both as it is given.
** UFSD does not map a group name: the gid of a user is the one /etc/passwd
** gives it, or what the numeric SETUSER says.
*/

#include "ufsd.h"
#include <stddef.h>
#include <string.h>

typedef char ufsd_ids_run[(offsetof(UFSD_SESSION, group) + 9U
                           - offsetof(UFSD_SESSION, uid)
                           == UFSD_GETUSER_RLEN) ? 1 : -1];

/* The ids of a user id (NUL-terminated); nobody when it has no entry. */
static void
map_ids(const UFSD_IDTAB *t, UFSD_SESSION *s, const char *user)
{
    unsigned ng = 0U;

    s->uid = s->gid = UFSD_ID_NOBODY;
    memset(s->groups, 0, sizeof s->groups);
    s->idsrc = (unsigned char)(ufsd_idn_user(t, user, &s->uid, &s->gid,
                                             s->groups, UFSD_ID_MAXGRP, &ng)
                               ? UFSD_ID_SRC_ACEE : UFSD_ID_SRC_NOBODY);
    s->ngroups = (unsigned char)ng;
}

/* Owner, group and ids of a session from a user id (NUL-terminated, "" for
** none): the owner name is the user id whether it has an entry or not. */
static void
from_user(const UFSD_IDTAB *t, UFSD_SESSION *s, const char *user)
{
    memset(s->owner, 0, sizeof s->owner);
    memset(s->group, 0, sizeof s->group);
    strncpy(s->owner, user, 8);
    map_ids(t, s, user);
}

void
ufsd_ident_open(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    char     user[9];
    unsigned n = 0U;

    if (req != NULL && (req->client_flags & UFSREQ_CF_AUTH) == 0U)
        for (; n < 8U && req->client_user[n] != '\0'
               && req->client_user[n] != ' '; n++)
            user[n] = req->client_user[n];
    user[n] = '\0';
    from_user(stc ? stc->idtab : NULL, sess, user);
}

/* SETUSER request, data[]:
**   [0..8]   user id, NUL-terminated
**   [9..17]  group name, NUL-terminated, or empty
**            (data_len 18: the uid, gid and groups are mapped through the files)
**   [18..21] uid
**   [22..25] gid
**   [26..27] number of supplementary gids n, at most 16
**   [28..29] zero
**   [30..]   n gids
**            (data_len 30 + 4n: the numbers as given) */
int
ufsd_ident_setuser(UFSD_STC *stc, UFSD_SESSION *sess, const UFSREQ *req)
{
    const UFSD_IDTAB *t = stc ? stc->idtab : NULL;
    unsigned short    ng = 0U;

    if ((req->client_flags & UFSREQ_CF_AUTH) == 0U) return UFSD_RC_PERM;
    if (req->data_len != 18U) {
        if (req->data_len < 30U) return UFSD_RC_INVALID;
        memcpy(&ng, req->data + 26, sizeof ng);
        if (ng > UFSD_ID_MAXGRP || req->data_len != 30U + 4U * (unsigned)ng)
            return UFSD_RC_INVALID;
    }

    memset(sess->owner, 0, sizeof sess->owner);
    memset(sess->group, 0, sizeof sess->group);
    strncpy(sess->owner, req->data, 8);
    strncpy(sess->group, req->data + 9, 8);
    if (req->data_len == 18U) {
        map_ids(t, sess, sess->owner);
    } else {
        memcpy(&sess->uid, req->data + 18, 4);
        memcpy(&sess->gid, req->data + 22, 4);
        memset(sess->groups, 0, sizeof sess->groups);
        memcpy(sess->groups, req->data + 30, 4U * (unsigned)ng);
        sess->ngroups = (unsigned char)ng;
    }
    sess->idsrc = UFSD_ID_SRC_SETUSER;
    return UFSD_RC_OK;
}
