/* UFSD#IDN.C - /etc/passwd and /etc/group (plan-2.0 C.3, C.4)
**
** Portable: the files come through a UFSD_IDSRC, so the host test feeds
** memory and UFSD feeds the root filesystem (ufsd#idr.c).  No writable
** static: the table is one heap block (an AC(1) module, constraint 7).
**
** ufsd_idn_load   read both files into a table, in two passes of the same
**                 code: the first counts what the second keeps, so the
**                 allocation is what the files hold and not the limit
** ufsd_idn_refresh the same for F UFSD,REFRESH: the new table replaces the
**                 one in use only when both files could be read
** ufsd_idn_user   user id -> uid, gid, supplementary gids
** (ufsd_idn_free  give it back: a macro, one heap block)
**
** What is kept of /etc/group is the gid of each group and who is a member:
** a membership is the index of a user and the index of a group, 4 bytes.  The
** name of a group is not kept; nothing asks for it.
*/

#include "ufsd.h"
#include "ufsdidn.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <mvs/wto.h>

typedef struct ufsd_idnent  IDENT;
typedef struct ufsd_idmem   IDMEM;

struct ufsd_idnent {
    char     name[UFSD_ID_NAMELEN];     /* upper case, blank padded        */
    unsigned uid;
    unsigned gid;
};

struct ufsd_idmem {
    unsigned short user;                /* index of a user                 */
    unsigned char  group;               /* index of a group                */
    unsigned char  pad;
};

struct ufsd_idtab {
    unsigned n[3];              /* users, groups, memberships in use       */
    unsigned cap[3];            /* the room for them                       */
    /* then cap[0] users, cap[1] gids (unsigned) and cap[2] memberships */
};

#define USERS(t)    ((IDENT *)((t) + 1))
#define GIDS(t)     ((unsigned *)(USERS(t) + (t)->cap[0]))
#define MEMBS(t)    ((IDMEM *)(GIDS(t) + (t)->cap[1]))

#define MAXFIELDS  8U
#define NOID       0xFFFFFFFFU

static const char *const s_file[2] = { "PASSWD", "GROUP" };

/* ============================================================
** scan
**
** One file from its start, a line at a time, into fn(ctx, line, lineno).
** line is NUL-terminated, without the line end and trailing blanks; a line
** over UFSD_ID_LINEMAX characters is given as an empty string with toolong
** set.  Returns 0, or what open() said, or UFSD_RC_IO.
** ============================================================ */
typedef void (*LINEFN)(void *ctx, char *line, unsigned lineno, int toolong);

static int
scan(UFSD_IDSRC *src, int which, LINEFN fn, void *ctx)
{
    char     line[UFSD_ID_LINEMAX + 1U];
    char     c;
    unsigned len = 0U, lineno = 1U;
    int      toolong = 0, n, rc;

    rc = src->open(src->ctx, which);
    if (rc != 0) return rc;

    /* a byte at a time: the files are a few hundred bytes, and the source
    ** has its block in storage */
    for (;;) {
        n = src->read(src->ctx, &c, 1U);
        if (n < 0) rc = UFSD_RC_IO;
        if (n > 0 && c != '\n' && c != 0x15 && c != 0x25 && c != 0x0A) {
            if (len < UFSD_ID_LINEMAX) line[len++] = c;
            else toolong = 1;
            continue;
        }
        if (n <= 0 && len == 0U && !toolong) break;
        while (len > 0U && (line[len - 1U] == '\r' || line[len - 1U] == ' '))
            len--;
        line[toolong ? 0U : len] = '\0';
        if (rc == 0) fn(ctx, line, lineno++, toolong);
        len = 0U;
        toolong = 0;
        if (n <= 0) break;
    }
    src->close(src->ctx);
    return rc;
}

/* ============================================================
** Fields
** ============================================================ */

/* digits only, at most 4,294,967,294 (all ones is "no id" in Unix) */
static int
number(const char *s, unsigned *out)
{
    unsigned v = 0U, d;

    if (*s == '\0') return 0;
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') return 0;
        d = (unsigned)(*s - '0');
        if (v > (NOID - 1U - d) / 10U) return 0;
        v = v * 10U + d;
    }
    *out = v;
    return 1;
}

/* A name of 1 to 8 characters without a blank, upper case, blank padded,
** into dst[8]. */
static int
name_ok(const char *s, char *dst)
{
    unsigned n = 0U;

    for (; s[n] != '\0'; n++) {
        if (n == UFSD_ID_NAMELEN || s[n] == ' ') return 0;
        dst[n] = (char)toupper((unsigned char)s[n]);
    }
    if (n == 0U) return 0;
    memset(dst + n, ' ', UFSD_ID_NAMELEN - n);
    return 1;
}

