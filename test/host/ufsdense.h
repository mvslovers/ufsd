/* UFSDENSE.H - the volume of a run of ufsfail.h: files written block by block,
** and the image with /w and its neighbors that every run starts from.
**
** Shared by tstufsib.c and tstufsun.c.  Include it after ufsfail.h.
*/
#ifndef UFSDENSE_H
#define UFSDENSE_H

/* ---- the volume ---------------------------------------------------------- */

static unsigned char *g_snap;           /* /w with the neighbors            */

/* The first `blocks` blocks of a new file.  Returns the open file. */
static int
make_dense(const char *path, unsigned blocks, int id)
{
    int fd = srv_open(path);

    if (fd < 0) return -1;
    for (unsigned i = 0; i < blocks; i++)
        if (!write_at(fd, i * BSZ, BSZ, id)) return -1;
    return fd;
}

static void
make_volume(void)
{
    UFS *ufs = start_work(NREC);
    int  v;
    int  big;

    CHECK(ufs != NULL, "the directory is made");
    v   = make_dense("/w/v", 1U, ID_V);
    big = make_dense("/w/big", BIGLEN / BSZ, ID_BIG);
    CHECK(v >= 0 && big >= 0, "the neighbor files are made");
    srv_close(v);
    srv_close(big);
    ufsfree(&ufs);
    unmount_vol();
    g_snap = (unsigned char *)malloc((size_t)NREC * BSZ);
    memcpy(g_snap, g_img, (size_t)NREC * BSZ);
}

#endif
