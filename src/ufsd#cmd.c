/* UFSD#CMD.C - Operator MODIFY command handler
**
** AP-1a: STATS, HELP, SHUTDOWN
** AP-1b: STATS extended (CSA pool counts)
** AP-1d: SESSIONS
** AP-1e: STATS extended (open files)
** AP-1f: MOUNT, UNMOUNT, TRACE ON|OFF|DUMP
*/

#include "ufsd.h"
#include <string.h>
#include <ctype.h>
#include <mvs/apf.h>
#include <mvs/wto.h>

static void cmd_stats(UFSD_STC *ufsd);
static void cmd_help(UFSD_STC *ufsd);
static void cmd_shutdown(UFSD_STC *ufsd);
static void cmd_sessions(UFSD_STC *ufsd, const char *args);
static void cmd_mount(UFSD_STC *ufsd, const char *args);
static void cmd_unmount(UFSD_STC *ufsd, const char *args);
static void cmd_trace(UFSD_STC *ufsd, const char *args);
static void cmd_rebuild(UFSD_STC *ufsd);

int
ufsd_process_cib(UFSD_STC *ufsd, CIB *cib)
{
    char    buf[64];
    int     len;
    int     i;

    switch (cib->cibverb) {

    case CIBMODFY:
        len = (int)cib->cibdatln;
        if (len >= (int)sizeof(buf)) len = (int)sizeof(buf) - 1;
        memcpy(buf, cib->cibdata, (size_t)len);
        buf[len] = '\0';

        /* Uppercase and trim trailing spaces.
        ** MVS console input is always uppercase, so uppercasing here
        ** is a no-op for operator commands.  PATH values from the
        ** console are therefore always uppercase by convention.
        ** Case-preserving paths are supported via parmlib (UFSDPRM). */
        for (i = 0; i < len; i++) {
            buf[i] = (char)toupper((unsigned char)buf[i]);
        }
        while (len > 0 && buf[len - 1] == ' ') {
            buf[--len] = '\0';
        }

        if (strcmp(buf, "STATS") == 0) {
            cmd_stats(ufsd);
        } else if (strcmp(buf, "SESSIONS") == 0) {
            cmd_sessions(ufsd, NULL);
        } else if (strncmp(buf, "SESSIONS ", 9) == 0) {
            cmd_sessions(ufsd, buf + 9);
        } else if (strcmp(buf, "HELP") == 0) {
            cmd_help(ufsd);
        } else if (strcmp(buf, "SHUTDOWN") == 0) {
            cmd_shutdown(ufsd);
        } else if (strncmp(buf, "MOUNT ", 6) == 0) {
            cmd_mount(ufsd, buf + 6);
        } else if (strncmp(buf, "UNMOUNT ", 8) == 0) {
            cmd_unmount(ufsd, buf + 8);
        } else if (strncmp(buf, "TRACE ", 6) == 0) {
            cmd_trace(ufsd, buf + 6);
        } else if (strcmp(buf, "REBUILD") == 0) {
            cmd_rebuild(ufsd);
        } else if (strcmp(buf, "REFRESH") == 0) {
            /* REFRESH: read /etc/passwd and /etc/group of the root again
            ** (#288).  The new table is built beside the old one and
            ** replaces it only when it is complete, so no request sees half
            ** of one, and not enough storage leaves the old one in place.  A
            ** session that is open keeps its identity; the next open gets
            ** the new one. */
            UFSD_IDTAB *t = NULL;
            UFSD_IDINFO info;

            if (ufsd_idr_load(ufsd, &t, &info) == UFSD_RC_OK) {
                ufsd_idn_free(ufsd->idtab);
                ufsd->idtab = t;
                wtof("UFSD176I IDENTITY REFRESHED");
            }
        } else {
            wtof("UFSD021E UNKNOWN COMMAND: %s", buf);
            wtof("UFSD020I COMMANDS: STATS, SESSIONS, MOUNT, UNMOUNT, TRACE, REBUILD, REFRESH, HELP, SHUTDOWN");
        }
        break;

    case CIBSTOP:
        /* /P UFSD */
        cmd_shutdown(ufsd);
        break;

    default:
        break;
    }

    return 0;
}

