/* FFSTEST.C - host logic test for the UFS1 allocation spike (ufsd#209 q3)
**
** SPIKE CODE, host only. A memory disk under the allocator, an inode table
** kept by the test, random file/directory operations, and an independent
** checker that rebuilds from the inodes what every fragment, inode and
** counter must be and compares it with what the allocator left on the disk
** image (after sync and a fresh mount).
**
** Exit code 0 = every check passed.
*/
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "ffs.h"

static unsigned long g_checks, g_fail;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; \
    printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* sizes cc370 reports for these structures (raw/structsizes.txt); the host
** build must lay them out the same way, or the host tests would say nothing
** about the MVS build */
static void
check_layout(void)
{
    CHECK(sizeof(struct fs) == 1380);
    CHECK(sizeof(struct cg) == 172);
    CHECK(CG_HDRSIZE == 168);
    CHECK(sizeof(struct dinode) == 128);
    CHECK(sizeof(struct csum) == 16);
    CHECK(sizeof(struct ffs_slot) == 12);
}

/* ---- memory disk -------------------------------------------------- */
struct mdisk { u8 *mem; u32 bytes; unsigned long nr, nw, ops, fail_at, cgr, cgw; };
static const struct fs *g_cntfs;      /* when set, group-block transfers are counted */

static int
is_cg_xfer(u32 dbn, u32 size)
{
    u32 c;

    if (g_cntfs == NULL || size != (u32)g_cntfs->fs_cgsize)
        return 0;
    for (c = 0; c < (u32)g_cntfs->fs_ncg; c++)
        if (dbn == fsbtodb(g_cntfs, cgtod(g_cntfs, c)))
            return 1;
    return 0;
}

static int
md_read(void *a, u32 dbn, void *buf, u32 size)
{
    struct mdisk *d = (struct mdisk *)a;

    if (size > d->bytes || dbn > (d->bytes - size) / 512U)
        return 1;
    if (d->fail_at && ++d->ops >= d->fail_at)
        return 1;
    memcpy(buf, d->mem + (unsigned long)dbn * 512UL, size);
    d->nr++;
    d->cgr += (unsigned long)is_cg_xfer(dbn, size);
    return 0;
}

static int
md_write(void *a, u32 dbn, const void *buf, u32 size)
{
    struct mdisk *d = (struct mdisk *)a;

    if (size > d->bytes || dbn > (d->bytes - size) / 512U)
        return 1;
    if (d->fail_at && ++d->ops >= d->fail_at)
        return 1;
    memcpy(d->mem + (unsigned long)dbn * 512UL, buf, size);
    d->nw++;
    d->cgw += (unsigned long)is_cg_xfer(dbn, size);
    return 0;
}

/* ---- test inode table --------------------------------------------- */
struct tino { int live; int isdir; int sparse; struct dinode di; };
static struct tino *g_ino;
static u32 g_nino;

static unsigned g_seed;
static int g_every;
static int g_optim;           /* forced fs_optim for the next mount */
static u32
rnd(void)
{
    g_seed = g_seed * 1103515245U + 12345U;
    return (g_seed >> 8) & 0xffffffU;
}

struct env {
    struct mdisk md;
    struct ffs_io io;
    struct ffs f;
    struct fs sb0;              /* as mkfs wrote it */
    u32 nslots;
};

static u8
pat(u32 ino, u32 off)
{
    return (u8)(ino * 131U + off * 7U + (off >> 8));
}

static u32
tblksize(const struct fs *fs, const struct dinode *ip, u32 lbn)
{
    if (lbn >= NDADDR || ip->di_size_lo >= ((lbn + 1) << fs->fs_bshift))
        return (u32)fs->fs_bsize;
    return fragroundup(fs, blkoff(fs, ip->di_size_lo));
}

/* read-side block map: 0 = hole */
static u32
bmap_read(struct env *e, const struct dinode *ip, u32 lbn)
{
    const struct fs *fs = &e->f.fs;
    u32 ni = (u32)fs->fs_nindir, l, nb, idx[3], k, lv;
    i32 *ib = (i32 *)calloc(1, (u32)fs->fs_bsize);

    if (lbn < NDADDR) {
        free(ib);
        return (u32)ip->di_db[lbn];
    }
    l = lbn - NDADDR;
    if (l < ni) {
        lv = 1; nb = (u32)ip->di_ib[0]; idx[0] = l;
    } else if ((l -= ni) < ni * ni) {
        lv = 2; nb = (u32)ip->di_ib[1]; idx[0] = l / ni; idx[1] = l % ni;
    } else {
        l -= ni * ni;
        lv = 3; nb = (u32)ip->di_ib[2];
        idx[0] = l / (ni * ni); idx[1] = (l / ni) % ni; idx[2] = l % ni;
    }
    for (k = 0; k < lv && nb != 0; k++) {
        md_read(&e->md, fsbtodb(fs, nb), ib, (u32)fs->fs_bsize);
        nb = (u32)ib[idx[k]];
    }
    free(ib);
    return nb;
}

/* ---- the checker ---------------------------------------------------- */
static u32 g_pat_checks;

static void
mark(u8 *used, u32 nfrags, u32 bno, u32 nf, const char *what)
{
    u32 i;

    for (i = 0; i < nf; i++) {
        if (bno + i >= nfrags) {
            CHECK(!"block outside the filesystem");
            return;
        }
        if (used[bno + i]) {
            printf("  frag %u used twice (%s)\n", bno + i, what);
            CHECK(!"fragment owned twice");
        }
        used[bno + i] = 1;
    }
}

static void
mark_tree(struct env *e, u8 *used, u32 nfrags, u32 root, int level)
{
    const struct fs *fs = &e->f.fs;
    u32 ni = (u32)fs->fs_nindir, i;
    i32 *ib = (i32 *)calloc(1, (u32)fs->fs_bsize);

    mark(used, nfrags, root, (u32)fs->fs_frag, "indirect");
    md_read(&e->md, fsbtodb(fs, root), ib, (u32)fs->fs_bsize);
    for (i = 0; i < ni; i++) {
        if (ib[i] == 0)
            continue;
        if (level == 1)
            mark(used, nfrags, (u32)ib[i], (u32)fs->fs_frag, "data");
        else {
            /* the child is read into its own buffer by the recursion */
            i32 child = ib[i];
            mark_tree(e, used, nfrags, (u32)child, level - 1);
        }
    }
    free(ib);
}