static int
find(const UFSD_IDTAB *t, const char *key)
{
    unsigned i;

    for (i = 0U; i < t->n[0]; i++)
        if (memcmp(USERS(t)[i].name, key, UFSD_ID_NAMELEN) == 0)
            return (int)i;
    return -1;
}

/* ============================================================
** The two passes
** ============================================================ */
typedef struct ld {
    UFSD_IDTAB  *t;         /* NULL: the counting pass                      */
    UFSD_IDINFO *info;
    int          w;         /* 0 passwd, 1 group                            */
    unsigned     n;         /* entries so far                               */
    unsigned     nm;        /* memberships so far                           */
} LD;

/* A line that is not kept: said once, in the second pass. */
static void
reject(LD *ld, unsigned lineno, const char *why)
{
    if (ld->t == NULL) return;
    wtof("UFSD178W /ETC/%s LINE %u: %s", s_file[ld->w], lineno, why);
    ld->info->skipped++;
}

/* The members of the group just kept: user names, a membership each. */
static void
members(LD *ld, unsigned lineno, char *p)
{
    UFSD_IDTAB *t = ld->t;
    char       *q;
    char        name[UFSD_ID_NAMELEN];
    unsigned    cap = t ? t->cap[2] : UFSD_ID_MAXMEMB;
    int         ui;

    for (; *p != '\0'; p = q) {
        for (q = p; *q != '\0' && *q != ','; q++) ;
        if (*q == ',') *q++ = '\0';
        if (!name_ok(p, name)) continue;
        if (t == NULL) {
            if (ld->nm < cap) ld->nm++;     /* room for every name */
            continue;
        }
        ui = find(t, name);
        if (ui < 0) continue;               /* a member with no passwd line */
        if (ld->nm >= cap) { reject(ld, lineno, "TOO MANY MEMBERSHIPS"); break; }
        MEMBS(t)[ld->nm].user  = (unsigned short)ui;
        MEMBS(t)[ld->nm].group = (unsigned char)(ld->n - 1U);
        ld->nm++;
    }
}

/* name:x:uid:gid... of /etc/passwd, name:x:gid:member,member of /etc/group */
static void
line_pass(void *ctx, char *line, unsigned lineno, int toolong)
{
    LD          *ld = (LD *)ctx;
    UFSD_IDTAB  *t  = ld->t;
    IDENT        e;
    char        *f[MAXFIELDS];
    char        *p;
    unsigned     nf, cap;
    int          w = ld->w;

    for (p = line; *p == ' ' || *p == '\t'; p++) ;
    if (*p == '#' || (*p == '\0' && !toolong)) return;
    if (toolong) { reject(ld, lineno, "LINE TOO LONG"); return; }

    /* cut the line at its colons, in place; what is past MAXFIELDS stays in
    ** the last field */
    f[0] = line;
    for (nf = 1U, p = line; *p != '\0'; p++)
        if (*p == ':' && nf < MAXFIELDS) {
            *p = '\0';
            f[nf++] = p + 1;
        }
    e.gid = 0U;
    if (nf < (w ? 3U : 4U)) { reject(ld, lineno, "TOO FEW FIELDS"); return; }
    if (!(w ? f[0][0] != '\0' : name_ok(f[0], e.name))) {
        reject(ld, lineno, "BAD NAME");
        return;
    }
    if (!number(f[2], &e.uid) || (!w && !number(f[3], &e.gid))) {
        reject(ld, lineno, "BAD NUMBER");
        return;
    }
    cap = t ? t->cap[w] : (w ? UFSD_ID_MAXGROUPS : UFSD_ID_MAXUSERS);
    if (ld->n >= cap) { reject(ld, lineno, "TABLE FULL"); return; }
    if (t) {
        if (w) GIDS(t)[ld->n] = e.uid;
        else   USERS(t)[ld->n] = e;
    }
    ld->n++;
    if (!w) return;

    if (nf >= 4U) members(ld, lineno, f[3]);
}

/* One file, one pass: what open() said, 0 for a file read. */
#define PASS(rc, src, tab, inf, which, ld) \
    do { \
        memset(&(ld), 0, sizeof (ld)); \
        (ld).t = (tab); (ld).info = (inf); (ld).w = (which); \
        (rc) = scan((src), (which), line_pass, &(ld)); \
    } while (0)

/* What a pass said for a file: kept for the caller, and said. */
static void
not_read(UFSD_IDINFO *info, int w, int rc)
{
    if (w) info->group_rc = rc; else info->passwd_rc = rc;
    if (rc != 0)
        wtof("UFSD177W /ETC/%s %s", s_file[w],
             rc == UFSD_RC_NOFILE ? "NOT FOUND" : "CANNOT BE READ");
}

