/* LNKUTIL.H - small helpers of the symbolic link tests
**
** TSTUFSSL (host, over RAM volumes) and TSTUFSSY (MVS, against the server)
** make the same files, read them back and compare name fields; this is what
** they share.  Everything is a file static of a test program, not of an
** AC(1) module.  The includer has libufs.h and <string.h>.
*/

#ifndef LNKUTIL_H
#define LNKUTIL_H

/* prefix + a one-digit number: "/c3".  Sized by the caller, no printf. */
static void
numbered(char *out, size_t size, const char *prefix, int n)
{
    size_t len = strlen(prefix);

    if (len + 2U > size) len = size - 2U;
    memcpy(out, prefix, len);
    out[len]      = (char)('0' + n);
    out[len + 1U] = '\0';
}

/* Write text (at most 63 bytes) to the file at path; 1 when all of it is
** written. */
static int
put(UFS *ufs, const char *path, const char *text)
{
    char     copy[64];                  /* ufs_fwrite takes a non-const pointer */
    UINT32   n  = (UINT32)strlen(text);
    UFSFILE *fp;
    int      ok;

    if (n >= sizeof copy) return 0;
    memcpy(copy, text, n + 1U);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) return 0;
    ok = ufs_fwrite(copy, 1, n, fp) == n;
    ufs_fclose(&fp);
    return ok;
}

/* The content of the file at path, or "<none>" when it cannot be opened. */
static const char *
get(UFS *ufs, const char *path)
{
    static char buf[300];
    UFSFILE    *fp = ufs_fopen(ufs, path, "r");
    UINT32      n;

    if (!fp) return "<none>";
    n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
    buf[n] = '\0';
    ufs_fclose(&fp);
    return buf;
}

/* The name field holds exactly this name and zeros after it. */
static int
name_is(const UFSDLIST *e, const char *name)
{
    size_t n = strlen(name);
    size_t i;

    if (memcmp(e->name, name, n + 1U) != 0) return 0;
    for (i = n + 1U; i < sizeof e->name; i++)
        if (e->name[i] != '\0') return 0;
    return 1;
}

#endif /* LNKUTIL_H */