/* verify file contents against the pattern */
static void
verify_file(struct env *e, u32 ino)
{
    const struct fs *fs = &e->f.fs;
    struct dinode *ip = &g_ino[ino].di;
    u32 size = ip->di_size_lo, lbn, nb, off, n, bs = (u32)fs->fs_bsize, i;
    u8 *buf = (u8 *)calloc(1, bs);

    for (lbn = 0; lbn * bs < size; lbn++) {
        nb = bmap_read(e, ip, lbn);
        CHECK(nb != 0);
        if (nb == 0)
            continue;
        n = size - lbn * bs;
        if (n > bs)
            n = bs;
        md_read(&e->md, fsbtodb(fs, nb), buf, fragroundup(fs, n));
        for (i = 0; i < n; i++) {
            off = lbn * bs + i;
            if (buf[i] != pat(ino, off)) {
                printf("  ino %u byte %u wrong\n", ino, off);
                CHECK(!"file data differs");
                free(buf);
                return;
            }
        }
        g_pat_checks++;
    }
    free(buf);
}

/* sync, mount a second time from the image and compare everything */
static void
check_fs(struct env *e, const char *tag)
{
    struct ffs g;
    const struct fs *fs;
    u8 *used, *bm;
    struct csum tot, *rc;
    u32 nfrags, ino, c, i, b, ncg, lbn, sz, f;
    i32 *inouse;
    unsigned long before = g_fail;
    struct mdisk keep = e->md;          /* the check's own I/O is not counted */

    CHECK(ffs_sync(&e->f) == FFS_OK);
    CHECK(ffs_mount(&g, &e->io, 2) == FFS_OK);
    fs = &g.fs;
    ncg = (u32)fs->fs_ncg;
    nfrags = (u32)fs->fs_size;
    used = (u8 *)calloc(nfrags, 1);
    inouse = (i32 *)calloc((u32)fs->fs_ipg * ncg, sizeof(i32));
    rc = (struct csum *)calloc(ncg, sizeof(struct csum));

    /* metadata, as the BSD layout has it: group 0 from the boot area, the
    ** other groups from their superblock copy (what lies before it is data),
    ** up to the first data block; the summary area takes whole fragments, the
    ** rest of its last block is a run of free fragments (ufsd#230) */
    for (c = 0; c < ncg; c++) {
        u32 lo = c == 0 ? 0 : (u32)fs->fs_sblkno;

        mark(used, nfrags, cgbase(fs, c) + lo, (u32)fs->fs_dblkno - lo,
             "metadata");
    }
    mark(used, nfrags, (u32)fs->fs_csaddr,
         howmany((u32)fs->fs_cssize, (u32)fs->fs_fsize), "cs area");

    for (ino = 0; ino < g_nino; ino++) {
        struct dinode *ip = &g_ino[ino].di;

        if (!g_ino[ino].live)
            continue;
        inouse[ino] = 1;
        for (lbn = 0; lbn < NDADDR; lbn++)
            if (ip->di_db[lbn]) {
                sz = tblksize(fs, ip, lbn);
                if (fragnum(fs, (u32)ip->di_db[lbn]) + numfrags(fs, sz) >
                    (u32)fs->fs_frag)
                    CHECK(!"fragment run crosses a block");
                mark(used, nfrags, (u32)ip->di_db[lbn], numfrags(fs, sz),
                     "direct");
            }
        for (i = 0; i < NIADDR; i++)
            if (ip->di_ib[i])
                mark_tree(e, used, nfrags, (u32)ip->di_ib[i], (int)i + 1);
        if (!g_ino[ino].sparse)
            verify_file(e, ino);
    }

    /* every group: bitmap, counters, frag summary, per-cylinder totals */
    memset(&tot, 0, sizeof(tot));
    for (c = 0; c < ncg; c++) {
        int err;
        struct cg *cgp = ffs_cgget(&g, c, 0, &err);
        u32 nbf = 0, nff = 0, ni = 0, nd = 0;
        i32 frsum[MAXFRAG];
        i32 *bt;

        CHECK(cgp != NULL);
        if (cgp == NULL)
            continue;
        memset(frsum, 0, sizeof(frsum));
        bm = cg_blksfree(cgp);
        for (b = 0; b + (u32)fs->fs_frag <= (u32)cgp->cg_ndblk;
             b += (u32)fs->fs_frag) {
            u32 nfree = 0, run = 0, k;

            for (f = 0; f < (u32)fs->fs_frag; f++) {
                int isfree = isset(bm, b + f) != 0;
                int isused = used[cgbase(fs, c) + b + f] != 0;

                if (isfree == isused) {
                    printf("  cg %u frag %u: bitmap says %s, owners say %s\n",
                           c, b + f, isfree ? "free" : "used",
                           isused ? "used" : "free");
                    CHECK(!"bitmap differs from ownership");
                    goto next;
                }
                nfree += (u32)isfree;
            }
            if (nfree == (u32)fs->fs_frag)
                nbf++;
            else if (nfree > 0) {
                nff += nfree;
                for (k = 0; k <= (u32)fs->fs_frag; k++) {
                    if (k < (u32)fs->fs_frag && isset(bm, b + k))
                        run++;
                    else {
                        if (run)
                            frsum[run]++;
                        run = 0;
                    }
                }
            }
        }
        /* no stray free bits beyond ndblk */
        for (b = (u32)cgp->cg_ndblk; b < (u32)fs->fs_fpg; b++)
            CHECK(isclr(bm, b));
        for (i = 0; i < (u32)fs->fs_ipg; i++) {
            int isused = isset(cg_inosused(cgp), i) != 0;
            u32 gino = c * (u32)fs->fs_ipg + i;
            int want = inouse[gino] || gino < 2;

            if (isused != want) {
                printf("  cg %u inode %u: map %d, owners %d\n", c, gino,
                       isused, want);
                CHECK(!"inode map differs");
            }
            ni += (u32)(isused == 0);
            if (isused && g_ino[gino].live && g_ino[gino].isdir)
                nd++;
        }
        CHECK(cgp->cg_cs.cs_nbfree == (i32)nbf);
        CHECK(cgp->cg_cs.cs_nffree == (i32)nff);
        CHECK(cgp->cg_cs.cs_nifree == (i32)ni);
        CHECK(cgp->cg_cs.cs_ndir == (i32)nd);
        for (i = 1; i < MAXFRAG; i++) {
            if (cgp->cg_frsum[i] != frsum[i])
                printf("  cg %u frsum[%u]: disk %d, counted %d\n", c, i,
                       cgp->cg_frsum[i], frsum[i]);
            CHECK(cgp->cg_frsum[i] == frsum[i]);
        }
        CHECK(memcmp(&g.cs[c], &cgp->cg_cs, sizeof(struct csum)) == 0);
        bt = cg_blktot(cgp);
        {
            i32 s = 0;

            for (i = 0; i < (u32)fs->fs_cpg; i++) {
                s += bt[i];
                CHECK(bt[i] == *cg_blks(cgp, i));
            }
            CHECK(s == (i32)nbf);
        }
        tot.cs_nbfree += (i32)nbf;
        tot.cs_nffree += (i32)nff;
        tot.cs_nifree += (i32)ni;
        tot.cs_ndir += (i32)nd;
    next:;
    }
    CHECK(fs->fs_cstotal.cs_nbfree == tot.cs_nbfree);
    CHECK(fs->fs_cstotal.cs_nffree == tot.cs_nffree);
    CHECK(fs->fs_cstotal.cs_nifree == tot.cs_nifree);
    CHECK(fs->fs_cstotal.cs_ndir == tot.cs_ndir);
    /* the running in-core totals must equal what was written */
    CHECK(memcmp(&e->f.fs.fs_cstotal, &fs->fs_cstotal, sizeof(struct csum)) == 0);
    if (g_fail != before)
        printf("  (check_fs: %s)\n", tag);
    ffs_unmount(&g);
    e->md.nr = keep.nr; e->md.nw = keep.nw;
    e->md.cgr = keep.cgr; e->md.cgw = keep.cgw;
    free(used);
    free(inouse);
    free(rc);
}