static void
cmd_stats(UFSD_STC *ufsd)
{
    UFSD_ANCHOR *anchor;
    unsigned     i;

    anchor = ufsd->anchor;

    wtof("UFSD010I STATUS: %s",
         (ufsd->flags & UFSD_ACTIVE) ? "ACTIVE" : "INACTIVE");

    if (anchor) {
        wtof("UFSD011I CSA FREE REQS:  %u/%u",
             anchor->free_count, anchor->total_reqs);
        wtof("UFSD012I CSA FREE BUFS:  %u/%u",
             anchor->buf_count, anchor->buf_total);
        wtof("UFSD013I TRACE ENTRIES:  %u", anchor->trace_size);
        wtof("UFSD014I REQUESTS SERVED: %u", anchor->stat_requests);
        wtof("UFSD015I ERRORS:          %u", anchor->stat_errors);
        wtof("UFSD017I POSTS SAVED:     %u", anchor->stat_posts_saved);
        wtof("UFSD016I IN FLIGHT:       %u", anchor->inflight);
    }

    for (i = 0; i < ufsd->ndisks; i++) {
        UFSD_DISK  *d = ufsd->disks[i];
        UFSD_FSSTAT st;

        if (!d) continue;
        ufsd_fs_stat(d, &st);
        if (d->mount_mode == UFSD_MOUNT_RW && d->mount_owner[0])
            wtof("UFSD018I MOUNT %-12s DSN=%-20s RW(%.8s) "
                 "FREEBLK=%u/%u FREEINODE=%u/%u",
                 d->mountpath, d->dsn, d->mount_owner,
                 st.bcached, st.bfree, st.icached, st.ifree);
        else
            wtof("UFSD018I MOUNT %-12s DSN=%-20s %-2s "
                 "FREEBLK=%u/%u FREEINODE=%u/%u",
                 d->mountpath, d->dsn,
                 d->mount_mode == UFSD_MOUNT_RW ? "RW" : "RO",
                 st.bcached, st.bfree, st.icached, st.ifree);
    }
}

static void
cmd_sessions(UFSD_STC *ufsd, const char *args)
{
    if (args && strcmp(args, "PRUNE") == 0) {
        unsigned n = ufsd_sess_cleanup(ufsd->anchor);
        wtof("UFSD053I SESSIONS PRUNE: %u STALE SESSION(S) RELEASED", n);
        return;
    }
    if (args && *args) {
        wtof("UFSD021E SESSIONS: SYNTAX: SESSIONS  OR  SESSIONS PRUNE");
        return;
    }
    ufsd_sess_list(ufsd->anchor);
}

static void
cmd_help(UFSD_STC *ufsd)
{
    (void)ufsd;
    wtof("UFSD020I COMMANDS: STATS, SESSIONS, MOUNT, UNMOUNT, TRACE, REBUILD, REFRESH, HELP, SHUTDOWN");
    wtof("UFSD020I   MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]");
    wtof("UFSD020I   MOUNT LIST");
    wtof("UFSD020I   UNMOUNT PATH=/path");
    wtof("UFSD020I   TRACE ON|OFF|DUMP");
    wtof("UFSD020I   SESSIONS PRUNE  -- RELEASE STALE SESSIONS (ADDRESS SPACE OR JOB ENDED)");
    wtof("UFSD020I   REBUILD  -- NO FREE LIST TO REBUILD, EACH DISK IS REPORTED AS SKIPPED");
    wtof("UFSD020I   REFRESH  -- READ /ETC/PASSWD, /ETC/GROUP");
}

static void
cmd_shutdown(UFSD_STC *ufsd)
{
    ufsd->flags &= ~UFSD_ACTIVE;
    ufsd->flags |=  UFSD_QUIESCE;
}

