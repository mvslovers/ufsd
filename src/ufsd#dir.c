/* UFSD#DIR.C - path lookup and mkdir -p over the storage layer */

#include "ufsd.h"
#include <string.h>

/* ============================================================
** ufsd_path_lookup
**
** Walk a path from start_ino.  *out_ino is the inode number of the
** final component, or 0 if the path does not exist.  Returns UFSD_RC_OK,
** or UFSD_RC_IO when a directory on the way cannot be read (#393).
**
** Parameters:
**   disk          - disk to search on
**   start_ino     - starting inode (use UFSD_ROOT_INO for absolute)
**   path          - NUL-terminated path (absolute or relative)
**   out_parent_ino- if not NULL, receives the parent dir inode
**   out_name      - if not NULL, receives the last component name
**                   (buffer must be at least UFSD_NAME_MAX_ANY+1 bytes)
**   out_ino       - receives the answer
**
** For absolute paths beginning with '/', start_ino is overridden
** to UFSD_ROOT_INO.  For "/", answers UFSD_ROOT_INO with
** out_parent_ino=0 and out_name="".
**
** "." and ".." components are not resolved (deferred).
** ============================================================ */
int
ufsd_path_lookup(UFSD_DISK *disk, unsigned start_ino,
                 const char *path,
                 unsigned *out_parent_ino,
                 char *out_name,
                 unsigned *out_ino)
{
    char         comp[UFSD_NAME_MAX_ANY + 1];
    const char  *p;
    const char  *end;
    unsigned     cur_ino;
    unsigned     par_ino;
    unsigned     found;
    int          n;
    int          rc;

    *out_ino = 0;
    if (!disk || !path) return UFSD_RC_OK;

    cur_ino = start_ino;
    par_ino = 0;

    if (out_parent_ino) *out_parent_ino = 0;
    if (out_name)       out_name[0]     = '\0';

    p = path;

    /* Absolute path: start from root */
    if (*p == '/') {
        cur_ino = UFSD_ROOT_INO;
        p++;
    }

    /* Path was just "/" or empty after root */
    if (*p == '\0') {
        if (out_parent_ino) *out_parent_ino = 0;
        if (out_name)       out_name[0]     = '\0';
        *out_ino = cur_ino;
        return UFSD_RC_OK;
    }

    for (;;) {
        /* Skip consecutive slashes */
        while (*p == '/') p++;
        if (*p == '\0') break;

        /* Extract next component */
        end = p;
        while (*end && *end != '/') end++;
        n = (int)(end - p);

        if (n == 0) break;
        if (n > (int)ufsd_fs_name_max(disk)) {
            /* Name too long: record parent and name prefix, return not-found */
            if (out_parent_ino) *out_parent_ino = cur_ino;
            if (out_name) {
                memcpy(out_name, p, ufsd_fs_name_max(disk));
                out_name[ufsd_fs_name_max(disk)] = '\0';
            }
            return UFSD_RC_OK;
        }

        memcpy(comp, p, (unsigned)n);
        comp[n] = '\0';

        par_ino = cur_ino;
        if (out_parent_ino) *out_parent_ino = par_ino;
        if (out_name) {
            memcpy(out_name, comp, (unsigned)n + 1U);
        }

        /* Advance p past this component and optional slash */
        p = end;
        if (*p == '/') p++;

        /* Lookup this component in cur_ino */
        rc = ufsd_fs_dir_lookup(disk, cur_ino, comp, &found);
        if (rc != UFSD_RC_OK) return rc;

        if (*p == '\0') {
            /* Last component: answer whether it exists */
            *out_ino = found;
            return UFSD_RC_OK;
        }

        /* Intermediate component: must exist to continue */
        if (found == 0) return UFSD_RC_OK;

        cur_ino = found;
    }

    /* Reached end via trailing slashes: the current dir */
    if (out_parent_ino) *out_parent_ino = 0;
    *out_ino = cur_ino;
    return UFSD_RC_OK;
}