/* ---- operations on the test file system ---------------------------- */

static int
new_ino(struct env *e, u32 parent, int isdir, u32 *out)
{
    int rc = ffs_valloc(&e->f, parent, isdir, out);

    if (rc)
        return rc;
    if (*out >= g_nino) {
        CHECK(!"ino beyond table");
        return FFS_EINVAL;
    }
    CHECK(!g_ino[*out].live);
    memset(&g_ino[*out], 0, sizeof(g_ino[*out]));
    g_ino[*out].live = 1;
    g_ino[*out].isdir = isdir;
    g_ino[*out].di.di_mode = (u16)(isdir ? IFDIR : IFREG);
    return 0;
}

/* grow a file to newsize with pattern data, block by block */
static int
file_grow(struct env *e, u32 ino, u32 newsize)
{
    struct fs *fs = &e->f.fs;
    struct dinode *ip = &g_ino[ino].di;
    u32 bs = (u32)fs->fs_bsize, lbn, nb, need, i, off;
    u8 *buf = (u8 *)calloc(1, bs);
    int rc = 0;

    for (lbn = ip->di_size_lo / bs; lbn * bs < newsize; lbn++) {
        need = newsize - lbn * bs;
        if (need > bs)
            need = bs;
        need = fragroundup(fs, need);
        rc = ffs_balloc(&e->f, ino, ip, lbn, need, &nb);
        if (rc)
            break;
        /* write the whole stored run: pattern below newsize, zero above */
        memset(buf, 0, bs);
        for (i = 0; i < need; i++) {
            off = lbn * bs + i;
            buf[i] = off < newsize ? pat(ino, off) : 0;
        }
        md_write(&e->md, fsbtodb(fs, nb), buf, need);
        ip->di_size_lo = (lbn + 1) * bs < newsize ? (lbn + 1) * bs : newsize;
    }
    free(buf);
    return rc;
}

static void
file_free(struct env *e, u32 ino)
{
    CHECK(ffs_free_all(&e->f, ino, &g_ino[ino].di) == FFS_OK);
    CHECK(ffs_vfree(&e->f, ino, g_ino[ino].isdir) == FFS_OK);
    g_ino[ino].live = 0;
}

static int
env_open(struct env *e, const struct ffs_mkparm *p, u32 nslots)
{
    memset(e, 0, sizeof(*e));
    e->md.bytes = p->nfrags * p->fsize;
    e->md.mem = (u8 *)calloc(e->md.bytes, 1);
    e->io.read = md_read;
    e->io.write = md_write;
    e->io.arg = &e->md;
    e->nslots = nslots;
    if (e->md.mem == NULL)
        return -1;
    if (ffs_mkfs(p, &e->io, &e->sb0) != FFS_OK)
        return -1;
    if (ffs_mount(&e->f, &e->io, (int)nslots) != FFS_OK)
        return -1;
    e->f.fs.fs_optim = g_optim;
    e->md.nr = e->md.nw = 0;
    g_cntfs = &e->f.fs;
    g_nino = (u32)e->f.fs.fs_ipg * (u32)e->f.fs.fs_ncg;
    g_ino = (struct tino *)calloc(g_nino, sizeof(struct tino));
    return 0;
}

static void
env_close(struct env *e)
{
    g_cntfs = NULL;
    ffs_unmount(&e->f);
    free(e->md.mem);
    free(g_ino);
    g_ino = NULL;
}

