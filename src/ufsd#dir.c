/* UFSD#DIR.C - path lookup over ufsd_fs_dir_lookup */

#include "ufsd.h"
#include <string.h>

/* ============================================================
** ufsd_path_lookup
**
** Walk a path from start_ino and return the inode number of the
** final component, or 0 if the path does not exist.
**
** Parameters:
**   disk          - disk to search on
**   start_ino     - starting inode (use UFSD_ROOT_INO for absolute)
**   path          - NUL-terminated path (absolute or relative)
**   out_parent_ino- if not NULL, receives the parent dir inode
**   out_name      - if not NULL, receives the last component name
**                   (buffer must be at least UFSD_NAME_MAX_ANY+1 bytes)
**
** For absolute paths beginning with '/', start_ino is overridden
** to UFSD_ROOT_INO.  For "/", returns UFSD_ROOT_INO with
** out_parent_ino=0 and out_name="".
**
** "." and ".." components are not resolved (deferred).
** ============================================================ */
unsigned
ufsd_path_lookup(UFSD_DISK *disk, unsigned start_ino,
                 const char *path,
                 unsigned *out_parent_ino,
                 char *out_name)
{
    char         comp[UFSD_NAME_MAX_ANY + 1];
    const char  *p;
    const char  *end;
    unsigned     cur_ino;
    unsigned     par_ino;
    unsigned     found;
    int          n;

    if (!disk || !path) return 0;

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
        return cur_ino;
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
            return 0;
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
        found = ufsd_fs_dir_lookup(disk, cur_ino, comp);

        if (*p == '\0') {
            /* Last component: return whether it exists */
            return found;
        }

        /* Intermediate component: must exist to continue */
        if (found == 0) return 0;

        cur_ino = found;
    }

    /* Reached end via trailing slashes: return current dir */
    if (out_parent_ino) *out_parent_ino = 0;
    return cur_ino;
}
