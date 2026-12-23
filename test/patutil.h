/* PATUTIL.H - files whose content is a pattern of a seed and the offset
**
** TSTUFS64 (host, over RAM volumes) and TSTUFSMX (MVS, against the server)
** write a file on every mount and read it back as the mount's own: the seed is
** the number of the mount, so a request that went to another mount's disk shows.
** Everything is a file static of a test program, not of an AC(1) module.  The
** includer has libufs.h, <string.h> and CHECK.
*/

#ifndef PATUTIL_H
#define PATUTIL_H

static unsigned char
pat_byte(unsigned seed, unsigned off)
{
    return (unsigned char)((off * 7U + (off >> 9) * 31U + seed * 13U + 1U) & 0xFF);
}

/* Write size bytes of the pattern of seed to the file at path; 1 when all of it is written. */
static int
pat_put(UFS *ufs, const char *path, unsigned seed, unsigned size)
{
    UFSFILE      *fp = ufs_fopen(ufs, path, "w");
    unsigned char b[1000];
    unsigned      off = 0;
    int           ok = (fp != NULL);

    while (ok && off < size) {
        unsigned n = size - off;
        unsigned k;

        if (n > sizeof b) n = (unsigned)sizeof b;
        for (k = 0; k < n; k++) b[k] = pat_byte(seed, off + k);
        if (ufs_fwrite(b, 1, n, fp) != n) ok = 0;
        off += n;
    }
    if (fp) ufs_fclose(&fp);
    return ok;
}

/* The file at path is size bytes long and holds the pattern of seed, and nothing after it. */
static int
pat_verify(UFS *ufs, const char *path, unsigned seed, unsigned size)
{
    UFSFILE      *fp = ufs_fopen(ufs, path, "r");
    UFSDLIST      st;
    unsigned char b[1000];
    unsigned      off = 0;
    int           ok = (fp != NULL);

    if (ok && (ufs_stat(ufs, path, &st) != UFSD_RC_OK || st.filesize != size)) ok = 0;
    while (ok && off < size) {
        unsigned n = size - off;
        unsigned k;

        if (n > sizeof b) n = (unsigned)sizeof b;
        if (ufs_fread(b, 1, n, fp) != n) { ok = 0; break; }
        for (k = 0; k < n && ok; k++)
            if (b[k] != pat_byte(seed, off + k)) ok = 0;
        off += n;
    }
    if (ok && ufs_fread(b, 1, 1, fp) != 0) ok = 0;
    if (fp) ufs_fclose(&fp);
    return ok;
}

#endif /* PATUTIL_H */