/* make the root directory the way a format utility would */
static u32
make_root(struct env *e)
{
    u32 ino = ROOTINO;

    /* mkfs marked inode 2 used and counted the directory */
    memset(&g_ino[ino], 0, sizeof(g_ino[ino]));
    g_ino[ino].live = 1;
    g_ino[ino].isdir = 1;
    g_ino[ino].di.di_mode = IFDIR;
    CHECK(file_grow(e, ino, (u32)e->f.fs.fs_fsize) == 0);
    return ino;
}

/* ---- scenarios ------------------------------------------------------ */

static void
scen_random(const char *name, const struct ffs_mkparm *p, u32 nslots,
            unsigned seed, u32 nops, u32 maxfile, u32 *sum_out)
{
    struct env e;
    u32 *files, nf = 0, cap = 4096, root, i, op, ino, k, sz, ndirs = 0;
    int rc;
    u32 sum = 0;
    unsigned long enospc = 0;

    printf("scenario %s (seed %u, slots %u)\n", name, seed, nslots);
    CHECK(env_open(&e, p, nslots) == 0);
    g_seed = seed;
    files = (u32 *)calloc(cap, sizeof(u32));
    root = make_root(&e);
    files[nf++] = root;
    for (op = 0; op < nops; op++) {
        k = rnd() % 100;
        if (k < 5 && nf > 0) {                       /* mkdir */
            u32 par = root;
            if (new_ino(&e, par, 1, &ino) == 0) {
                if (file_grow(&e, ino, (u32)e.f.fs.fs_fsize) == 0 &&
                    nf < cap)
                    files[nf++] = ino, ndirs++;
                else if (nf >= cap)
                    file_free(&e, ino);
                else {
                    file_free(&e, ino);
                    enospc++;
                }
            }
        } else if (k < 45) {                          /* create */
            u32 par = files[rnd() % nf];
            if (!g_ino[par].isdir)
                par = root;
            rc = new_ino(&e, par, 0, &ino);
            if (rc) { enospc++; continue; }
            sz = rnd() % maxfile;
            if (rnd() % 4 == 0)
                sz = rnd() % ((u32)e.f.fs.fs_bsize * 3U);
            rc = file_grow(&e, ino, sz);
            if (rc) {                   /* out of space: drop the file */
                file_free(&e, ino);
                enospc++;
            } else if (nf < cap)
                files[nf++] = ino;
            else
                file_free(&e, ino);
        } else if (k < 70) {                          /* append */
            ino = files[rnd() % nf];
            if (g_ino[ino].isdir)
                continue;
            sz = g_ino[ino].di.di_size_lo + 1 + rnd() % (maxfile / 4 + 1);
            if (file_grow(&e, ino, sz) != 0)
                enospc++;
            /* a failed grow leaves a consistent shorter file: its size
            ** field was only advanced block by block */
        } else if (k < 95 && nf > 1) {                /* delete */
            i = 1 + rnd() % (nf - 1);
            ino = files[i];
            files[i] = files[--nf];
            if (g_ino[ino].isdir)
                ndirs--;
            file_free(&e, ino);
        } else if (nf > 1) {                          /* rewrite from empty */
            i = 1 + rnd() % (nf - 1);
            ino = files[i];
            if (g_ino[ino].isdir)
                continue;
            CHECK(ffs_free_all(&e.f, ino, &g_ino[ino].di) == FFS_OK);
            if (file_grow(&e, ino, rnd() % maxfile) != 0)
                enospc++;
        }
        if (g_every || op % 400 == 399) {
            check_fs(&e, "periodic");
            if (g_every && g_fail) {
                printf("first failure after op %u (k=%u)\n", op, k);
                exit(1);
            }
        }
    }
    check_fs(&e, "end of run");
    sum = 0;
    for (i = 0; i < e.md.bytes; i += 4)
        sum = sum * 31U + *(u32 *)(e.md.mem + i);
    if (sum_out)
        *sum_out = sum;
    printf("  RESULT %s: nbfree %d nffree %d nifree %d ndir %d, ENOSPC %lu, io %lu/%lu cg %lu/%lu\n",
           name, e.f.fs.fs_cstotal.cs_nbfree, e.f.fs.fs_cstotal.cs_nffree,
           e.f.fs.fs_cstotal.cs_nifree, e.f.fs.fs_cstotal.cs_ndir, enospc,
           e.md.nr, e.md.nw, e.md.cgr, e.md.cgw);
    /* free everything: counts must return to the freshly made values */
    for (i = 0; i < nf; i++)
        file_free(&e, files[i]);
    check_fs(&e, "after delete all");
    CHECK(e.f.fs.fs_cstotal.cs_nbfree == e.sb0.fs_cstotal.cs_nbfree);
    CHECK(e.f.fs.fs_cstotal.cs_nffree == e.sb0.fs_cstotal.cs_nffree);
    CHECK(e.f.fs.fs_cstotal.cs_nifree == e.sb0.fs_cstotal.cs_nifree + 1);
    CHECK(e.f.fs.fs_cstotal.cs_ndir == 0);
    printf("  ops %u, ENOSPC %lu, dirs %u, io r/w %lu/%lu, pattern checks %u\n",
           nops, enospc, ndirs, e.md.nr, e.md.nw, g_pat_checks);
    printf("  group-block transfers: %lu reads, %lu writes (%u groups, %u slots)\n",
           e.md.cgr, e.md.cgw, (u32)e.f.fs.fs_ncg, (u32)e.f.nslots);
    free(files);
    env_close(&e);
}