/* ============================================================
** ufsd_mkdir_p
**
** Create all directories along a path on the given disk.
** Like "mkdir -p /a/b/c" — creates /a, /a/b, /a/b/c.
** Silently succeeds if directories already exist.
** Returns UFSD_RC_OK or an error code; UFSD_RC_IO when a directory cannot
** be read, and then nothing is created below it (#393).
** ============================================================ */
int
ufsd_mkdir_p(UFSD_DISK *disk, const char *path)
{
    char         comp[128];
    char         partial[128];
    char         pown[9];      /* parent dir owner, inherited */
    char         pgrp[9];      /* parent dir group, inherited */
    const char  *p;
    const char  *end;
    unsigned     cur_ino;
    unsigned     found;
    unsigned     new_ino;
    int          n;
    int          rc;
    UFSD_DINODE  dino;

    if (!path || path[0] != '/') return UFSD_RC_INVALID;

    cur_ino    = UFSD_ROOT_INO;
    partial[0] = '\0';
    p          = path + 1;  /* skip leading '/' */

    while (*p) {
        /* Skip slashes */
        while (*p == '/') p++;
        if (*p == '\0') break;

        /* Extract next component */
        end = p;
        while (*end && *end != '/') end++;
        n = (int)(end - p);
        if (n == 0) break;
        if (n > (int)UFSD_NAME_MAX) return UFSD_RC_NAMETOOLONG;

        memcpy(comp, p, (unsigned)n);
        comp[n] = '\0';
        p = end;

        /* Build partial path for diagnostics */
        strcat(partial, "/");
        strcat(partial, comp);

        /* Check if this component exists */
        rc = ufsd_fs_dir_lookup(disk, cur_ino, comp, &found);
        if (rc != UFSD_RC_OK) return rc;
        if (found != 0) {
            /* Existing directory: left exactly as it is.  An earlier
            ** version stamped UFSD/SYS1 and fresh timestamps onto any
            ** directory whose owner field was empty, which made an
            ** empty owner unrepresentable -- every startup wrote the
            ** invented value straight back (issue #52).  An empty
            ** owner is now a value in its own right: unowned. */
            cur_ino = found;
            continue;
        }

        /* Inherit owner/group from the parent directory.  A mount
        ** point is an ordinary directory on the parent filesystem;
        ** inventing an owner for it is what made `ls /u` and
        ** `ufs_stat /u/user` name different owners (issue #52).
        ** Read into dino, which the create path below overwrites. */
        if (ufsd_fs_ino_read(disk, cur_ino, &dino) != UFSD_RC_OK)
            return UFSD_RC_IO;
        memcpy(pown, dino.owner, sizeof(dino.owner));
        memcpy(pgrp, dino.group, sizeof(dino.group));

        /* Create the directory */
        if (ufsd_fs_ino_alloc(disk, cur_ino, 1, &new_ino) != UFSD_RC_OK)
            return UFSD_RC_NOINODES;

        memset(&dino, 0, sizeof(dino));
        rc = ufsd_fs_dir_make(disk, new_ino, cur_ino, &dino);
        if (rc != UFSD_RC_OK) {
            ufsd_fs_ino_free(disk, new_ino, 1);
            return rc;
        }

        dino.mode     = (unsigned short)(UFSD_IFDIR | 0755U);
        dino.nlink    = 2;
        {
            mtime64_t now;
            mtime64(&now);
            dino.ctime.v2 = now;
            dino.mtime.v2 = now;
            dino.atime.v2 = now;
        }
        memcpy(dino.owner, pown, sizeof(dino.owner));
        memcpy(dino.group, pgrp, sizeof(dino.group));

        if (ufsd_fs_ino_write(disk, new_ino, &dino) != UFSD_RC_OK) {
            (void)ufsd_fs_bmap_free_all(disk, &dino);
            ufsd_fs_ino_free(disk, new_ino, 1);
            return UFSD_RC_IO;
        }

        /* The new directory's ".." is a link to its parent: the count goes
        ** up before the name that needs it (#213, #396). */
        rc = ufsd_nam_dir_nlink(disk, cur_ino, 1);
        if (rc != UFSD_RC_OK) {
            (void)ufsd_fs_bmap_free_all(disk, &dino);
            (void)ufsd_inode_release(disk, new_ino);  /* already failing: keep rc */
            return rc;
        }

        rc = ufsd_fs_dir_add(disk, cur_ino, comp, new_ino);
        if (rc != UFSD_RC_OK) {
            (void)ufsd_nam_dir_nlink(disk, cur_ino, -1);
            (void)ufsd_fs_bmap_free_all(disk, &dino);
            (void)ufsd_inode_release(disk, new_ino);  /* already failing: keep rc */
            return rc;
        }

        if (ufsd_fs_sync(disk) != UFSD_RC_OK)
            return UFSD_RC_IO;

        cur_ino = new_ino;
    }

    return UFSD_RC_OK;
}