/* Both passes, without the counts: the caller says them for a table it
** takes into use. */
static int
read_files(UFSD_IDSRC *src, UFSD_IDTAB **out, UFSD_IDINFO *info)
{
    LD           ld;
    UFSD_IDTAB   room, *t = NULL;
    unsigned     bytes = 0U;
    int          w;

    memset(info, 0, sizeof *info);
    memset(&room, 0, sizeof room);

    /* Pass 1: how many; and what a file that is not there means. */
    for (w = 0; w < 2; w++) {
        int rc;

        PASS(rc, src, NULL, info, w, ld);
        not_read(info, w, rc);
        if (rc == 0) {
            room.cap[w] = ld.n;
            if (w) room.cap[2] = ld.nm;
        }
    }

    if (room.cap[0] != 0U || room.cap[1] != 0U) {
        bytes = (unsigned)sizeof room + room.cap[0] * (unsigned)sizeof(IDENT)
                + room.cap[1] * (unsigned)sizeof(unsigned)
                + room.cap[2] * (unsigned)sizeof(IDMEM);
        t = (UFSD_IDTAB *)calloc(1U, bytes);
        if (t == NULL) {
            wtof("UFSD179E IDENTITY: NO STORAGE FOR %u BYTES", bytes);
            return UFSD_RC_NOREQ;
        }
        *t = room;

        /* Pass 2: fill.  What counted and is not kept (a file that went
        ** since) only leaves the table shorter. */
        for (w = 0; w < 2; w++) {
            int rc;

            /* A file the first pass could not read has no room here, and
            ** has been said. */
            if ((w ? info->group_rc : info->passwd_rc) != 0) continue;
            PASS(rc, src, t, info, w, ld);
            if (rc == 0) {
                t->n[w] = ld.n;
                if (w) t->n[2] = ld.nm;
            } else {
                not_read(info, w, rc);
            }
        }
        info->users   = t->n[0];
        info->groups  = t->n[1];
        info->members = t->n[2];
    }
    info->bytes = bytes;
    *out = t;
    return UFSD_RC_OK;
}

static void
counts(const UFSD_IDINFO *info)
{
    wtof("UFSD176I IDENTITY: %u USERS %u GROUPS %u MEMBERS %u BYTES",
         info->users, info->groups, info->members, info->bytes);
}

/* ============================================================
** ufsd_idn_load
** ============================================================ */
int
ufsd_idn_load(UFSD_IDSRC *src, UFSD_IDTAB **out, UFSD_IDINFO *info)
{
    int rc = read_files(src, out, info);

    if (rc == UFSD_RC_OK) counts(info);
    return rc;
}

/* ============================================================
** ufsd_idn_refresh
** ============================================================ */

/* A file that is not there is not a file that cannot be read. */
static int
unreadable(int rc)
{
    return rc != 0 && rc != UFSD_RC_NOFILE;
}

int
ufsd_idn_refresh(UFSD_IDSRC *src, UFSD_IDTAB **tab, UFSD_IDINFO *info)
{
    UFSD_IDTAB *t = NULL;
    int         rc = read_files(src, &t, info);

    if (rc != UFSD_RC_OK) return rc;
    if (unreadable(info->passwd_rc) || unreadable(info->group_rc)) {
        ufsd_idn_free(t);
        wtof("UFSD185W IDENTITY NOT REFRESHED, THE TABLE IN USE IS KEPT");
        return UFSD_RC_IO;
    }
    ufsd_idn_free(*tab);
    *tab = t;
    counts(info);
    return UFSD_RC_OK;
}

/* ============================================================
** The identity of a user id (NUL-terminated, any case, at most 8 characters)
** ============================================================ */
int
ufsd_idn_user(const UFSD_IDTAB *t, const char *name, unsigned *uid,
              unsigned *gid, unsigned *groups, unsigned maxg,
              unsigned *ngroups)
{
    char     key[UFSD_ID_NAMELEN];
    int      ui;
    unsigned i, k, n = 0U, g;

    if (t == NULL || !name_ok(name, key)) return 0;
    ui = find(t, key);
    if (ui < 0) return 0;

    *uid = USERS(t)[ui].uid;
    *gid = USERS(t)[ui].gid;
    for (i = 0U; i < t->n[2] && n < maxg; i++) {
        if (MEMBS(t)[i].user != (unsigned short)ui) continue;
        g = GIDS(t)[MEMBS(t)[i].group];
        if (g == *gid) continue;            /* the primary one is not extra */
        for (k = 0U; k < n && groups[k] != g; k++) ;
        if (k == n) groups[n++] = g;
    }
    *ngroups = n;
    return 1;
}