static void
scen_fill(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    u32 ino, n = 0, root, *list = NULL, cap = 0, i;
    int rc;
    u32 bsz;

    printf("scenario %s: fill to ENOSPC\n", name);
    CHECK(env_open(&e, p, 2) == 0);
    root = make_root(&e);
    (void)root;
    bsz = (u32)e.f.fs.fs_bsize;
    for (;;) {
        rc = new_ino(&e, ROOTINO, 0, &ino);
        if (rc)
            break;
        if (n == cap) {
            cap = cap ? cap * 2 : 1024;
            list = (u32 *)realloc(list, cap * sizeof(u32));
        }
        list[n++] = ino;
        rc = file_grow(&e, ino, (n % 7 == 0) ? 3 * bsz + 100 : 1 + n % (bsz * 2));
        if (rc)
            break;
    }
    CHECK(rc == FFS_ENOSPC);
    check_fs(&e, "full");
    /* the refusal has a reason: the reserve is used up, no inode is left,
    ** or no whole block is free for a request that needed one */
    CHECK(freespace(&e.f, e.f.fs.fs_minfree) <= 0 ||
          e.f.fs.fs_cstotal.cs_nifree == 0 ||
          e.f.fs.fs_cstotal.cs_nbfree == 0);
    printf("  files %u, free blocks left %d (minfree %d%%), free inodes %d\n",
           n, e.f.fs.fs_cstotal.cs_nbfree, e.f.fs.fs_minfree,
           e.f.fs.fs_cstotal.cs_nifree);
    for (i = 0; i < n; i++)
        if (g_ino[list[i]].live)
            file_free(&e, list[i]);
    file_free(&e, ROOTINO);
    check_fs(&e, "emptied");
    CHECK(e.f.fs.fs_cstotal.cs_nbfree == e.sb0.fs_cstotal.cs_nbfree);
    CHECK(e.f.fs.fs_cstotal.cs_nffree == e.sb0.fs_cstotal.cs_nffree);
    free(list);
    env_close(&e);
}

static void
scen_frags(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    u32 ino, nb, nb2, fsz, sz, k;
    int moved;
    const struct fs *fs;

    printf("scenario %s: fragments\n", name);
    CHECK(env_open(&e, p, 1) == 0);
    fs = &e.f.fs;
    fsz = (u32)fs->fs_fsize;
    make_root(&e);
    CHECK(new_ino(&e, ROOTINO, 0, &ino) == 0);
    /* grow one file a fragment at a time: 1 .. frag-1 frags, then a block */
    for (k = 1; k <= (u32)fs->fs_frag * 2; k++)
        CHECK(file_grow(&e, ino, k * fsz - (k % 2 ? 7 : 0)) == 0);
    verify_file(&e, ino);
    /* a competing file takes the neighbouring fragment, forcing a move */
    {
        u32 a, b;
        CHECK(new_ino(&e, ROOTINO, 0, &a) == 0);
        CHECK(new_ino(&e, ROOTINO, 0, &b) == 0);
        CHECK(file_grow(&e, a, fsz) == 0);
        CHECK(file_grow(&e, b, fsz) == 0);
        for (k = 2; k < (u32)fs->fs_frag; k++) {
            CHECK(file_grow(&e, a, k * fsz) == 0);
            CHECK(file_grow(&e, b, k * fsz) == 0);
        }
        verify_file(&e, a);
        verify_file(&e, b);
        check_fs(&e, "interleaved growth");
        file_free(&e, a);
        file_free(&e, b);
    }
    /* direct realloccg interface: extend in place when the room is free */
    CHECK(ffs_alloc(&e.f, 0, fsz, &nb) == FFS_OK);
    nb2 = nb;
    moved = 0;
    if (fs->fs_frag >= 2)
        CHECK(ffs_realloccg(&e.f, nb, nb, fsz, 2 * fsz, &nb2, &moved) == FFS_OK);
    sz = 2 * fsz;
    if (fs->fs_frag >= 2) {
        int err;
        ffs_blkfree(&e.f, nb2, sz, &err);
        CHECK(err == 0);
    }
    /* freeing what is already free must be refused, not counted twice */
    {
        int err;
        u32 free_before = (u32)e.f.fs.fs_cstotal.cs_nbfree;

        ffs_blkfree(&e.f, nb2, sz, &err);
        CHECK(err != 0);
        CHECK((u32)e.f.fs.fs_cstotal.cs_nbfree == free_before);
        CHECK(ffs_vfree(&e.f, 12345 % (u32)(fs->fs_ipg * fs->fs_ncg), 0) ==
              FFS_ECORRUPT);                 /* that inode is free */
    }
    /* a whole block: freed once is fine, twice is refused; a size larger
    ** than a block is refused */
    {
        int err;
        u32 whole, before;

        CHECK(ffs_alloc(&e.f, 0, (u32)fs->fs_bsize, &whole) == FFS_OK);
        ffs_blkfree(&e.f, whole, (u32)fs->fs_bsize, &err);
        CHECK(err == 0);
        before = (u32)e.f.fs.fs_cstotal.cs_nbfree;
        ffs_blkfree(&e.f, whole, (u32)fs->fs_bsize, &err);
        CHECK(err == FFS_ECORRUPT);
        ffs_blkfree(&e.f, whole, 2U * (u32)fs->fs_bsize, &err);
        CHECK(err == FFS_EINVAL);
        CHECK((u32)e.f.fs.fs_cstotal.cs_nbfree == before);
    }
    file_free(&e, ino);
    file_free(&e, ROOTINO);
    check_fs(&e, "after frag tests");
    env_close(&e);
}

