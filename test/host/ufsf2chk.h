/* UFSF2CHK.H - the checker of a format 2 image, shared by the host tests
**
** What fsck_ffs does for the blocks: every inode and the blocks it claims,
** then every group (bitmaps against the claims, counters against the bitmaps,
** the summaries and the totals of the superblock).  It reads the image
** itself, not the file layer, so what it finds is what is on the disk.
**
** The includer defines, before this file: BSZ (the block size, 4096),
** g_img (the image, unsigned char *) and g_nrec (its records); and includes
** ufsd.h, ufsdf2.h and <stdio.h>/<stdlib.h>/<string.h>.  Everything is a
** file static of a test program, not an AC(1) module.
*/

#ifndef UFSF2CHK_H
#define UFSF2CHK_H

/* ============================================================
** Reading the image back without the file layer (the checker)
** ============================================================ */
static unsigned
img32(unsigned byteoff)
{
    return f2_get32(g_img + byteoff);
}

typedef struct sbinfo {
    unsigned fsize, frag, ncg, ipg, fpg, iblkno, dblkno, cblkno, csaddr, cssize;
    unsigned cgoffset, cgmask, cgsize, size, dsize, spc, cpg, fsbtodb;
    unsigned ndir, nbfree, nifree, nffree;
} SBI;

static void
read_sb(SBI *s)
{
    unsigned b = F2_SB_AT;

    s->fsize   = img32(b + SB_FSIZE);
    s->frag    = img32(b + SB_FRAG);
    s->ncg     = img32(b + SB_NCG);
    s->ipg     = img32(b + SB_IPG);
    s->fpg     = img32(b + SB_FPG);
    s->iblkno  = img32(b + SB_IBLKNO);
    s->dblkno  = img32(b + SB_DBLKNO);
    s->cblkno  = img32(b + SB_CBLKNO);
    s->cgoffset = img32(b + SB_CGOFFSET);
    s->cgmask  = img32(b + SB_CGMASK);
    s->cgsize  = img32(b + SB_CGSIZE);
    s->csaddr  = img32(b + SB_OLD_CSADDR);
    if (s->csaddr == 0) s->csaddr = img32(b + SB_CSADDR64);
    s->cssize  = img32(b + SB_CSSIZE);
    s->size    = img32(b + SB_OLD_SIZE);
    s->dsize   = img32(b + SB_OLD_DSIZE);
    s->spc     = img32(b + SB_SPC);
    s->cpg     = img32(b + SB_CPG);
    s->fsbtodb = img32(b + SB_FSBTODB);
    s->ndir    = img32(b + SB_CSTOTAL);
    s->nbfree  = img32(b + SB_CSTOTAL + 4U);
    s->nifree  = img32(b + SB_CSTOTAL + 8U);
    s->nffree  = img32(b + SB_CSTOTAL + 12U);
}

static unsigned
cgstart_of(const SBI *s, unsigned c)
{
    return s->fpg * c + s->cgoffset * (c & ~s->cgmask);
}

/* Fragments in use as the files claim them: owner[frag] = inode + 1, 0 = free. */
static unsigned *g_owner;
static unsigned  g_nfrag;
static unsigned  g_chk_errors;
/* of these, the ones by which a block can end up in two files: a fragment a
** file names that is free, or that two files name */
static unsigned  g_chk_shared;
static int       g_chk_quiet;           /* count only, print nothing */

static void
chk_fail(const char *what, unsigned a, unsigned b)
{
    if (g_chk_errors++ < 12U && !g_chk_quiet) printf("  CHECK: %s (%u, %u)\n", what, a, b);
}

static void
claim(unsigned ino, unsigned frag, unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++) {
        if (frag + i >= g_nfrag) { chk_fail("fragment past the end", ino, frag + i); return; }
        if (g_owner[frag + i] != 0) {
            chk_fail("fragment owned twice", ino, frag + i);
            g_chk_shared++;
        }
        g_owner[frag + i] = ino + 1U;
    }
}

/* One indirect tree: every pointer claimed, the node too.  Returns the number
** of blocks of the tree. */
static unsigned
claim_tree(const SBI *s, unsigned ino, unsigned blk, unsigned level)
{
    unsigned i, n = BSZ / 4U, p, cnt = 1U;
    const unsigned char *node;

    claim(ino, blk, s->frag);
    /* a pointer past the volume (a node that was overwritten): claim() has
    ** reported it, there is nothing to read */
    if (blk >= g_nfrag || s->frag > g_nfrag - blk) return cnt;
    node = g_img + (size_t)(blk / s->frag) * BSZ;
    for (i = 0; i < n; i++) {
        p = f2_get32(node + 4U * i);
        if (p == 0) continue;
        if (level == 1U) { claim(ino, p, s->frag); cnt++; }
        else cnt += claim_tree(s, ino, p, level - 1U);
    }
    return cnt;
}

