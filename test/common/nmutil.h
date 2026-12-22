/* NMUTIL.H - what TSTUFSNM (host) and TSTUFSNV (MVS) both do with libufs
**
** Write a file whose bytes follow from a seed, read it back and compare, ask
** about a name, read the ".." of a directory.  Both tests drive the same
** requests, one through RAM volumes on the host, one through a running server,
** so these are written once.
**
** Header only, every function static inline: a test is one translation unit.
*/

#ifndef NMUTIL_H
#define NMUTIL_H

#include <stdlib.h>
#include <string.h>
#include "libufs.h"

/* Bytes that follow from the seed alone. */
static inline void
nm_fill(unsigned char *p, unsigned len, int seed)
{
    unsigned x = (unsigned)(seed * 7919 + 1);
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}

/* Writes nbytes of the stream `seed` to path; 1 when all of it was written. */
static inline int
nm_put_file(UFS *ufs, const char *path, unsigned nbytes, int seed)
{
    UFSFILE       *fp  = ufs_fopen(ufs, path, "w");
    unsigned char *buf = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    int            ok;

    if (fp == NULL) {
        free(buf);
        return 0;
    }
    nm_fill(buf, nbytes, seed);
    ok = ufs_fwrite(buf, 1, nbytes, fp) == nbytes;
    ufs_fclose(&fp);
    free(buf);
    return ok;
}

/* Reads nbytes from an open handle and compares them with the stream. */
static inline int
nm_read_matches(UFSFILE *fp, unsigned nbytes, int seed)
{
    unsigned char *got  = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    unsigned char *want = (unsigned char *)malloc(nbytes ? nbytes : 1U);
    unsigned       n    = ufs_fread(got, 1, nbytes, fp);
    int            same;

    nm_fill(want, nbytes, seed);
    same = n == nbytes && memcmp(got, want, nbytes) == 0;
    free(got);
    free(want);
    return same;
}

static inline int
nm_file_is(UFS *ufs, const char *path, unsigned nbytes, int seed)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "r");
    int      same;

    if (fp == NULL) return 0;
    same = nm_read_matches(fp, nbytes, seed);
    ufs_fclose(&fp);
    return same;
}

static inline int
nm_exists(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK;
}

static inline unsigned
nm_ino_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? st.inode_number : 0U;
}

static inline int
nm_nlink_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? (int)st.nlink : -1;
}

/* inode number of the ".." entry of directory `dir` */
static inline unsigned
nm_dotdot_of(UFS *ufs, const char *dir)
{
    UFSDDESC *dd = ufs_diropen(ufs, dir, "*");
    UFSDLIST *e;
    unsigned  r = 0;

    if (dd == NULL) return 0;
    for (e = ufs_dirread(dd); e != NULL; e = ufs_dirread(dd)) {
        if (strcmp(e->name, "..") == 0) r = e->inode_number;
    }
    ufs_dirclose(&dd);
    return r;
}

/* Two times, eight bytes each, are the same.  The parameters are void so that
** the comparison is of bytes, not of a type with padding. */
static inline int
nm_same8(const void *a, const void *b)
{
    return memcmp(a, b, 8U) == 0;
}

/* Eight bytes that are a valid millisecond time on a big-endian and on a
** little-endian host: the second word is above 1,000,000, so an inode that
** holds them reads as format v2. */
static inline mtime64_t
nm_stamp(unsigned char tag)
{
    static const unsigned char proto[8] =
        { 0, 0, 1, 0x23, 0x9A, 0xBC, 0xDE, 0xF0 };
    unsigned char b[8];
    mtime64_t     t;

    memcpy(b, proto, sizeof b);
    b[1] = tag;
    memcpy(&t, b, sizeof t);
    return t;
}

#endif /* NMUTIL_H */