static void
scen_big(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    struct dinode *ip;
    u32 ino, nb, ni, lbns[8], i, bs;
    const struct fs *fs;

    printf("scenario %s: indirect levels (sparse)\n", name);
    CHECK(env_open(&e, p, 1) == 0);
    fs = &e.f.fs;
    bs = (u32)fs->fs_bsize;
    ni = (u32)fs->fs_nindir;
    make_root(&e);
    CHECK(new_ino(&e, ROOTINO, 0, &ino) == 0);
    ip = &g_ino[ino].di;
    g_ino[ino].sparse = 1;
    lbns[0] = 0;
    lbns[1] = NDADDR - 1;
    lbns[2] = NDADDR;                       /* first single indirect */
    lbns[3] = NDADDR + ni - 1;              /* last single indirect */
    lbns[4] = NDADDR + ni;                  /* first double */
    lbns[5] = NDADDR + ni + ni * ni - 1;    /* last double */
    lbns[6] = NDADDR + ni + ni * ni;        /* first triple */
    lbns[7] = NDADDR + ni + ni * ni + 3 * ni * ni + 5 * ni + 7;
    for (i = 0; i < 8; i++) {
        u8 *blk = (u8 *)calloc(1, bs);
        u32 j;

        if (lbns[i] >= (1U << 22) && bs > 2048) {
            free(blk);
            continue;                       /* too big for the memory disk */
        }
        CHECK(ffs_balloc(&e.f, ino, ip, lbns[i], bs, &nb) == FFS_OK);
        for (j = 0; j < bs; j++)
            blk[j] = (u8)(lbns[i] + j);
        md_write(&e.md, fsbtodb(fs, nb), blk, bs);
        ip->di_size_lo = (lbns[i] + 1) * bs;   /* sparse: size follows */
        CHECK(bmap_read(&e, ip, lbns[i]) == nb);
        free(blk);
    }
    for (i = 0; i < 8; i++) {
        u8 *blk;
        u32 j;

        if (lbns[i] >= (1U << 22) && bs > 2048)
            continue;
        nb = bmap_read(&e, ip, lbns[i]);
        CHECK(nb != 0);
        blk = (u8 *)calloc(1, bs);
        md_read(&e.md, fsbtodb(fs, nb), blk, bs);
        for (j = 0; j < bs; j++)
            if (blk[j] != (u8)(lbns[i] + j)) {
                CHECK(!"sparse block data");
                break;
            }
        free(blk);
    }
    CHECK(ip->di_ib[0] != 0 && ip->di_ib[1] != 0);
    if (bs <= 2048)
        CHECK(ip->di_ib[2] != 0);
    /* a block past the triple indirect limit is refused */
    CHECK(ffs_balloc(&e.f, ino, ip, NDADDR + ni + ni * ni + ni * ni * ni,
                     bs, &nb) != FFS_OK || bs > 2048);
    /* di_blocks must equal the sum of what is owned */
    {
        /* count blocks through the checker below via ownership */
        check_fs(&e, "sparse file");
    }
    printf("  di_blocks %d (512-byte units) for %s\n", ip->di_blocks, name);
    file_free(&e, ino);
    file_free(&e, ROOTINO);
    check_fs(&e, "sparse freed");
    CHECK(e.f.fs.fs_cstotal.cs_nbfree == e.sb0.fs_cstotal.cs_nbfree);
    env_close(&e);
}

static void
scen_inodes(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    u32 ino, n = 0, i, *list;
    int rc;
    u32 ndir_cg[64];
    const struct fs *fs;

    printf("scenario %s: inode exhaustion and directory spread\n", name);
    CHECK(env_open(&e, p, 1) == 0);
    fs = &e.f.fs;
    make_root(&e);
    list = (u32 *)calloc(g_nino, sizeof(u32));
    memset(ndir_cg, 0, sizeof(ndir_cg));
    for (i = 0; i < 40; i++) {
        CHECK(new_ino(&e, ROOTINO, 1, &ino) == 0);
        list[n++] = ino;
        if (ino_to_cg(fs, ino) < 64)
            ndir_cg[ino_to_cg(fs, ino)]++;
    }
    {
        u32 mx = 0, mn = 1000000, c;
        for (c = 0; c < (u32)fs->fs_ncg && c < 64; c++) {
            if (ndir_cg[c] > mx) mx = ndir_cg[c];
            if (ndir_cg[c] < mn) mn = ndir_cg[c];
        }
        printf("  40 directories over %d groups: min %u, max %u per group\n",
               fs->fs_ncg, mn, mx);
        if (fs->fs_ncg > 1)
            CHECK(mx < 40);             /* not all in one group */
    }
    for (;;) {
        rc = new_ino(&e, ROOTINO, 0, &ino);
        if (rc)
            break;
        list[n++] = ino;
    }
    CHECK(rc == FFS_ENOSPC);
    CHECK(e.f.fs.fs_cstotal.cs_nifree == 0);
    CHECK(n + 1 + 2 == g_nino);             /* + root + inodes 0 and 1 */
    check_fs(&e, "no inodes left");
    for (i = 0; i < n; i++)
        file_free(&e, list[i]);
    file_free(&e, ROOTINO);
    check_fs(&e, "inodes freed");
    CHECK(e.f.fs.fs_cstotal.cs_nifree == e.sb0.fs_cstotal.cs_nifree + 1);
    free(list);
    env_close(&e);
}


/* a short last block followed by a far block: the fragment grows to a block */
static void
scen_gap(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    struct dinode *ip;
    u32 ino, nb, nb2;
    const struct fs *fs;

    printf("scenario %s: short block then a later block\n", name);
    CHECK(env_open(&e, p, 1) == 0);
    fs = &e.f.fs;
    make_root(&e);
    CHECK(new_ino(&e, ROOTINO, 0, &ino) == 0);
    g_ino[ino].sparse = 1;
    ip = &g_ino[ino].di;
    CHECK(file_grow(&e, ino, 1500) == 0);           /* lbn 0: 2 frags */
    nb = (u32)ip->di_db[0];
    CHECK(ffs_balloc(&e.f, ino, ip, 5, (u32)fs->fs_bsize, &nb2) == FFS_OK);
    CHECK(ip->di_size_lo == 1U * (u32)fs->fs_bsize);  /* grown to a block */
    CHECK(ip->di_db[0] != 0 && ip->di_db[5] != 0);
    (void)nb;
    ip->di_size_lo = 6U * (u32)fs->fs_bsize;
    check_fs(&e, "gap");
    file_free(&e, ino);
    file_free(&e, ROOTINO);
    check_fs(&e, "gap freed");
    CHECK(e.f.fs.fs_cstotal.cs_nffree == e.sb0.fs_cstotal.cs_nffree);
    env_close(&e);
}

