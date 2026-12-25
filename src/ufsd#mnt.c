/* UFSD#MNT.C - Mount point table (issue #52)
**
** The index arithmetic behind the mount crossing in do_dirread.
** Portable C: no MVS headers, no disk I/O, no EBCDIC -- see
** include/ufsdmnt.h for why, and test/mvs/tstufsmp.c for the tests
** `mbt test` runs on it natively.
*/

#include "ufsdmnt.h"
#include <string.h>

int
ufsd_mount_child(const UFSD_MOUNTPT *tab, unsigned ntab,
                 int pdisk, unsigned ino)
{
    unsigned i;

    if (!tab || ntab == 0U || ino == 0U || pdisk < 0)
        return -1;

    for (i = 0; i < ntab; i++) {
        /* pdisk is compared first: an entry with no parent carries
        ** ino 0 as well, but only the pair proves a mount point. */
        if (tab[i].pdisk == pdisk && tab[i].ino == ino)
            return (int)i;
    }

    return -1;
}

void
ufsd_mount_remove(UFSD_MOUNTPT *tab, unsigned ntab, unsigned removed)
{
    unsigned i;

    if (!tab || removed >= ntab) return;

    /* Correct the parent indices while the array is still in the old
    ** numbering -- afterwards there is no way to tell which disk an
    ** index used to name. */
    for (i = 0; i < ntab; i++) {
        if (i == removed) continue;

        if (tab[i].pdisk == (int)removed) {
            /* Parent unmounted: the mount point directory went with
            ** it (see include/ufsdmnt.h). */
            tab[i].pdisk = UFSD_MNT_NOPARENT;
            tab[i].ino   = 0U;
            tab[i].pino  = 0U;
        } else if (tab[i].pdisk > (int)removed) {
            tab[i].pdisk--;
        }
    }

    for (i = removed; i + 1U < ntab; i++)
        tab[i] = tab[i + 1U];

    tab[ntab - 1U].pdisk = UFSD_MNT_NOPARENT;
    tab[ntab - 1U].ino   = 0U;
    tab[ntab - 1U].pino  = 0U;
}

void
ufsd_mount_ddname(char *out, unsigned seq)
{
    int i;

    out[0] = 'U';
    out[1] = 'F';
    out[2] = 'D';
    for (i = 7; i >= 3; i--) {
        out[i] = (char)('0' + (int)(seq % 10U));
        seq /= 10U;
    }
    out[8] = '\0';
}

int
ufsd_mount_dsn_conflict(const char *mounted_dsn, int mounted_rw,
                        const char *dsname, int want_rw)
{
    if (!mounted_dsn || !dsname || (!mounted_rw && !want_rw))
        return 0;

    for (; *mounted_dsn != '\0'; mounted_dsn++, dsname++)
        if (*mounted_dsn != *dsname) return 0;

    /* What may follow the name and still allocate this data set. */
    while (*dsname == ' ') dsname++;
    return *dsname == '\0' || *dsname == '(';
}

/* Is the text, up to 8 bytes, a decimal number (and not empty)? */
static int
owner_is_number(const char *s)
{
    unsigned i;

    if (s[0] == '\0') return 0;
    for (i = 0; i < 8U && s[i] != '\0'; i++)
        if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

int
ufsd_owner_differs(const char *root_owner, const char *mount_owner)
{
    if (!root_owner || !mount_owner
        || root_owner[0] == '\0' || mount_owner[0] == '\0')
        return 0;

    if (owner_is_number(root_owner) != owner_is_number(mount_owner))
        return 0;

    return strncmp(root_owner, mount_owner, 8) != 0;
}
