/* UFSMGRI.C - UFSMIGR: owner and group names to uid and gid
**
** Format 1 names the owner and the group of a file (8 characters of an MVS
** user id); format 2 numbers them.  The rules are those of `ufsd-utils
** convert`:
**
**   - an owner is looked up in passwd; a group in group, and if it is not
**     there, as the name of a user in passwd, which gives that user's gid;
**   - the names are matched in any case, as UFSD matches an MVS user id;
**   - when a name occurs twice, the first line counts (the lines of the job's
**     own data sets come before those of the target);
**   - no owner, or no group, is root: 0.
**
** The files are Unix text (plan-2.0 C.4):
**
**   name:x:uid:gid:comment:home:shell
**   name:x:gid:member,member,...
**
** The tables are one allocation each that doubles; a name of more than 8
** characters is dropped, since no owner of format 1 can match it.
*/

#include "ufsmigr.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define IDS_NAME      8U
#define IDS_MAX_ENTRY 65536U        /* entries of one table                  */

typedef struct ids_ent IDS_ENT;
struct ids_ent {
    char     name[IDS_NAME + 1U];   /* upper case                            */
    unsigned id;                    /* uid, or the gid of a group            */
    unsigned gid;                   /* passwd only: the user's gid           */
};

typedef struct ids_tab IDS_TAB;
struct ids_tab {
    IDS_ENT *e;
    unsigned n;
    unsigned cap;
};

struct mig_ids {
    IDS_TAB  user;
    IDS_TAB  group;
};

MIG_IDS *
mig_ids_new(void)
{
    return (MIG_IDS *)calloc(1U, sizeof(MIG_IDS));
}

void
mig_ids_free(MIG_IDS *ids)
{
    if (!ids) return;
    free(ids->user.e);
    free(ids->group.e);
    free(ids);
}

static IDS_ENT *
tab_find(const IDS_TAB *t, const char *name)
{
    unsigned i;

    for (i = 0U; i < t->n; i++)
        if (strcmp(t->e[i].name, name) == 0) return &t->e[i];
    return NULL;
}

static int
tab_add(IDS_TAB *t, const char *name, unsigned id, unsigned gid)
{
    IDS_ENT *e;

    if (tab_find(t, name)) return MIGI_OK;      /* the first line counts */
    if (t->n == t->cap) {
        unsigned ncap = t->cap ? t->cap * 2U : 32U;

        if (ncap > IDS_MAX_ENTRY) return MIGI_NOMEM;
        e = (IDS_ENT *)realloc(t->e, ncap * sizeof *e);
        if (!e) return MIGI_NOMEM;
        t->e   = e;
        t->cap = ncap;
    }
    e = &t->e[t->n++];
    strcpy(e->name, name);
    e->id  = id;
    e->gid = gid;
    return MIGI_OK;
}

/* Digits only, up to 4,294,967,295. */
static int
num(const char *s, unsigned len, unsigned *out)
{
    unsigned v = 0U;
    unsigned i;

    if (len == 0U) return 0;
    for (i = 0U; i < len; i++) {
        unsigned d;

        if (s[i] < '0' || s[i] > '9') return 0;
        d = (unsigned)(s[i] - '0');
        if (v > (0xFFFFFFFFU - d) / 10U) return 0;
        v = v * 10U + d;
    }
    *out = v;
    return 1;
}

int
mig_ids_line(MIG_IDS *ids, int kind, const char *line, unsigned len)
{
    const char *f[4];
    unsigned    fl[4];
    unsigned    nf = 0U;
    unsigned    start = 0U;
    unsigned    i;
    unsigned    id;
    unsigned    gid = 0U;
    unsigned    need = (kind == MIG_PASSWD) ? 4U : 3U;
    char        name[IDS_NAME + 1U];

    /* A record of a fixed-length data set is padded with blanks. */
    while (len > 0U && isspace((unsigned char)line[len - 1U])) len--;
    while (start < len && isspace((unsigned char)line[start])) start++;
    if (start == len || line[start] == '#') return MIGI_OK;
    line += start;
    len  -= start;

    /* The first four fields; the rest of the line is not looked at. */
    f[0] = line;
    for (i = 0U; i < len; i++) {
        if (line[i] != ':') continue;
        fl[nf] = (unsigned)(line + i - f[nf]);
        if (++nf == 4U) break;
        f[nf] = line + i + 1U;
    }
    if (nf < 4U) {
        fl[nf] = (unsigned)(line + len - f[nf]);
        nf++;
    }
    if (nf < need || fl[0] == 0U) return MIGI_BAD;

    if (kind == MIG_PASSWD) {
        if (!num(f[2], fl[2], &id) || !num(f[3], fl[3], &gid)) return MIGI_BAD;
    } else {
        if (!num(f[2], fl[2], &id)) return MIGI_BAD;
    }
    if (fl[0] > IDS_NAME) return MIGI_OK;
    for (i = 0U; i < fl[0]; i++)
        name[i] = (char)toupper((unsigned char)f[0][i]);
    name[fl[0]] = '\0';
    return tab_add(kind == MIG_PASSWD ? &ids->user : &ids->group, name, id, gid);
}

int
mig_ids_text(MIG_IDS *ids, int kind, const char *text, unsigned len,
             MIG_BADFN bad, void *arg)
{
    unsigned lineno = 0U;
    unsigned nbad = 0U;
    unsigned pos = 0U;
    unsigned end;
    int      rc;

    while (pos < len) {
        end = pos;
        while (end < len && text[end] != '\n') end++;
        lineno++;
        rc = mig_ids_line(ids, kind, text + pos, end - pos);
        if (rc == MIGI_NOMEM) return -1;
        if (rc == MIGI_BAD) {
            nbad++;
            if (bad) bad(arg, lineno);
        }
        pos = end + 1U;
    }
    return (int)nbad;
}

int
mig_ids_uid(const MIG_IDS *ids, const char *name, unsigned *uid)
{
    const IDS_ENT *e;
    char           up[IDS_NAME + 1U];
    unsigned       i;

    if (name[0] == '\0') { *uid = 0U; return 1; }
    if (strlen(name) > IDS_NAME) return 0;
    for (i = 0U; name[i]; i++) up[i] = (char)toupper((unsigned char)name[i]);
    up[i] = '\0';
    e = tab_find(&ids->user, up);
    if (!e) return 0;
    *uid = e->id;
    return 1;
}

int
mig_ids_gid(const MIG_IDS *ids, const char *name, unsigned *gid)
{
    const IDS_ENT *e;
    char           up[IDS_NAME + 1U];
    unsigned       i;

    if (name[0] == '\0') { *gid = 0U; return 1; }
    if (strlen(name) > IDS_NAME) return 0;
    for (i = 0U; name[i]; i++) up[i] = (char)toupper((unsigned char)name[i]);
    up[i] = '\0';
    e = tab_find(&ids->group, up);
    if (e) { *gid = e->id; return 1; }
    e = tab_find(&ids->user, up);
    if (!e) return 0;
    *gid = e->gid;
    return 1;
}