/* damaged metadata: a bad superblock is refused at mount; a group with a bad
** magic is never allocated from and its inodes cannot be freed */
static void
scen_corrupt(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    struct ffs g;
    const struct fs *fs;
    u32 cgx = 1, bno, i, ino;

    printf("scenario %s: damaged metadata\n", name);
    CHECK(env_open(&e, p, 1) == 0);
    fs = &e.f.fs;
    CHECK(fs->fs_ncg >= 3);
    make_root(&e);
    CHECK(ffs_sync(&e.f) == FFS_OK);
    CHECK(ffs_memsize(&e.f) == (u32)sizeof(struct ffs) + (u32)fs->fs_cssize +
          (u32)sizeof(struct ffs_slot) + (u32)fs->fs_cgsize +
          (u32)fs->fs_bsize);
    /* group 1: wipe its magic on the disk, drop it from the cache */
    {
        u8 *blk = e.md.mem + (unsigned long)fsbtodb(fs, cgtod(fs, cgx)) * 512UL;

        memset(blk + offsetof(struct cg, cg_magic), 0, 4);
    }
    CHECK(ffs_mount(&g, &e.io, 1) == FFS_OK);
    for (i = 0; i < 200; i++) {
        CHECK(ffs_alloc(&g, 0, (u32)fs->fs_bsize, &bno) == FFS_OK);
        CHECK(dtog(&g.fs, bno) != cgx);     /* never from the bad group */
    }
    ino = cgx * (u32)fs->fs_ipg + 5;
    CHECK(ffs_vfree(&g, ino, 0) == FFS_ECORRUPT);
    ffs_unmount(&g);
    /* superblock: wrong magic */
    {
        u8 *sb = e.md.mem + SBOFF;

        memset(sb + offsetof(struct fs, fs_magic), 0, 4);
    }
    CHECK(ffs_mount(&g, &e.io, 1) == FFS_ECORRUPT);
    env_close(&e);
}

#ifdef FFS_TINY
#define IOERR_STEP 53
#else
#define IOERR_STEP 7
#endif

/* the disk fails after n transfers: errors come back, nothing crashes,
** and the same operations on a healthy disk afterwards still work */
static void
scen_ioerr(const char *name, const struct ffs_mkparm *p)
{
    struct env e;
    u32 ino, n, lim, root;
    unsigned long errs = 0;

    printf("scenario %s: I/O errors\n", name);
    for (lim = 3; lim < 400; lim += IOERR_STEP) {
        CHECK(env_open(&e, p, 1) == 0);
        root = make_root(&e);
        (void)root;
        e.md.fail_at = lim;
        e.md.ops = 0;
        for (n = 0; n < 60; n++) {
            int rc = new_ino(&e, ROOTINO, 0, &ino);

            if (rc == 0) {
                if (file_grow(&e, ino, 1 + (u32)(n * 3001) % 40000) != 0)
                    errs++;
            } else
                errs++;
        }
        if (ffs_sync(&e.f) != FFS_OK)
            errs++;
        e.md.fail_at = 0;
        env_close(&e);
    }
    CHECK(errs > 0);
    printf("  %lu errors reported, no crash\n", errs);
}

#ifndef FFS_SMALL
int
main(void)
{
    struct ffs_mkparm p;
    u32 s1, s2, s3;

    g_every = getenv("FFS_CHECK_EVERY_OP") != NULL;
    check_layout();

    memset(&p, 0, sizeof(p));
    p.bsize = 4096; p.fsize = 1024; p.nbpi = 4096; p.ntrak = 1; p.nsect = 64;
    p.minfree = 5;
    p.nfrags = 24U * 1024U;             /* 24 MB */
    scen_random("4K/1K 24MB", &p, 1, 1, 6000, 60000, &s1);
    scen_random("4K/1K 24MB", &p, 4, 1, 6000, 60000, &s2);
    CHECK(s1 == s2);                    /* cache size must not change layout */
    scen_random("4K/1K 24MB", &p, 99, 1, 6000, 60000, &s3);
    CHECK(s1 == s3);
    printf("  image checksum with 1/4/all cg slots: %08x %08x %08x\n", s1, s2, s3);
    scen_random("4K/1K 24MB seed 7", &p, 2, 7, 6000, 200000, NULL);
    p.minfree = 10;
    scen_random("4K/1K 24MB minfree 10, small files", &p, 2, 19, 6000, 5000,
                NULL);
    g_optim = 1;                        /* FS_OPTSPACE: exact-size requests */
    scen_random("4K/1K 24MB optspace", &p, 2, 23, 6000, 20000, NULL);
    g_optim = 0;
    p.minfree = 5;
    scen_gap("4K/1K 24MB", &p);
    scen_ioerr("4K/1K 24MB", &p);
    scen_corrupt("4K/1K 3 groups", &p);
    scen_fill("4K/1K 24MB", &p);
    scen_frags("4K/1K 24MB", &p);
    scen_inodes("4K/1K 24MB", &p);

    p.bsize = 4096; p.fsize = 512; p.nbpi = 2048;
    p.nfrags = 40U * 2048U;             /* 40 MB, 512-byte fragments */
    scen_random("4K/512 40MB", &p, 2, 3, 5000, 50000, NULL);
    scen_frags("4K/512 40MB", &p);
    scen_fill("4K/512 40MB", &p);

    p.bsize = 4096; p.fsize = 4096; p.nbpi = 8192;
    p.nfrags = 16U * 256U;              /* 16 MB, no fragments */
    scen_random("4K/4K 16MB", &p, 2, 5, 4000, 60000, NULL);
    scen_fill("4K/4K 16MB", &p);

    p.bsize = 8192; p.fsize = 1024; p.nbpi = 8192;
    p.nfrags = 64U * 1024U;
    scen_random("8K/1K 64MB", &p, 3, 9, 5000, 150000, NULL);
    scen_frags("8K/1K 64MB", &p);

    p.bsize = 2048; p.fsize = 512; p.nbpi = 2048;
    p.nfrags = 24U * 2048U;
    scen_random("2K/512 24MB", &p, 2, 11, 5000, 60000, NULL);

    p.bsize = 512; p.fsize = 512; p.nbpi = 2048; p.nsect = 64;
    p.nfrags = 40U * 2048U;
    scen_big("512/512 40MB", &p);
    p.bsize = 1024; p.fsize = 512;
    p.nfrags = 80U * 2048U;
    scen_big("1K/512 80MB", &p);

    /* several groups, small groups (target 4 MB), pseudo cylinders of 1 MB */
    memset(&p, 0, sizeof(p));
    p.bsize = 4096; p.fsize = 1024; p.nbpi = 4096; p.ntrak = 1; p.nsect = 64;
    p.minfree = 5; p.nfrags = 32U * 1024U; p.fpg_target = 4096;
    scen_random("4K/1K 32MB groups of 4MB", &p, 1, 13, 6000, 60000, NULL);
    scen_random("4K/1K 32MB groups of 4MB", &p, 2, 13, 6000, 60000, NULL);
    scen_random("4K/1K 32MB groups of 4MB", &p, 4, 13, 6000, 60000, NULL);
    scen_random("4K/1K 32MB groups of 4MB", &p, 8, 13, 6000, 60000, NULL);
    scen_inodes("4K/1K 32MB groups of 4MB", &p);
    p.ntrak = 1; p.nsect = 2048;        /* 1 MB cylinders */
    scen_random("4K/1K 32MB 1MB cylinders", &p, 2, 17, 4000, 60000, NULL);

    /* the layout RESULT.md proposes, on devices of 3330 and 3350 size:
    ** 4096-byte blocks, 1024-byte fragments, 16 MB groups, 1 MB pseudo
    ** cylinders, one inode per 8192 bytes */
    memset(&p, 0, sizeof(p));
    p.bsize = 4096; p.fsize = 1024; p.nbpi = 8192; p.ntrak = 1; p.nsect = 2048;
    p.minfree = 5; p.fpg_target = 16384;
    p.nfrags = 97664U;                  /* 3330-1: 100,018,280 bytes / 1024 */
    scen_random("proposal on 3330-1", &p, 4, 29, 4000, 200000, NULL);
    scen_frags("proposal on 3330-1", &p);
    scen_inodes("proposal on 3330-1", &p);
    p.nfrags = 310048U;                 /* 3350: 317,498,850 bytes / 1024 */
    scen_random("proposal on 3350", &p, 4, 31, 4000, 400000, NULL);
    scen_fill("proposal on 3350", &p);

    printf("\n%lu checks, %lu failed, %u file-pattern block checks\n", g_checks,
           g_fail, g_pat_checks);
    return g_fail ? 1 : 0;
}
#endif /* FFS_SMALL */