/* ============================================================
** cmd_mount
**
** AP-3a: Parse MOUNT command.
**   MOUNT DSN=dsn,PATH=/path[,MODE=RW][,OWNER=user]  (DYNALLOC)
**   MOUNT LIST
** All text has been uppercased by caller.
** ============================================================ */
static void
cmd_mount(UFSD_STC *ufsd, const char *args)
{
    const char *p;
    char        mountpath[128];
    char        dsname[45];
    char        owner[9];
    unsigned    mode;
    int         pathlen;
    int         dsnlen;
    int         olen;
    unsigned    i;

    if (!args || !*args) {
        wtof("UFSD021E MOUNT: SYNTAX: MOUNT DSN=dsn,PATH=/path  OR  MOUNT LIST");
        return;
    }

    /* MOUNT LIST -- show all mounted filesystems */
    if (strcmp(args, "LIST") == 0) {
        wtof("UFSD068I %u FILESYSTEM(S) MOUNTED:", ufsd->ndisks);
        for (i = 0; i < ufsd->ndisks; i++) {
            UFSD_DISK *d = ufsd->disks[i];
            if (!d) continue;
            wtof("UFSD069I   %-12s  DSN=%-44s  %s%s%s%s",
                 d->mountpath[0] ? d->mountpath : "(none)",
                 d->dsn,
                 d->mount_mode == UFSD_MOUNT_RW ? "RW" : "RO",
                 d->mount_owner[0] ? " OWNER=" : "",
                 d->mount_owner[0] ? d->mount_owner : "",
                 d->format == (unsigned char)UFSD_FMT_2 ? " FORMAT=2" : "");
        }
        return;
    }

    /* --- DYNALLOC path: MOUNT DSN=... --- */
    p = strstr(args, "DSN=");
    if (p) {
        p += 4;
        dsnlen = 0;
        while (*p && *p != ',' && dsnlen < 44)
            dsname[dsnlen++] = *p++;
        dsname[dsnlen] = '\0';

        /* Parse PATH= */
        p = strstr(args, "PATH=");
        if (!p) { wtof("UFSD021E MOUNT: PATH= NOT FOUND"); return; }
        p += 5;
        pathlen = 0;
        while (*p && *p != ',' && pathlen < 127)
            mountpath[pathlen++] = *p++;
        mountpath[pathlen] = '\0';

        /* Parse MODE= (default RO) */
        mode = UFSD_MOUNT_RO;
        p = strstr(args, "MODE=");
        if (p) {
            p += 5;
            if (p[0] == 'R' && p[1] == 'W') mode = UFSD_MOUNT_RW;
        }

        /* Parse OWNER= (optional) */
        memset(owner, 0, sizeof(owner));
        p = strstr(args, "OWNER=");
        if (p) {
            olen = 0;
            p += 6;
            while (*p && *p != ',' && olen < 8)
                owner[olen++] = *p++;
            owner[olen] = '\0';
        }

        ufsd_disk_mount_dyn(ufsd, dsname, mountpath, mode, owner);
        return;
    }

    wtof("UFSD021E MOUNT: DSN= NOT FOUND");
}

/* ============================================================
** cmd_unmount
**
** AP-1f: Parse "UNMOUNT PATH=/path" and call ufsd_disk_umount().
** ============================================================ */
static void
cmd_unmount(UFSD_STC *ufsd, const char *args)
{
    const char *p;
    char        mountpath[128];
    int         pathlen;

    if (!args || !*args) {
        wtof("UFSD021E UNMOUNT: SYNTAX: UNMOUNT PATH=/path");
        return;
    }

    /* Allow "PATH=/x" or just "/x" */
    p = strstr(args, "PATH=");
    if (p)
        p += 5;
    else
        p = args;

    pathlen = 0;
    while (*p && pathlen < 127)
        mountpath[pathlen++] = *p++;
    mountpath[pathlen] = '\0';

    if (pathlen == 0) {
        wtof("UFSD021E UNMOUNT: PATH IS EMPTY");
        return;
    }

    ufsd_disk_umount(ufsd, mountpath);
}

/* ============================================================
** cmd_trace
**
** AP-1f: Handle "TRACE ON", "TRACE OFF", "TRACE DUMP".
** ============================================================ */
static void
cmd_trace(UFSD_STC *ufsd, const char *args)
{
    UFSD_ANCHOR     *anchor;
    unsigned char    savekey;

    anchor = ufsd->anchor;

    if (strcmp(args, "ON") == 0) {
        if (anchor) {
            if (!__super(PSWKEY0, &savekey)) {
                anchor->flags |= UFSD_ANCHOR_TRACE_ON;
                __prob(savekey, NULL);
            }
        }
        wtof("UFSD083I TRACE ENABLED");
    } else if (strcmp(args, "OFF") == 0) {
        if (anchor) {
            if (!__super(PSWKEY0, &savekey)) {
                anchor->flags &= ~UFSD_ANCHOR_TRACE_ON;
                __prob(savekey, NULL);
            }
        }
        wtof("UFSD083I TRACE DISABLED");
    } else if (strcmp(args, "DUMP") == 0) {
        ufsd_trace_dump(anchor);
    } else {
        wtof("UFSD021E TRACE: SYNTAX: TRACE ON|OFF|DUMP");
    }
}

/* ============================================================
** cmd_rebuild
**
** Format 2 has no free list to rebuild, so each read/write disk is
** skipped and says so.
** ============================================================ */
static void
cmd_rebuild(UFSD_STC *ufsd)
{
    unsigned i;

    if (ufsd->ndisks == 0) {
        wtof("UFSD071W REBUILD: NO DISKS MOUNTED");
        return;
    }

    for (i = 0; i < ufsd->ndisks; i++) {
        UFSD_DISK *d = ufsd->disks[i];
        if (!d) continue;
        if (d->flags & UFSD_DISK_RDONLY) {
            wtof("UFSD072I REBUILD: SKIPPING %.8s (READ-ONLY)", d->ddname);
            continue;
        }
        /* No free list to rebuild: the allocator keeps bitmaps, and the
        ** check of them is fsck_ffs (#272). */
        wtof("UFSD072I REBUILD: SKIPPING %.8s (FORMAT 2)", d->ddname);
    }
}