static unsigned
file_frags_expected(const SBI *s, unsigned size, unsigned lbn)
{
    unsigned bsz = BSZ;

    if (lbn >= 12U || size >= (lbn + 1U) * bsz) return s->frag;
    return ((size % bsz) + s->fsize - 1U) / s->fsize;
}

/* The check of one image: inodes and their blocks, then the groups. */
static unsigned
check_image(const char *what)
{
    SBI      s;
    unsigned ino, c, i, lbn, mode, nlink, size, blocks, claimed;
    unsigned nused = 0, nd = 0;
    unsigned tot_bfree = 0, tot_ffree = 0, tot_ifree = 0, tot_ndir = 0;
    const unsigned char *di;
    unsigned rec, off;
    UFSD_F2 f;

    g_chk_errors = 0;
    g_chk_shared = 0;
    read_sb(&s);
    g_nfrag = s.size;
    g_owner = (unsigned *)calloc(g_nfrag + 8U, sizeof(unsigned));
    memset(&f, 0, sizeof f);
    f.fsize = s.fsize; f.frag = s.frag; f.ipg = s.ipg; f.fpg = s.fpg;
    f.iblkno = s.iblkno; f.cgoffset = s.cgoffset; f.cgmask = s.cgmask;
    for (f.fragshift = 0; (1U << f.fragshift) < s.frag; f.fragshift++) ;
    for (f.fshift = 0; (1U << f.fshift) < s.fsize; f.fshift++) ;

    /* metadata: boot area and superblock of group 0, then each group's own
    ** blocks up to its first data block */
    for (c = 0; c < s.ncg; c++) {
        unsigned start = cgstart_of(&s, c);
        unsigned from  = (c == 0) ? 0U : start + (img32(F2_SB_AT + SB_SBLKNO) );
        unsigned to    = start + s.dblkno;

        if (c != 0 && from < to) claim(0xFFFFFFFEU, from, to - from);
        if (c == 0) claim(0xFFFFFFFEU, 0, to);
    }
    /* the summary area */
    claim(0xFFFFFFFEU, s.csaddr, (s.cssize + s.fsize - 1U) / s.fsize);

    for (ino = 2; ino < s.ncg * s.ipg; ino++) {
        unsigned cgx = ino / s.ipg;
        unsigned cgrec = (cgstart_of(&s, cgx) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)cgrec * BSZ;
        const unsigned char *used = cg + f2_get32(cg + CG_IUSEDOFF);
        unsigned bit = ino % s.ipg;

        f2_ino_at(&f, BSZ, ino, &rec, &off);
        di = g_img + (size_t)rec * BSZ + off;
        mode = f2_get16(di + DI_MODE);
        if (mode == 0) {
            if (used[bit >> 3] & (1U << (bit & 7U))) chk_fail("inode used, mode 0", ino, 0);
            continue;
        }
        if (!(used[bit >> 3] & (1U << (bit & 7U)))) chk_fail("inode in use, bitmap says free", ino, mode);
        nused++;
        if ((mode & 0170000U) == 0040000U) nd++;
        nlink = f2_get16(di + DI_NLINK);
        size = f2_get32(di + DI_SIZE_LO);
        blocks = f2_get32(di + DI_BLOCKS);
        (void)nlink;
        claimed = 0;
        if ((mode & 0170000U) == 0120000U && size < 60U) {
            if (blocks != 0) chk_fail("fast link with blocks", ino, blocks);
            continue;
        }
        for (lbn = 0; lbn < 12; lbn++) {
            unsigned p = f2_get32(di + DI_DB + 4U * lbn);
            unsigned n;

            if (p == 0) continue;
            n = file_frags_expected(&s, size, lbn);
            if (lbn * BSZ >= size) chk_fail("block past the end of the file", ino, lbn);
            claim(ino, p, n);
            claimed += n;
        }
        for (i = 0; i < 3; i++) {
            unsigned p = f2_get32(di + DI_DB + 4U * (12U + i));

            if (p != 0) claimed += claim_tree(&s, ino, p, i + 1U) * s.frag;
        }
        if (claimed * s.fsize / 512U != blocks)
            chk_fail("di_blocks differs from the blocks of the inode", ino, blocks);
    }

    /* the groups: bitmaps against the claims, counters against the bitmaps */
    for (c = 0; c < s.ncg; c++) {
        unsigned cgrec = (cgstart_of(&s, c) + s.cblkno) / s.frag;
        const unsigned char *cg = g_img + (size_t)cgrec * BSZ;
        const unsigned char *fm = cg + f2_get32(cg + CG_FREEOFF);
        const unsigned char *um = cg + f2_get32(cg + CG_IUSEDOFF);
        unsigned base = s.fpg * c;
        unsigned nbf = 0, nff = 0, nif = 0, ndr = 0, blk, k, bits, run;
        unsigned frsum[8] = {0};
        const unsigned char *cs = g_img + (size_t)((s.csaddr * s.fsize + c * 16U) / BSZ) * BSZ
                                  + (s.csaddr * s.fsize + c * 16U) % BSZ;

        for (blk = 0; blk < s.fpg / s.frag; blk++) {
            unsigned freecnt = 0;

            bits = 0;
            for (k = 0; k < s.frag; k++) {
                unsigned fno = blk * s.frag + k;
                unsigned isfree = (fm[fno >> 3] >> (fno & 7U)) & 1U;

                if (base + fno < g_nfrag) {
                    if (isfree && g_owner[base + fno] != 0) {
                        chk_fail("fragment free and owned", c, fno);
                        g_chk_shared++;
                    }
                    if (!isfree && g_owner[base + fno] == 0) chk_fail("fragment used and owned by nobody", c, fno);
                }
                if (isfree) { bits |= 1U << k; freecnt++; }
            }
            if (freecnt == s.frag) nbf++;
            else {
                nff += freecnt;
                run = 0;
                for (k = 0; k <= s.frag; k++) {
                    if (k < s.frag && (bits & (1U << k))) run++;
                    else { if (run) frsum[run]++; run = 0; }
                }
            }
        }
        for (k = 0; k < s.ipg; k++) {
            if (!(um[k >> 3] & (1U << (k & 7U)))) nif++;
        }
        /* directories of the group */
        for (k = 0; k < s.ipg; k++) {
            unsigned in = c * s.ipg + k;
            unsigned r2, o2;

            if (!(um[k >> 3] & (1U << (k & 7U)))) continue;
            f2_ino_at(&f, BSZ, in, &r2, &o2);
            if ((f2_get16(g_img + (size_t)r2 * BSZ + o2 + DI_MODE) & 0170000U) == 0040000U) ndr++;
        }
        if (f2_get32(cg + CG_NBFREE) != nbf) chk_fail("cg_nbfree", f2_get32(cg + CG_NBFREE), nbf);
        if (f2_get32(cg + CG_NFFREE) != nff) chk_fail("cg_nffree", f2_get32(cg + CG_NFFREE), nff);
        if (f2_get32(cg + CG_NIFREE) != nif) chk_fail("cg_nifree", f2_get32(cg + CG_NIFREE), nif);
        if (f2_get32(cg + CG_NDIR) != ndr) chk_fail("cg_ndir", f2_get32(cg + CG_NDIR), ndr);
        for (k = 1; k < s.frag; k++)
            if (f2_get32(cg + CG_FRSUM + 4U * k) != frsum[k]) chk_fail("cg_frsum", k, f2_get32(cg + CG_FRSUM + 4U * k));
        if ((unsigned)f2_get32(cs) != ndr || f2_get32(cs + 4) != nbf
            || f2_get32(cs + 8) != nif || f2_get32(cs + 12) != nff)
            chk_fail("the summary of the group", c, 0);
        tot_bfree += nbf; tot_ffree += nff; tot_ifree += nif; tot_ndir += ndr;
    }
    if (s.nbfree != tot_bfree) chk_fail("fs_cstotal nbfree", s.nbfree, tot_bfree);
    if (s.nffree != tot_ffree) chk_fail("fs_cstotal nffree", s.nffree, tot_ffree);
    if (s.nifree != tot_ifree) chk_fail("fs_cstotal nifree", s.nifree, tot_ifree);
    if (s.ndir != tot_ndir) chk_fail("fs_cstotal ndir", s.ndir, tot_ndir);
    (void)nused; (void)nd;
    free(g_owner);
    g_owner = NULL;
    if (g_chk_errors && !g_chk_quiet) printf("  %s: %u inconsistencies\n", what, g_chk_errors);
    return g_chk_errors;
}

#endif /* UFSF2CHK_H */