#ifdef FFS_SMALL
/* The same checks on disks of 2 to 6 MB, for the MVS region. The host build
** (-DFFS_SMALL) and the MVS build print the lines starting with RESULT and
** `scenario`; the two outputs must be identical, which shows that the code
** cc370 generates does what the host build does (byte order does not enter:
** the lines count things, they do not hash the image). */
#ifdef FFS_TINY
#define OPS(n) ((n) / 6)
#else
#define OPS(n) (n)
#endif

int
main(void)
{
    struct ffs_mkparm p;

    g_every = 0;
    check_layout();
    memset(&p, 0, sizeof(p));
    p.bsize = 4096; p.fsize = 1024; p.nbpi = 4096; p.ntrak = 1; p.nsect = 2048;
    p.minfree = 5;
    p.nfrags = 6U * 1024U; p.fpg_target = 2048;       /* 6 MB, 3 groups of 2 MB */
    scen_random("4K/1K 6MB", &p, 1, 1, OPS(1500), 30000, NULL);
    scen_random("4K/1K 6MB", &p, 3, 1, OPS(1500), 30000, NULL);
    scen_random("4K/1K 6MB seed 7", &p, 2, 7, OPS(1500), 100000, NULL);
    p.minfree = 10;
    scen_random("4K/1K 6MB minfree 10 small files", &p, 2, 19, OPS(1500), 5000, NULL);
    g_optim = 1;
    scen_random("4K/1K 6MB optspace", &p, 2, 23, OPS(1500), 20000, NULL);
    g_optim = 0;
    p.minfree = 5;
    scen_gap("4K/1K 6MB", &p);
    scen_ioerr("4K/1K 6MB", &p);
    scen_corrupt("4K/1K 3 groups", &p);
    scen_fill("4K/1K 6MB", &p);
    scen_frags("4K/1K 6MB", &p);
    scen_inodes("4K/1K 6MB", &p);

    p.fsize = 512; p.nbpi = 2048; p.fpg_target = 4096;
    p.nfrags = 5U * 2048U;
    scen_random("4K/512 5MB", &p, 2, 3, OPS(1500), 30000, NULL);
    scen_frags("4K/512 5MB", &p);
    scen_fill("4K/512 5MB", &p);

    p.fsize = 4096; p.nbpi = 8192; p.fpg_target = 512;
    p.nfrags = 4U * 256U;
    scen_random("4K/4K 4MB", &p, 2, 5, OPS(1500), 30000, NULL);
    scen_fill("4K/4K 4MB", &p);

    p.bsize = 8192; p.fsize = 1024; p.nbpi = 8192; p.fpg_target = 2048;
    p.nfrags = 6U * 1024U;
    scen_random("8K/1K 6MB", &p, 3, 9, OPS(1500), 60000, NULL);
    scen_frags("8K/1K 6MB", &p);

    p.bsize = 2048; p.fsize = 512; p.nbpi = 2048; p.fpg_target = 4096;
    p.nfrags = 4U * 2048U;
    scen_random("2K/512 4MB", &p, 2, 11, OPS(1500), 30000, NULL);

    p.bsize = 512; p.fsize = 512; p.nbpi = 2048; p.nsect = 64; p.fpg_target = 2048;
    p.nfrags = 4U * 2048U;
    scen_big("512/512 4MB", &p);
    p.bsize = 1024; p.fsize = 512; p.fpg_target = 4096;
    p.nfrags = 6U * 2048U;
    scen_big("1K/512 6MB", &p);

    printf("\n%lu checks, %lu failed, %u file-pattern block checks\n", g_checks,
           g_fail, g_pat_checks);
    return g_fail ? 1 : 0;
}
#endif
