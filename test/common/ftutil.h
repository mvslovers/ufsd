/* FTUTIL.H - what TSTUFSFV and TSTUFSFH share (#214)
**
** Files whose bytes follow from a stream id, written through an open handle,
** read back and compared with the part that is data and the part that is a
** hole; free blocks from ufs_statfs(); the blocks a file of a given size holds.
**
** Header only, every function static inline: a test is one translation unit.
*/

#ifndef FTUTIL_H
#define FTUTIL_H

#include <stdlib.h>
#include <string.h>
#include "libufs.h"

#define CHUNK 4096U

static inline unsigned
ft_free_blocks(UFS *ufs, const char *path)
{
    UFSSTATFS s;

    if (ufs_statfs(ufs, path, &s) != UFSD_RC_OK) return 0xFFFFFFFFU;
    return s.bfree;
}

/* Block i of the stream `id`: bytes that depend on both. */
static inline void
ft_fill(unsigned char *p, unsigned len, int id, unsigned idx)
{
    unsigned x = (unsigned)id * 7919U + idx * 104729U + 1U;
    unsigned k;

    for (k = 0; k < len; k++) {
        x = x * 1103515245U + 12345U;
        p[k] = (unsigned char)(x >> 16);
    }
}

/* Writes nbytes of the stream through an open handle; returns what was
** written. */
static inline unsigned
ft_put_handle(UFSFILE *fp, unsigned nbytes, int id)
{
    unsigned char *buf = (unsigned char *)malloc(CHUNK);
    unsigned       off = 0, n;

    if (!buf) return 0;
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        ft_fill(buf, n, id, off / CHUNK);
        if (ufs_fwrite(buf, 1, n, fp) != n) break;
        off += n;
    }
    free(buf);
    return off;
}

/* The file read back: the stream `id` for the first `keep` bytes, zeros up to
** `size`, nothing after.  Returns the number of differing calls; a file that
** is longer than size counts one more. */
static inline unsigned
ft_check_file(UFS *ufs, const char *path, unsigned size, unsigned keep, int id)
{
    unsigned char *buf  = (unsigned char *)malloc(CHUNK);
    unsigned char *want = (unsigned char *)malloc(CHUNK);
    UFSFILE       *fp   = ufs_fopen(ufs, path, "r");
    unsigned       off = 0, n, got, bad = 0, k;

    if (!buf || !want || !fp) {
        free(buf);
        free(want);
        if (fp) ufs_fclose(&fp);
        return 1;
    }
    while (off < size) {
        n = size - off < CHUNK ? size - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        ft_fill(want, n, id, off / CHUNK);
        for (k = 0; k < n; k++)
            if (off + k >= keep) want[k] = 0;
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    if (bad == 0 && ufs_fread(buf, 1, 1, fp) != 0) bad++;
    ufs_fclose(&fp);
    free(buf);
    free(want);
    return bad;
}

/* The first nbytes of the file read back and compared with the stream `id`;
** the file may be longer.  Returns the number of differing calls. */
static inline unsigned
ft_check_prefix(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    unsigned char *buf  = (unsigned char *)malloc(CHUNK);
    unsigned char *want = (unsigned char *)malloc(CHUNK);
    UFSFILE       *fp   = ufs_fopen(ufs, path, "r");
    unsigned       off = 0, n, got, bad = 0;

    if (!buf || !want || !fp) {
        free(buf);
        free(want);
        if (fp) ufs_fclose(&fp);
        return 1;
    }
    while (off < nbytes) {
        n = nbytes - off < CHUNK ? nbytes - off : CHUNK;
        got = ufs_fread(buf, 1, n, fp);
        ft_fill(want, n, id, off / CHUNK);
        if (got != n || memcmp(buf, want, n) != 0) {
            bad++;
            if (got != n) break;
        }
        off += n;
    }
    ufs_fclose(&fp);
    free(buf);
    free(want);
    return bad;
}

/* Blocks a file of `size` bytes holds with every block there: data blocks and
** the indirect blocks that lead to them. */
static inline unsigned
ft_blocks_for(unsigned bsize, unsigned size)
{
    unsigned n    = bsize / 4U;
    unsigned data = size / bsize + (size % bsize ? 1U : 0U);
    unsigned held = data;

    if (data > 16U) held++;
    if (data > 16U + n) {
        held++;
        held += (data - 16U - n + n - 1U) / n;
    }
    return held;
}

static inline unsigned
ft_size_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_OK ? st.filesize : 0xFFFFFFFFU;
}


#endif /* FTUTIL_H */
