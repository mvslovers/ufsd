/*
** UFSDIDN.H - /etc/passwd and /etc/group: the table that maps a user id to
** a uid, a gid and supplementary groups (plan-2.0 C.3, C.4)
**
** The two files live in the root filesystem and use the Unix format:
**
**   /etc/passwd   name:x:uid:gid:comment:home:shell
**   /etc/group    name:x:gid:member,member,...
**
** UFSD reads them at start and on F UFSD,REFRESH, never per request.  What
** it keeps is one allocation, sized by what the files hold (a first pass
** counts, a second fills):
**
**   24 bytes   the counts in use and the room the allocation has
**   16 bytes   a user:  name[8] (upper case, blank padded), uid, gid
**    4 bytes   a group: its gid (its name is not kept, nothing asks for it)
**    4 bytes   a membership: the index of a user and the index of a group
**
** at most 1,024 users, 256 groups and 4,094 memberships: 33,808 bytes at the
** limit.  A name is matched without regard to case, so `ibmuser` in the file
** is IBMUSER in the ACEE.  Where a line is malformed, UFSD names the file and
** the line and skips it; a file that is missing gives no entries and one
** message, and every caller it would have mapped is nobody.
**
** The module reads through a UFSD_IDSRC, a sequential byte source the caller
** supplies (the root filesystem in UFSD, memory in the host test), and has
** no other dependency, so it is portable and host-tested (TSTUFSID).
*/

#ifndef UFSDIDN_H
#define UFSDIDN_H

#include <stdlib.h>

#define UFSD_ID_MAXUSERS    1024U
#define UFSD_ID_MAXGROUPS   256U
#define UFSD_ID_MAXMEMB     4094U
#define UFSD_ID_NAMELEN     8U        /* an MVS user id                   */
#define UFSD_ID_LINEMAX     255U      /* longer lines are malformed       */

/* Which file the source is asked to open. */
#define UFSD_ID_F_PASSWD    0
#define UFSD_ID_F_GROUP     1

typedef struct ufsd_idtab   UFSD_IDTAB;
typedef struct ufsd_idsrc   UFSD_IDSRC;
typedef struct ufsd_idinfo  UFSD_IDINFO;

struct ufsd_idsrc {
    void *ctx;
    /* Open the file `which` for sequential reading from its start.  0 when
    ** open; UFSD_RC_NOFILE when there is no such file (not an error: every
    ** caller is then nobody); any other code when it cannot be read. */
    int  (*open)(void *ctx, int which);
    /* Up to `max` bytes into buf: the count, 0 at the end, < 0 on error. */
    int  (*read)(void *ctx, char *buf, unsigned max);
    void (*close)(void *ctx);
};

/* What a load found, for the message and the tests. */
struct ufsd_idinfo {
    unsigned users;         /* entries kept                               */
    unsigned groups;
    unsigned members;
    unsigned skipped;       /* malformed or surplus lines, both files     */
    unsigned bytes;         /* the allocation, 0 when there is none       */
    int      passwd_rc;     /* 0, UFSD_RC_NOFILE, or why it was not read  */
    int      group_rc;
};

/* Read both files into a new table.  Returns UFSD_RC_OK with *out the table,
** or NULL when the files hold no entry (also when they are missing: not an
** error), or UFSD_RC_NOREQ when the storage is not there; *out is left
** alone then, so the caller keeps the table it has.  A file that cannot be
** read, in either pass, counts as empty here (the server start, which has no
** older table).  Messages UFSD176I to UFSD178W say what was found. */
int  ufsd_idn_load(UFSD_IDSRC *src, UFSD_IDTAB **out, UFSD_IDINFO *info)
                                                              asm("UFSD@IDL");
#define ufsd_idn_free(t)   free(t)           /* one heap block */

/* F UFSD,REFRESH: read both files again and replace *tab, the table in use,
** by the new one.  When one of them cannot be read, *tab is kept, UFSD185W
** says so, no counts are said and the answer is UFSD_RC_IO; a file that is
** not there is no such case.  UFSD_RC_NOREQ as for ufsd_idn_load. */
int  ufsd_idn_refresh(UFSD_IDSRC *src, UFSD_IDTAB **tab, UFSD_IDINFO *info)
                                                              asm("UFSD@IDF");

/* The identity of a user id (NUL-terminated, at most 8 characters, no blank
** in it, any case).  1 when it has an entry, with its uid, gid and up
** to `maxg` supplementary gids (the groups it is a member of, not its
** primary one; *ngroups says how many); 0 when it has none or the table is
** NULL, and nothing is stored. */
int  ufsd_idn_user(const UFSD_IDTAB *t, const char *name, unsigned *uid,
                   unsigned *gid, unsigned *groups, unsigned maxg,
                   unsigned *ngroups)                          asm("UFSD@IDU");

/* The root filesystem as the source (UFSD#IDR): ufsd_idn_load and
** ufsd_idn_refresh on /etc/passwd and /etc/group of disk 0, with their
** results; no root mounted is no file.  Without storage to read through, both
** answer UFSD_RC_NOREQ and leave the table alone. */
struct ufsd_stc;
int  ufsd_idr_load(struct ufsd_stc *stc, UFSD_IDTAB **out, UFSD_IDINFO *info)
                                                              asm("UFSD@IDR");
int  ufsd_idr_refresh(struct ufsd_stc *stc, UFSD_IDTAB **tab,
                      UFSD_IDINFO *info)                      asm("UFSD@IRF");

#endif /* UFSDIDN_H */
