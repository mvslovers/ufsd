/* TSTUFSCK.C - UFSFSCK checks and repairs a format 2 disk (plan-2.0 step B, #238)
**
** Host-only.  src/ufsfsckf.c runs over RAM images:
**
**   clean      the images UFSFMT writes (every block, fragment and group size
**              TSTUFSFM uses) and the images makefs wrote (test/host/data) are
**              reported clean; a disk with cluster maps is checked and not
**              repaired
**   damaged    one copy of the tree image for each kind of damage fsck_ffs
**              knows, made with an editor of the test that shares no code with
**              the checker: a fragment in use marked free, a free one marked
**              used, a block claimed twice, a wrong link count, a lost inode,
**              a wrong count of a group, of the summary area, of the superblock,
**              a wrong inode map, a wrong block count, a pointer outside the
**              disk, a half-allocated inode, a group block that is not one.
**              Each is checked (nothing is written, and the findings are the
**              kinds expected), then repaired: what the inodes decide is put
**              back to the byte, a second check is clean, and what they do not
**              decide is reported and the superblock stays "not clean".
**   agreement  superblock values that do not agree with each other (the
**              fragments of a group and the cylinder values, the inodes of a
**              group and its inode table, a size of whole blocks) are checked
**              and not repaired; more records than BDAM addresses are refused
**   windows    a work area so small that the groups and the inodes are read
**              in several passes gives the same findings
**   failures   a record that cannot be read ends the run with RC 12
**
** UFSCK_DUMP=dir keeps every damaged image, one before and one after the
** repair, with the kinds the checker found in NAME.found, for
** test/host/f2check.sh, which lets fsck_ffs judge the same images.
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ufsfmtf.h"
#include "ufsfsck.h"

#define BSZ        4096U
#define DATA_DIR   "test/host/data/"

static unsigned char *g_img;            /* the image under test                */
static unsigned char *g_orig;           /* the image before the damage         */
static unsigned       g_nrec;
static unsigned       g_nrec_unknown;   /* call as the job step does: nrec 0   */
static unsigned       g_bsz = BSZ;
static unsigned       g_writes;
static unsigned       g_failread;       /* fail the Nth read (0: never)        */
static unsigned       g_reads;
static unsigned       g_last_rc;
static UFSFSCK_RES    g_res;

#define MAXLINES 400
static char     g_line[MAXLINES][200];
static unsigned g_nline;

/* ============================================================
** The record device and the report
** ============================================================ */
static int
io_read(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    g_reads++;
    if (g_failread && g_reads == g_failread) return 1;
    if (rec >= g_nrec) return 1;
    memcpy(buf, g_img + (size_t)rec * g_bsz, g_bsz);
    return 0;
}

static int
io_write(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    g_writes++;
    if (rec >= g_nrec) return 1;
    memcpy(g_img + (size_t)rec * g_bsz, buf, g_bsz);
    return 0;
}

static void
msgfn(void *arg, const char *line)
{
    (void)arg;
    if (getenv("UFSCK_SHOW")) printf("    %s\n", line);
    if (g_nline < MAXLINES) {
        strncpy(g_line[g_nline], line, sizeof g_line[0] - 1U);
        g_line[g_nline][sizeof g_line[0] - 1U] = '\0';
        g_nline++;
    }
}

static const UFSFSCK_IO g_io = { io_read, io_write, NULL };

static int
run(unsigned flags, unsigned work)
{
    g_nline = 0;
    g_writes = 0;
    g_reads = 0;
    g_last_rc = (unsigned)ufsfsck_run(&g_io, g_nrec_unknown ? 0U : g_nrec,
                                      g_bsz, flags, work, msgfn, NULL, &g_res);
    return (int)g_last_rc;
}

static int
said(const char *id)
{
    for (unsigned i = 0; i < g_nline; i++)
        if (strncmp(g_line[i], id, strlen(id)) == 0) return 1;
    return 0;
}

/* ============================================================
** Reading and editing an image, without the code under test
** ============================================================ */
static unsigned
be32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16)
         | ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static unsigned
be16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

static void
set32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static void
set16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

typedef struct geo {
    unsigned fsize, frag, ncg, ipg, fpg, iblkno, cblkno, cgoffset, cgmask;
    unsigned csaddr, size;
} GEO;

static GEO g_geo;

static void
read_geo(void)
{
    const unsigned char *sb = g_img + 8192;
    GEO *g = &g_geo;

    g->fsize    = be32(sb + 52);
    g->frag     = be32(sb + 56);
    g->ncg      = be32(sb + 44);
    g->ipg      = be32(sb + 184);
    g->fpg      = be32(sb + 188);
    g->iblkno   = be32(sb + 16);
    g->cblkno   = be32(sb + 12);
    g->cgoffset = be32(sb + 24);
    g->cgmask   = be32(sb + 28);
    g->csaddr   = be32(sb + 152);
    g->size     = be32(sb + 36);
}

static unsigned
cgstart(unsigned c)
{
    return g_geo.fpg * c + g_geo.cgoffset * (c & ~g_geo.cgmask);
}

static unsigned char *
ip(unsigned ino)                        /* the inode, in g_img */
{
    unsigned g = ino / g_geo.ipg;
    unsigned inopb = g_bsz / 128U;
    size_t   at = (size_t)(cgstart(g) + g_geo.iblkno) * g_geo.fsize
                  + (size_t)((ino % g_geo.ipg) / inopb) * g_bsz
                  + (size_t)(ino % inopb) * 128U;

    return g_img + at;
}

static unsigned char *
cgp(unsigned g)                         /* the group block, in g_img */
{
    return g_img + (size_t)(cgstart(g) + g_geo.cblkno) * g_geo.fsize;
}

static unsigned char *
fragp(unsigned frag)
{
    return g_img + (size_t)frag * g_geo.fsize;
}

/* the entry of a directory: inode and the address of the entry, 0 if none */
static unsigned char *
dir_entry(unsigned dino, const char *name, unsigned *ino)
{
    const unsigned char *di = ip(dino);
    unsigned size = be32(di + 12);
    unsigned lbn, off, len, namlen = (unsigned)strlen(name);

    for (lbn = 0; lbn < 12 && lbn * g_bsz < size; lbn++) {
        unsigned char *b = fragp(be32(di + 40 + 4 * lbn));

        len = size - lbn * g_bsz;
        if (len > g_bsz) len = g_bsz;
        for (off = 0; off < len;) {
            unsigned reclen = be16(b + off + 4);

            if (reclen == 0) return NULL;
            if (be32(b + off) != 0 && b[off + 7] == namlen
                && memcmp(b + off + 8, name, namlen) == 0) {
                if (ino) *ino = be32(b + off);
                return b + off;
            }
            off += reclen;
        }
    }
    return NULL;
}

/* "dir1/big.bin" -> inode, 0 if there is none */
static unsigned
lookup(const char *path)
{
    char     part[300];
    unsigned ino = 2U;
    const char *p = path;

    while (*p) {
        size_t n = strcspn(p, "/");

        memcpy(part, p, n);
        part[n] = '\0';
        if (!dir_entry(ino, part, &ino)) return 0;
        p += n;
        if (*p == '/') p++;
    }
    return ino;
}

/* the first of the direct blocks of an inode, as a fragment number */
static unsigned
db(unsigned ino, unsigned i)
{
    return be32(ip(ino) + 40 + 4 * i);
}

/* a bit of the fragment map of group g: 1 = free */
static unsigned char *
fmap(unsigned g)
{
    return cgp(g) + be32(cgp(g) + 96);
}

static unsigned char *
imap(unsigned g)
{
    return cgp(g) + be32(cgp(g) + 92);
}

/* the first whole free block of group 0..ncg: a fragment number, or 0 */
static unsigned
free_block(void)
{
    for (unsigned g = 0; g < g_geo.ncg; g++) {
        unsigned char *m = fmap(g);

        for (unsigned f = 0; f + g_geo.frag <= g_geo.fpg; f += g_geo.frag) {
            unsigned all = 1;

            for (unsigned j = 0; j < g_geo.frag; j++)
                if (!((m[(f + j) >> 3] >> ((f + j) & 7)) & 1)) all = 0;
            if (all && g * g_geo.fpg + f + g_geo.frag <= g_geo.size
                && f >= 64U)
                return g * g_geo.fpg + f;
        }
    }
    return 0;
}

/* an unused inode, 0 if none */
static unsigned
free_inode(void)
{
    for (unsigned g = 0; g < g_geo.ncg; g++)
        for (unsigned i = (g == 0 ? 3U : 0U); i < g_geo.ipg; i++)
            if (be16(ip(g * g_geo.ipg + i)) == 0) return g * g_geo.ipg + i;
    return 0;
}

/* take the entry away from its directory as unlink does: its slot is free */
static void
unlink_entry(unsigned dino, const char *name)
{
    unsigned char *e = dir_entry(dino, name, NULL);

    if (e) set32(e, 0);
}

/* a name in the slack of a directory chunk or in a free slot */
static int
add_entry(unsigned dino, const char *name, unsigned ino, unsigned type)
{
    const unsigned char *di = ip(dino);
    unsigned size = be32(di + 12);
    unsigned namlen = (unsigned)strlen(name);
    unsigned need = (8U + namlen + 1U + 3U) & ~3U;

    for (unsigned lbn = 0; lbn < 12 && lbn * g_bsz < size; lbn++) {
        unsigned char *b = fragp(be32(di + 40 + 4 * lbn));
        unsigned len = size - lbn * g_bsz;

        if (len > g_bsz) len = g_bsz;
        for (unsigned ch = 0; ch < len; ch += 512U) {
            for (unsigned off = 0; off < 512U;) {
                unsigned char *e = b + ch + off;
                unsigned reclen = be16(e + 4);
                unsigned used = be32(e) ? ((8U + e[7] + 1U + 3U) & ~3U) : 0U;
                unsigned at;

                if (reclen < 8) return 0;
                if (reclen >= used + need) {
                    if (used) {
                        set16(e + 4, used);
                        e += used;
                        set16(e + 4, reclen - used);
                    }
                    at = 0;
                    set32(e + at, ino);
                    e[6] = (unsigned char)type;
                    e[7] = (unsigned char)namlen;
                    memcpy(e + 8, name, namlen + 1U);
                    return 1;
                }
                off += reclen;
            }
        }
    }
    return 0;
}

/* ============================================================
** Images
** ============================================================ */
static int
load_gz(const char *name, unsigned char **out, unsigned *nrec)
{
    char           cmd[256];
    FILE          *fp;
    unsigned char *buf = NULL;
    size_t         cap = 0, len = 0, n;

    snprintf(cmd, sizeof cmd, "gzip -dc %s%s", DATA_DIR, name);
    fp = popen(cmd, "r");
    if (!fp) return 0;
    for (;;) {
        if (len + 65536U > cap) {
            cap = cap ? cap * 2U : 1U << 20;
            buf = (unsigned char *)realloc(buf, cap);
        }
        n = fread(buf + len, 1, 65536U, fp);
        if (n == 0) break;
        len += n;
    }
    pclose(fp);
    if (len == 0 || len % BSZ != 0) { free(buf); return 0; }
    *out  = buf;
    *nrec = (unsigned)(len / BSZ);
    return 1;
}

static size_t
img_bytes(void)
{
    return (size_t)g_nrec * g_bsz;
}

/* g_orig := g_img; the image to damage is the copy */
static void
snapshot(void)
{
    free(g_orig);
    g_orig = (unsigned char *)malloc(img_bytes());
    memcpy(g_orig, g_img, img_bytes());
}

static void
restore(void)
{
    memcpy(g_img, g_orig, img_bytes());
}

static unsigned g_dumpn;

/* keep an image, and the kinds found, for fsck_ffs */
static void
dump(const char *name, const char *tag)
{
    const char *dir = getenv("UFSCK_DUMP");
    char path[400];
    FILE *fp;

    if (!dir || img_bytes() > (16U << 20)) return;   /* the small image only */
    snprintf(path, sizeof path, "%s/%02u-%s-%s.img", dir, g_dumpn, name, tag);
    fp = fopen(path, "wb");
    if (!fp) return;
    fwrite(g_img, 1, img_bytes(), fp);
    fclose(fp);
    snprintf(path, sizeof path, "%s/%02u-%s-%s.found", dir, g_dumpn, name, tag);
    fp = fopen(path, "w");
    if (!fp) return;
    for (unsigned k = 0; k < UFSFSCK_NKIND; k++)
        if (g_res.kind[k]) fprintf(fp, "kind %u %u\n", k, g_res.kind[k]);
    fprintf(fp, "left %u\n", g_res.left);
    fclose(fp);
}

/* ============================================================
** The expected kinds
** ============================================================ */
static void
expect_kinds(const char *what, const unsigned *want)
{
    char msg[160];
    int  ok = 1;

    for (unsigned k = 0; k < UFSFSCK_NKIND; k++) {
        unsigned w = want[k];

        if (w == 0xFFFFU) continue;     /* any number */
        if (g_res.kind[k] != w) ok = 0;
    }
    snprintf(msg, sizeof msg, "%s: the findings are the ones expected", what);
    CHECK(ok, msg);
    if (!ok) {
        printf("  %s: found", what);
        for (unsigned k = 0; k < UFSFSCK_NKIND; k++)
            if (g_res.kind[k]) printf(" kind%u=%u", k, g_res.kind[k]);
        printf("; expected");
        for (unsigned k = 0; k < UFSFSCK_NKIND; k++)
            if (want[k] && want[k] != 0xFFFFU) printf(" kind%u=%u", k, want[k]);
        printf("\n");
    }
}

#define ANY 0xFFFFU
typedef struct kinds { unsigned k[UFSFSCK_NKIND]; } KINDS;

/* kinds(kind, n, kind, n, ...): the findings expected, none of the others;
** a kind of -1 is skipped */
static KINDS
kinds_(const int *a)
{
    KINDS r;

    memset(&r, 0, sizeof r);
    for (; a[0] != -2; a += 2)
        if (a[0] >= 0) r.k[a[0]] = (unsigned)a[1];
    return r;
}
#define kinds(...)  kinds_((const int[]){ __VA_ARGS__, -2, 0 })

/* ============================================================
** One damage: check, then repair
** ============================================================ */
/* after: 0 = the repair must restore the image to the byte; 1 = a second
** check must be clean, nothing more; 2 = findings are left (RC 8), the
** repairable ones are repaired and a second check finds only what is left. */
static void
damaged(const char *name, KINDS exp, int after, unsigned left_expected)
{
    char what[120];
    unsigned char *copy = (unsigned char *)malloc(img_bytes());
    int rc;

    memcpy(copy, g_img, img_bytes());
    g_dumpn++;

    /* CHECK: nothing is written */
    rc = run(0, 0);
    snprintf(what, sizeof what, "%s, CHECK", name);
    expect_kinds(what, exp.k);
    CHECK_EQ(rc, UFSFSCK_RC_LEFT, "damage found: RC 8");
    CHECK(g_writes == 0 && memcmp(copy, g_img, img_bytes()) == 0,
          "CHECK writes nothing");
    CHECK_EQ(g_res.left, g_res.found, "CHECK repairs nothing");
    dump(name, "damaged");

    /* REPAIR */
    rc = run(UFSFSCK_REPAIR, 0);
    snprintf(what, sizeof what, "%s, REPAIR", name);
    if (after == 2) {
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "REPAIR: what the inodes do not decide is left: RC 8");
        CHECK_EQ(g_res.left, left_expected, "REPAIR: the findings left");
        CHECK(g_res.repaired + g_res.left == g_res.found, "REPAIR: found = repaired + left");
        CHECK(g_img[8192 + 209] == 0U, "REPAIR with findings left: the superblock is not clean");
    } else {
        CHECK_EQ(rc, UFSFSCK_RC_FIXED, "REPAIR: everything repaired: RC 4");
        CHECK_EQ(g_res.left, 0U, "REPAIR: nothing left");
        CHECK(g_writes > 0, "REPAIR writes");
    }
    dump(name, "repaired");

    rc = run(0, 0);
    if (after == 2) {
        CHECK_EQ(g_res.found, left_expected, "a second CHECK finds only what is left");
    } else {
        CHECK_EQ(rc, UFSFSCK_RC_CLEAN, "a second CHECK is clean");
        if (after == 0) {
            int same = memcmp(g_img, g_orig, img_bytes()) == 0;

            CHECK(same, "the repaired image is the original, byte for byte");
            if (!same) {
                size_t i;
                for (i = 0; i < img_bytes(); i++)
                    if (g_img[i] != g_orig[i]) break;
                printf("  %s: first difference at byte %zu: %02x, was %02x\n",
                       name, i, g_img[i], g_orig[i]);
            }
        }
    }
    free(copy);
    restore();
}

/* ============================================================
** The image under test: the damage, one kind at a time
** ============================================================ */
/* a lost+found: the empty directory takes the name */
static void
make_lost_found(void)
{
    unsigned ino = lookup("empty");

    unlink_entry(2U, "empty");
    CHECK(ino != 0U && add_entry(2U, "lost+found", ino, 4U),
          "the test makes a /lost+found out of /empty");
}

static void
damage_suite(const char *img, int multi)
{
    unsigned hello, blk, blk1, pat, big, g, f, ino, i;
    KINDS    k;
    char     buf[100];

    printf("  image %s\n", img);
    CHECK(load_gz(img, &g_img, &g_nrec), "the image loads");
    read_geo();
    snapshot();

    CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the image from makefs is clean");
    CHECK_EQ(g_res.found, 0U, "no findings on it");
    CHECK(g_res.heap > 0U && g_res.work > 0U, "the storage is reported");
    CHECK_EQ(g_writes, 0U, "a check writes nothing");
    CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_CLEAN, "REPAIR on a clean disk: RC 0");
    CHECK(memcmp(g_img, g_orig, img_bytes()) == 0, "REPAIR on a clean disk changes nothing");
    CHECK_EQ(g_writes, 0U, "and writes no record");

    hello = lookup("hello.txt");
    blk   = lookup("blk.bin");
    blk1  = lookup("blk1.bin");
    pat   = lookup("dir1/pattern.bin");
    big   = lookup("dir1/big.bin");
    CHECK(hello && blk && blk1 && pat && big, "the tree has what the damage needs");

    /* a fragment in use is marked free */
    f = db(pat, 0);
    g = f / g_geo.fpg;
    fmap(g)[(f % g_geo.fpg) >> 3] |= (unsigned char)(1U << ((f % g_geo.fpg) & 7));
    k = kinds(UFSFSCK_K_FUSED_FREE, 1, -1, 0, -1, 0, -1, 0);
    damaged("used-marked-free", k, 0, 0);

    /* a free fragment is marked in use */
    f = free_block();
    CHECK(f != 0U, "the image has a free block");
    g = f / g_geo.fpg;
    fmap(g)[(f % g_geo.fpg + 1U) >> 3] &= (unsigned char)~(1U << ((f % g_geo.fpg + 1U) & 7));
    k = kinds(UFSFSCK_K_FLEAK, 1, UFSFSCK_K_CGCOUNT, ANY, -1, 0, -1, 0);
    /* the group's counts say a whole free block; the map now says three
    ** fragments and a hole: the checker has the counts wrong as well */
    damaged("free-marked-used", k, 0, 0);

    /* a block claimed twice: blk1's first block is blk's */
    set32(ip(blk1) + 40, db(blk, 0));
    k = kinds(UFSFSCK_K_DUP, 1, UFSFSCK_K_FLEAK, 1, UFSFSCK_K_CGCOUNT, 1,
              UFSFSCK_K_CSUM, 1, UFSFSCK_K_TOTALS, 1);
    damaged("duplicate-block", k, 2, 1U);

    /* link counts */
    set16(ip(hello) + 2, 2);
    k = kinds(UFSFSCK_K_NLINK, 1, -1, 0, -1, 0, -1, 0);
    damaged("nlink-too-high", k, 0, 0);
    set16(ip(hello) + 2, 0);
    k = kinds(UFSFSCK_K_NLINK, 1, -1, 0, -1, 0, -1, 0);
    damaged("nlink-zero-named", k, 0, 0);
    set16(ip(lookup("dir1")) + 2, 7);
    damaged("nlink-directory", k, 0, 0);

    /* the group's counts, the summary, the totals */
    g = 0;
    set32(cgp(g) + 28, be32(cgp(g) + 28) + 5U);
    k = kinds(UFSFSCK_K_CGCOUNT, 1, -1, 0, -1, 0, -1, 0);
    damaged("cg-free-blocks", k, 0, 0);
    set32(cgp(g) + 52 + 4 * 2, be32(cgp(g) + 52 + 4 * 2) + 1U);
    damaged("cg-run-count", k, 0, 0);
    if (!(g_img[8192 + 211] & 0x80U)) {     /* tables kept: without the flag */
        set32(cgp(g) + be32(cgp(g) + 84), be32(cgp(g) + be32(cgp(g) + 84)) + 1U);
        damaged("cg-cylinder-count", k, 0, 0);
    }
    set32(cgp(g) + 24, be32(cgp(g) + 24) + 2U);
    damaged("cg-directories", k, 0, 0);
    set32(cgp(g) + 32, be32(cgp(g) + 32) - 3U);
    damaged("cg-free-inodes", k, 0, 0);
    set32(fragp(g_geo.csaddr) + 4, be32(fragp(g_geo.csaddr) + 4) + 3U);
    k = kinds(UFSFSCK_K_CSUM, 1, -1, 0, -1, 0, -1, 0);
    damaged("summary-area", k, 0, 0);
    set32(g_img + 8192 + 192 + 12, be32(g_img + 8192 + 192 + 12) + 7U);
    if (g_img[8192 + 211] & 0x80U)      /* the wide copy is the one fsck_ffs reads */
        set32(g_img + 8192 + 1008 + 8 * 3 + 4, be32(g_img + 8192 + 1008 + 8 * 3 + 4) + 7U);
    k = kinds(UFSFSCK_K_TOTALS, 1, -1, 0, -1, 0, -1, 0);
    damaged("superblock-totals", k, 0, 0);

    /* the inode map */
    ino = hello;
    imap(ino / g_geo.ipg)[(ino % g_geo.ipg) >> 3] &=
        (unsigned char)~(1U << ((ino % g_geo.ipg) & 7));
    k = kinds(UFSFSCK_K_IUSED_FREE, 1, -1, 0, -1, 0, -1, 0);
    damaged("inode-in-use-marked-free", k, 0, 0);
    ino = free_inode();
    CHECK(ino != 0U, "the image has a free inode");
    imap(ino / g_geo.ipg)[(ino % g_geo.ipg) >> 3] |=
        (unsigned char)(1U << ((ino % g_geo.ipg) & 7));
    k = kinds(UFSFSCK_K_ILEAK, 1, -1, 0, -1, 0, -1, 0);
    damaged("inode-free-marked-used", k, 0, 0);

    /* the block count and the size of an inode */
    set32(ip(pat) + 104, be32(ip(pat) + 104) + 8U);
    k = kinds(UFSFSCK_K_BLKCOUNT, 1, -1, 0, -1, 0, -1, 0);
    damaged("block-count", k, 0, 0);
    set32(ip(big) + 12, 60000U);
    k = kinds(UFSFSCK_K_SIZE, 1, -1, 0, -1, 0, -1, 0);
    damaged("size-before-blocks", k, 2, 1U);

    /* a pointer outside the disk */
    set32(ip(blk) + 40, g_geo.size + 100U);
    k = kinds(UFSFSCK_K_BADPTR, 1, UFSFSCK_K_BLKCOUNT, 1, UFSFSCK_K_FLEAK, 1);
    /* the block it pointed to is not freed: the inode may own it */
    damaged("pointer-outside", k, 2, 3U);

    /* a half-allocated inode */
    ino = free_inode();
    ip(ino)[41] = 0x55;                 /* a direct pointer of a free inode */
    k = kinds(UFSFSCK_K_PARTIAL, 1, -1, 0, -1, 0, -1, 0);
    damaged("partial-inode", k, 0, 0);

    /* a type that does not exist */
    set16(ip(hello), (be16(ip(hello)) & 07777U) | 0170000U);
    k = kinds(UFSFSCK_K_TYPE, 1);
    damaged("unknown-type", k, 2, 1U);

    /* a group block that is not one */
    if (multi) g = 1; else g = 0;
    set32(cgp(g) + 4, 0x12345678U);
    k = kinds(UFSFSCK_K_HDR, 1, -1, 0, -1, 0, -1, 0);
    {
        /* repaired by rebuilding it: the maps come back from the inodes, the
        ** time and the rotors do not */
        char    what[80];
        int     rc;

        g_dumpn++;
        rc = run(0, 0);
        expect_kinds("group-header, CHECK", k.k);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "a bad group block is found");
        dump("group-header", "damaged");
        rc = run(UFSFSCK_REPAIR, 0);
        CHECK_EQ(rc, UFSFSCK_RC_FIXED, "the group block is rebuilt");
        dump("group-header", "repaired");
        rc = run(0, 0);
        CHECK_EQ(rc, UFSFSCK_RC_CLEAN, "and the next check is clean");
        snprintf(what, sizeof what, "%s: the rebuilt group counts like the original", img);
        {
            unsigned char *a = cgp(g), *b = g_orig + (size_t)(cgstart(g) + g_geo.cblkno) * g_geo.fsize;
            CHECK(be32(a + 28) == be32(b + 28) && be32(a + 36) == be32(b + 36)
                  && be32(a + 32) == be32(b + 32) && be32(a + 24) == be32(b + 24),
                  what);
        }
        restore();
    }

    /* lost inodes */
    unlink_entry(2U, "hello.txt");
    k = kinds(UFSFSCK_K_LOST, 1, -1, 0, -1, 0, -1, 0);
    {
        int rc;

        g_dumpn++;
        rc = run(0, 0);
        expect_kinds("lost-no-lost+found, CHECK", k.k);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "a lost inode is found");
        CHECK(said("UFSFSC231W") && strstr(g_line[1], "NO /lost+found") != NULL,
              "it says there is no /lost+found");
        dump("lost-no-lostfound", "damaged");
        rc = run(UFSFSCK_REPAIR, 0);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "without /lost+found it stays lost: RC 8");
        CHECK_EQ(g_res.left, 1U, "one finding is left");
        CHECK(memcmp(ip(hello), g_orig + (size_t)(ip(hello) - g_img), 128) == 0,
              "and the inode is not touched");
        restore();
    }

    /* with a /lost+found: the file is reconnected */
    make_lost_found();
    snapshot();
    CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the image with /lost+found is clean");
    unlink_entry(2U, "hello.txt");
    {
        int rc;
        unsigned found_ino = 0;

        g_dumpn++;
        rc = run(0, 0);
        k = kinds(UFSFSCK_K_LOST, 1, -1, 0, -1, 0, -1, 0);
        expect_kinds("lost-with-lost+found, CHECK", k.k);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "a lost inode is found");
        dump("lost-reconnect", "damaged");
        rc = run(UFSFSCK_REPAIR, 0);
        CHECK_EQ(rc, UFSFSCK_RC_FIXED, "the lost file is reconnected: RC 4");
        dump("lost-reconnect", "repaired");
        snprintf(buf, sizeof buf, "lost+found/#%u", hello);
        CHECK(dir_entry(lookup("lost+found"), buf + 11, &found_ino) != NULL
              && found_ino == hello, "/lost+found/#<inode> names it");
        CHECK_EQ(be16(ip(hello) + 2), 1U, "its link count is 1");
        CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the next check is clean");
        CHECK(img_bytes() && memcmp(ip(blk), g_orig + (size_t)(ip(blk) - g_img), 128) == 0,
              "other inodes are untouched");
        restore();
    }

    /* an unlinked file that was open at the crash: no link, still has data */
    unlink_entry(2U, "blk1.bin");
    set16(ip(blk1) + 2, 0);
    k = kinds(UFSFSCK_K_LOST, 1, -1, 0, -1, 0, -1, 0);
    {
        int rc;

        g_dumpn++;
        rc = run(0, 0);
        expect_kinds("unlinked-open, CHECK", k.k);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "the unlinked inode is found");
        dump("unlinked-open", "damaged");
        rc = run(UFSFSCK_REPAIR, 0);
        CHECK_EQ(rc, UFSFSCK_RC_FIXED, "it is freed and its blocks are given back: RC 4");
        CHECK(g_res.kind[UFSFSCK_K_FLEAK] == 1U, "the blocks are found marked used");
        dump("unlinked-open", "repaired");
        CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the next check is clean");
        for (i = 0; i < 128; i++)
            if (i < 108U || i >= 112U) CHECK(ip(blk1)[i] == 0U, "the inode is empty");
        restore();
    }

    /* a file without data and without a name is freed */
    {
        unsigned zero = lookup("zero.bin");
        int rc;

        unlink_entry(2U, "zero.bin");
        g_dumpn++;
        rc = run(0, 0);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "the empty lost file is found");
        dump("lost-empty", "damaged");
        rc = run(UFSFSCK_REPAIR, 0);
        CHECK_EQ(rc, UFSFSCK_RC_FIXED, "it is freed");
        dump("lost-empty", "repaired");
        CHECK_EQ(be16(ip(zero)), 0U, "the inode is free");
        CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the next check is clean");
        restore();
    }

    /* a directory nobody names is reported, not touched */
    unlink_entry(2U, "dir1");
    {
        int rc;

        g_dumpn++;
        rc = run(0, 0);
        /* nor does its link count count the name that is gone */
        k = kinds(UFSFSCK_K_LOST, 1, UFSFSCK_K_NLINK, 1);
        expect_kinds("lost-directory, CHECK", k.k);
        dump("lost-directory", "damaged");
        rc = run(UFSFSCK_REPAIR, 0);
        CHECK_EQ(rc, UFSFSCK_RC_LEFT, "a lost directory stays lost: RC 8");
        CHECK_EQ(g_res.left, 1U, "the link count is put right, the directory stays lost");
        CHECK(memcmp(g_img, g_orig, img_bytes()) != 0, "the superblock is marked not clean");
        restore();
    }

    /* an entry that names a free inode, and one outside the disk */
    {
        unsigned char *e = dir_entry(2U, "blk.bin", NULL);
        unsigned freei = free_inode();

        set32(e, freei);
        g_dumpn++;
        run(0, 0);
        CHECK(g_res.kind[UFSFSCK_K_ENTRY] == 1U, "an entry that names a free inode is found");
        dump("entry-free-inode", "damaged");
        restore();
        e = dir_entry(2U, "blk.bin", NULL);
        set32(e, g_geo.ncg * g_geo.ipg + 5U);
        run(0, 0);
        CHECK(g_res.kind[UFSFSCK_K_ENTRY] == 1U, "an entry that names an inode off the disk is found");
        restore();
    }

    /* windows: the same findings in many passes */
    {
        unsigned char *e = ip(pat);

        set32(e + 104, be32(e + 104) + 8U);
        set16(ip(hello) + 2, 3);
        f = db(big, 0);
        g = f / g_geo.fpg;
        fmap(g)[(f % g_geo.fpg) >> 3] |= (unsigned char)(1U << ((f % g_geo.fpg) & 7));
        set32(ip(blk1) + 40, db(blk, 0));
        run(0, 0);
        {
            KINDS big_run;
            unsigned passes_l, passes_b;

            memcpy(&big_run.k, g_res.kind, sizeof big_run.k);
            passes_l = g_res.pass_links;
            passes_b = g_res.pass_blocks;
            run(0, UFSFSCK_WORK_MIN);
            CHECK(memcmp(big_run.k, g_res.kind, sizeof big_run.k) == 0,
                  "a work area of 4096 bytes gives the same findings");
            {
                unsigned total = g_geo.ipg * g_geo.ncg;
                unsigned win = ((UFSFSCK_WORK_MIN * 8U) / 17U) & ~7U;
                unsigned gpw = (UFSFSCK_WORK_MIN * 8U) / g_geo.fpg;

                if (win > total) win = total;
                if (gpw > g_geo.ncg) gpw = g_geo.ncg;
                CHECK_EQ(g_res.pass_links, (total + win - 1U) / win,
                         "the passes over the directories: one for each window of inodes");
                CHECK_EQ(g_res.pass_blocks, (g_geo.ncg + gpw - 1U) / gpw,
                         "the passes over the blocks: one for each window of groups");
                CHECK(g_res.pass_links >= passes_l && g_res.pass_blocks >= passes_b,
                      "and never fewer than with the larger work area");
                if (multi)
                    CHECK(g_res.pass_blocks > 1U,
                          "the disk of two groups is read in more than one pass over the blocks");
            }
            CHECK(g_res.heap < 7U * BSZ + UFSFSCK_WORK_MIN + 4096U + g_geo.ncg * 16U,
                  "and the storage stays the same");
        }
        restore();
    }

    /* a record that cannot be read ends the run */
    g_failread = 40;
    CHECK_EQ(run(0, 0), UFSFSCK_RC_FATAL, "a record that cannot be read: RC 12");
    g_failread = 0;
    CHECK(said("UFSFSC150E"), "and the report says so");
    g_failread = 0;
    {
        char *bad = (char *)g_img;

        g_img[8192 + 1372 + 3] ^= 1;    /* no superblock */
        CHECK_EQ(run(0, 0), UFSFSCK_RC_FATAL, "no superblock: RC 12");
        (void)bad;
        restore();
    }

    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;
}

/* a superblock whose geometry cannot be one: refused with RC 12 before any
** table is sized from it; nothing is written and nothing outside the buffers
** is touched (run the test under AddressSanitizer to see the second) */
static void
geometry_suite(void)
{
    static const struct { const char *name; unsigned off, val; } bad[] = {
        { "fs_cpg 100000",        180U, 100000U },
        { "fs_cpg 4096",          180U, 4096U },
        { "fs_cpg 0x7fffffff",    180U, 0x7fffffffU },
        { "fs_ipg 100000",        184U, 100000U },
        { "fs_ipg 0xfffffff0",    184U, 0xfffffff0U },
        { "fs_fpg 0",             188U, 0U },
        { "fs_fpg 0xfffffff8",    188U, 0xfffffff8U },
        { "fs_ncg 0",              44U, 0U },
        { "fs_ncg 100000",         44U, 100000U },
        { "fs_ncg 0x10000000",     44U, 0x10000000U },
        { "fs_cgsize 0",          160U, 0U },
        { "fs_cgsize 100000",     160U, 100000U },
    };
    unsigned i;
    char     what[120];

    printf("  superblock with a geometry that cannot be one\n");
    CHECK(load_gz("ufs1-wtest.img.gz", &g_img, &g_nrec), "the image loads");
    read_geo();
    snapshot();
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        set32(g_img + 8192 + bad[i].off, bad[i].val);
        snprintf(what, sizeof what, "%s, CHECK: RC 12", bad[i].name);
        CHECK_EQ(run(0, 0), UFSFSCK_RC_FATAL, what);
        snprintf(what, sizeof what, "%s, REPAIR: RC 12", bad[i].name);
        CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_FATAL, what);
        snprintf(what, sizeof what, "%s, work area 4096: RC 12", bad[i].name);
        CHECK_EQ(run(0, UFSFSCK_WORK_MIN), UFSFSCK_RC_FATAL, what);
        CHECK(g_writes == 0 && said("UFSFSC150E"), "nothing written, reason said");
        restore();
    }
    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;
}

/* a disk with cluster maps: checked, not repaired */
static void
cluster_suite(void)
{
    printf("  image with cluster maps\n");
    CHECK(load_gz("ufs1-test.img.gz", &g_img, &g_nrec), "the image loads");
    read_geo();
    snapshot();
    CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "a disk with cluster maps is checked clean");
    set16(ip(lookup("hello.txt")) + 2, 4);
    CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_LEFT,
             "REPAIR is refused on it: the finding stays");
    CHECK(said("UFSFSC151W"), "and the report says why");
    CHECK(memcmp(g_img, g_orig, img_bytes()) != 0 && g_writes == 0, "nothing was written");
    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;
}

/* ============================================================
** UFSFMT's images, of every layout TSTUFSFM writes
** ============================================================ */
static int
fmt_read(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (rec >= g_nrec) return 1;
    memcpy(buf, g_img + (size_t)rec * g_bsz, g_bsz);
    return 0;
}

static int
fmt_write(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (rec >= g_nrec) return 1;
    memcpy(g_img + (size_t)rec * g_bsz, buf, g_bsz);
    return 0;
}

/* A table offset of group 0 that leaves the group block: too large, so large
** that offset plus length wraps, one byte past the last place the table fits,
** and inside the header.  Each is reported, nothing is written by CHECK, and
** REPAIR rebuilds the group.  Without the check the passes reach outside their
** buffers (run the test under AddressSanitizer to see that). */
static void
offset_cases(const char *image)
{
    static const struct { const char *name; unsigned off; } word[] = {
        { "cg_btotoff",   84U },
        { "cg_boff",      88U },
        { "cg_iusedoff",  92U },
        { "cg_freeoff",   96U },
    };
    const unsigned char *sb = g_img + 8192;
    unsigned cgsize = be32(sb + 160), cpg = be32(sb + 180);
    unsigned need[4];
    unsigned i, j;
    char     what[120];

    need[0] = 4U * cpg;
    need[1] = 2U * cpg * be32(sb + 1360);
    need[2] = (g_geo.ipg + 7U) / 8U;
    need[3] = (g_geo.fpg + 7U) / 8U;
    CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the undamaged image is clean");
    snapshot();
    for (i = 0; i < 4U; i++) {
        const unsigned val[] = {
            0x00100000U, 0xFFFFFFF0U, 0xFFFFFFFFU, cgsize - need[i] + 1U,
            0U, 4U, 167U
        };

        for (j = 0; j < sizeof val / sizeof val[0]; j++) {
            set32(cgp(0) + word[i].off, val[j]);
            snprintf(what, sizeof what, "%s, %s 0x%08x, CHECK: RC 8", image,
                     word[i].name, val[j]);
            CHECK_EQ(run(0, 0), UFSFSCK_RC_LEFT, what);
            CHECK(g_res.found == 1U && g_res.kind[UFSFSCK_K_HDR] == 1U
                  && said("UFSFSC200W GROUP 0: GROUP BLOCK TABLES OUTSIDE THE "
                          "GROUP BLOCK"), "one finding, the group block");
            CHECK(g_writes == 0, "CHECK writes nothing");
            snprintf(what, sizeof what, "%s, %s 0x%08x, REPAIR: RC 4", image,
                     word[i].name, val[j]);
            CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_FIXED, what);
            CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, "the next check is clean");
            restore();
        }
    }

    /* 2 * cpg * nrpos wraps to 0: not a disk REPAIR writes to */
    set32(g_img + 8192 + 1360, 0x80000000U);
    snprintf(what, sizeof what, "%s, fs_nrpos 0x80000000, CHECK: RC 8", image);
    CHECK_EQ(run(0, 0), UFSFSCK_RC_LEFT, what);
    CHECK(said("UFSFSC200W GROUP 0: GROUP BLOCK TABLES OUTSIDE THE GROUP BLOCK"),
          "the group block is reported");
    CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_LEFT, "REPAIR: RC 8");
    CHECK(said("UFSFSC151W") && g_writes == 0, "check only, nothing written");
    restore();
}

static void
offset_suite(void)
{
    UFSFMT_F2    g;
    UFSFMT_F2_IO io = { fmt_read, fmt_write, NULL };

    printf("  group table offsets outside the group block\n");
    /* as makefs writes it: the tables of the free blocks are not used */
    CHECK(load_gz("ufs1-wtest.img.gz", &g_img, &g_nrec), "the image loads");
    read_geo();
    offset_cases("makefs");
    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;

    /* as UFSFMT writes it: they are */
    g_nrec = 16U * 1048576U / BSZ;      /* 16 MB */
    g_img  = (unsigned char *)calloc(g_nrec, BSZ);
    CHECK_EQ(ufsfmt_f2_geometry(&g, g_nrec, BSZ, 1024U, 16U, 8192U), 0,
             "the layout is accepted");
    CHECK_EQ(ufsfmt_f2_write(&g, &io, 1U, 0, 0), 0, "UFSFMT writes it");
    read_geo();
    offset_cases("UFSFMT");
    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;
}

/* superblock values whose sums and products wrap in 32 bits: the geometry is
** refused with its own message, before anything is sized or written */
static void
wrap_suite(void)
{
    static const struct {
        const char *name;
        struct { unsigned off, val; } set[4];
    } bad[] = {
        /* (cssize + fsize - 1) / fsize wraps to 0 */
        { "fs_cssize 0xffffffff", { { 156U, 0xFFFFFFFFU } } },
        /* csaddr + the fragments of the summaries wraps to 0 */
        { "fs_csaddr 0xffffffff", { { 152U, 0xFFFFFFFFU } } },
        /* ncg * fpg and ncg * 16 are those of one group again */
        { "fs_ncg 0x10000001",    { { 44U, 0x10000001U } } },
        /* ncg * ipg does not fit 32 bits; all else adds up */
        { "fs_ncg * fs_ipg",      { { 44U, 200000U }, { 36U, 200000U * 8192U },
                                    { 156U, 200000U * 16U },
                                    { 184U, 32736U } } },
    };
    unsigned i, j;
    char     what[120];

    printf("  superblock values that wrap\n");
    CHECK(load_gz("ufs1-wtest.img.gz", &g_img, &g_nrec), "the image loads");
    read_geo();
    snapshot();
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        for (j = 0; j < 4U && bad[i].set[j].off; j++)
            set32(g_img + 8192 + bad[i].set[j].off, bad[i].set[j].val);
        snprintf(what, sizeof what, "%s, CHECK: RC 12", bad[i].name);
        CHECK_EQ(run(0, 0), UFSFSCK_RC_FATAL, what);
        CHECK(said("UFSFSC150E THE GEOMETRY"), "it is the geometry");
        snprintf(what, sizeof what, "%s, REPAIR: RC 12", bad[i].name);
        CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_FATAL, what);
        CHECK(said("UFSFSC150E THE GEOMETRY") && g_writes == 0,
              "it is the geometry, nothing written");
        restore();
    }
    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;
}

/* ============================================================
** A disk whose group layout does not add up (ufsd#510).  Every case runs as
** the job step calls the checker, with the number of records unknown, and
** with the number known.
** ============================================================ */
typedef struct change {
    const char *name;
    struct { unsigned off, val; } set[2];   /* fields of the superblock */
} CHANGE;

static void
apply(const CHANGE *c)
{
    for (unsigned j = 0; j < 2U && c->set[j].off; j++)
        set32(g_img + 8192 + c->set[j].off, c->set[j].val);
}

/* CHECK and REPAIR end with rc, write nothing, say id */
static void
untouched(const char *name, unsigned rc_check, unsigned rc_repair,
          const char *id)
{
    unsigned char *copy = (unsigned char *)malloc(img_bytes());
    char           what[160];

    memcpy(copy, g_img, img_bytes());
    for (g_nrec_unknown = 0U; g_nrec_unknown < 2U; g_nrec_unknown++) {
        const char *how = g_nrec_unknown ? "records unknown" : "records known";

        snprintf(what, sizeof what, "%s, %s, CHECK: RC %u", name, how, rc_check);
        CHECK_EQ((unsigned)run(0, 0), rc_check, what);
        snprintf(what, sizeof what, "%s, %s, REPAIR: RC %u", name, how,
                 rc_repair);
        CHECK_EQ((unsigned)run(UFSFSCK_REPAIR, 0), rc_repair, what);
        snprintf(what, sizeof what, "%s, %s: nothing written, %s said", name,
                 how, id);
        CHECK(g_writes == 0 && memcmp(copy, g_img, img_bytes()) == 0
              && said(id), what);
        snprintf(what, sizeof what, "%s, %s: nothing reported as repaired",
                 name, how);
        CHECK_EQ(g_res.repaired, 0U, what);
    }
    g_nrec_unknown = 0U;
    free(copy);
}

static void
layout_load(const char *img)
{
    CHECK(load_gz(img, &g_img, &g_nrec), "the image loads");
    read_geo();
    snapshot();
}

static void
layout_free(void)
{
    free(g_img);
    free(g_orig);
    g_img = g_orig = NULL;
}

/* parts of a group out of order, or the summary area in the tables of a group:
** refused, the disk is not touched */
static void
order_suite(void)
{
    /* one group: sblkno 16, cblkno 24, iblkno 28, 44 fragments of inodes,
    ** dblkno 72 = csaddr, 8192 fragments */
    static const CHANGE one[] = {
        { "fs_cblkno 32, behind the inode table's start", { { 12U, 32U } } },
        { "fs_cblkno 28, on the inode table",             { { 12U, 28U } } },
        { "fs_cblkno 8, on the superblock",    { { 8U, 0U }, { 12U, 8U } } },
        { "fs_sblkno 24, on the group block",             { { 8U, 24U } } },
        { "fs_sblkno 23, the copy reaches into the group block",
                                                          { { 8U, 23U } } },
        { "fs_iblkno 64, the inodes reach into the data", { { 16U, 64U } } },
        { "fs_dblkno 68, inside the inode table",         { { 20U, 68U } } },
        { "fs_dblkno 4000, the summary area is before the data",
                                                          { { 20U, 4000U } } },
        { "fs_csaddr 64, inside the inode table",         { { 152U, 64U } } },
        { "fs_csaddr 71, the last fragment of the tables", { { 152U, 71U } } },
    };
    /* two groups of 24452 fragments, the second one 16508 long, dblkno 52 */
    static const CHANGE two[] = {
        { "fs_csaddr in the tables of group 1",   { { 152U, 24452U + 16U } } },
        { "fs_csaddr at the end of the tables of group 1",
                                                  { { 152U, 24452U + 51U } } },
        { "a shift that leaves group 1 by one block",
                                       { { 24U, 16460U }, { 28U, 0U } } },
        { "a shift that wraps 32 bits",
                                  { { 24U, 0xFFFFFFFCU }, { 28U, 0U } } },
    };
    unsigned i;

    printf("  group layout out of order\n");
    layout_load("ufs1-wtest.img.gz");
    for (i = 0; i < sizeof one / sizeof one[0]; i++) {
        apply(&one[i]);
        untouched(one[i].name, UFSFSCK_RC_FATAL, UFSFSCK_RC_FATAL,
                  "UFSFSC150E THE GEOMETRY");
        restore();
    }
    layout_free();
    layout_load("ufs1-wmulti.img.gz");
    for (i = 0; i < sizeof two / sizeof two[0]; i++) {
        apply(&two[i]);
        untouched(two[i].name, UFSFSCK_RC_FATAL, UFSFSCK_RC_FATAL,
                  "UFSFSC150E THE GEOMETRY");
        restore();
    }
    layout_free();
}

/* a shifted group is in order but is no layout UFSD, UFSFMT or makefs write:
** checked, not repaired */
static void
shift_suite(void)
{
    static const CHANGE two[] = {
        { "fs_old_cgoffset 4000, fs_old_cgmask 0",
                                        { { 24U, 4000U }, { 28U, 0U } } },
        { "a shift that just fits group 1",
                                       { { 24U, 16456U }, { 28U, 0U } } },
    };
    unsigned i;

    printf("  shifted groups\n");
    layout_load("ufs1-wmulti.img.gz");
    for (i = 0; i < sizeof two / sizeof two[0]; i++) {
        apply(&two[i]);
        untouched(two[i].name, UFSFSCK_RC_LEFT, UFSFSCK_RC_LEFT, "UFSFSC200W");
        CHECK(said("UFSFSC151W"), "and REPAIR says it checks only");
        restore();
    }
    layout_free();
}

/* the file system names more records than the data set has: refused before
** anything is written, also when the number of records is not known */
static void
size_suite(void)
{
    static const CHANGE two[] = {
        { "fs_old_size 45056, 1024 records too many", { { 36U, 45056U } } },
        { "fs_old_size 40964, one record too many",   { { 36U, 40964U } } },
    };
    unsigned i;

    printf("  a file system larger than the data set\n");
    layout_load("ufs1-wmulti.img.gz");
    for (i = 0; i < sizeof two / sizeof two[0]; i++) {
        apply(&two[i]);
        untouched(two[i].name, UFSFSCK_RC_FATAL, UFSFSCK_RC_FATAL,
                  "UFSFSC150E");
        restore();
    }
    g_nrec--;                               /* the data set is one short */
    untouched("a data set one record short", UFSFSCK_RC_FATAL,
              UFSFSCK_RC_FATAL, "UFSFSC150E");
    CHECK_EQ(run(0, 0), UFSFSCK_RC_FATAL, "records known: RC 12");
    CHECK(said("UFSFSC150E THE DATA SET HAS 10239 RECORDS"),
          "records known: the message gives both numbers");
    g_nrec_unknown = 1U;
    CHECK_EQ(run(0, 0), UFSFSCK_RC_FATAL, "records unknown: RC 12");
    CHECK(said("UFSFSC150E CANNOT READ RECORD 10239, THE LAST ONE"),
          "records unknown: the message names the record");
    g_nrec_unknown = 0U;
    g_nrec++;
    layout_free();
}

/* superblock values that do not agree with each other (ufsd#527): the groups
** would be looked for, or rebuilt, at the wrong place.  Checked, not
** repaired. */
static void
agree_suite(void)
{
    /* two groups of 24452 fragments: cpg 1, spc 48904, nspf 2; ipg 192,
    ** iblkno 28, dblkno 52; 40960 fragments, 4 to a block */
    static const CHANGE two[] = {
        { "fs_fpg 24448",                        { { 188U, 24448U } } },
        { "fs_fpg 24428",                        { { 188U, 24428U } } },
        { "fs_fpg 24204",                        { { 188U, 24204U } } },
        { "fs_fpg 23428",                        { { 188U, 23428U } } },
        { "fs_fpg 24456",                        { { 188U, 24456U } } },
        /* cpg * spc is fpg * nspf again when it wraps */
        { "fs_old_cpg 4, fs_old_spc 0x40002fc2",
                                  { { 180U, 4U }, { 172U, 0x40002FC2U } } },
        { "fs_ipg 160",                          { { 184U, 160U } } },
        { "fs_old_size 40961, no whole block",   { { 36U, 40961U } } },
        { "fs_old_size 40959, no whole block",   { { 36U, 40959U } } },
    };
    static const CHANGE one[] = {
        { "fs_ipg 320",                          { { 184U, 320U } } },
    };
    unsigned i;

    printf("  superblock values that do not agree\n");
    layout_load("ufs1-wmulti.img.gz");
    for (i = 0; i < sizeof two / sizeof two[0]; i++) {
        apply(&two[i]);
        untouched(two[i].name, UFSFSCK_RC_LEFT, UFSFSCK_RC_LEFT,
                  "UFSFSC151W");
        restore();
    }
    /* the summary area in the part of a block: its record is not there */
    set32(g_img + 8192 + 36, 40963U);
    set32(g_img + 8192 + 152, 40960U);
    untouched("fs_old_size 40963, the summary area behind the last block",
              UFSFSCK_RC_FATAL, UFSFSCK_RC_FATAL,
              "UFSFSC150E READ OR WRITE OF RECORD 10240");
    restore();
    layout_free();
    layout_load("ufs1-wtest.img.gz");
    for (i = 0; i < sizeof one / sizeof one[0]; i++) {
        apply(&one[i]);
        untouched(one[i].name, UFSFSCK_RC_LEFT, UFSFSCK_RC_LEFT,
                  "UFSFSC151W");
        restore();
    }
    layout_free();
}

/* BDAM takes a block number of 3 bytes: a file system of more records than
** that addresses is refused before any of them is read */
static void
addressable_suite(void)
{
    /* 2745 groups of 24452 fragments, their summaries at 52 */
    static const CHANGE over = {
        "16777217 records", { { 36U, 16777217U * 4U }, { 44U, 2745U } }
    };
    static const CHANGE most = {
        "16777216 records", { { 36U, 16777216U * 4U }, { 44U, 2745U } }
    };

    printf("  more records than a block number of 3 bytes\n");
    layout_load("ufs1-wmulti.img.gz");
    apply(&over);
    set32(g_img + 8192 + 156, 2745U * 16U);
    untouched(over.name, UFSFSCK_RC_FATAL, UFSFSCK_RC_FATAL,
              "UFSFSC150E THE FILE SYSTEM HAS 16777217 RECORDS");
    restore();
    apply(&most);
    set32(g_img + 8192 + 156, 2745U * 16U);
    g_nrec_unknown = 1U;
    CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_FATAL,
             "16777216 records: RC 12, the data set is too small");
    CHECK(said("UFSFSC150E CANNOT READ RECORD 16777215, THE LAST ONE")
          && g_writes == 0, "16777216 records are not over the limit");
    g_nrec_unknown = 0U;
    restore();
    layout_free();
}

/* two tables of a group block that share bytes: reported, rebuilt */
static void
overlap_suite(void)
{
    /* makefs: btot 168 (4 bytes), boff 172 (2), iused 174 (44), free 218 */
    static const struct { const char *name; unsigned off, val; } bad[] = {
        { "cg_freeoff 210, on the inode map",      96U, 210U },
        { "cg_freeoff 217, one byte on the inode map", 96U, 217U },
        { "cg_freeoff 174, the inode map itself",  96U, 174U },
        { "cg_iusedoff 173, one byte on cg_b",     92U, 173U },
        { "cg_iusedoff 1000, on the fragment map", 92U, 1000U },
        { "cg_boff 171, one byte on cg_btot",      88U, 171U },
        { "cg_btotoff 171, on cg_b and the inode map", 84U, 171U },
    };
    unsigned i;
    char     what[160];

    printf("  tables of a group block that overlap\n");
    layout_load("ufs1-wtest.img.gz");
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        for (g_nrec_unknown = 0U; g_nrec_unknown < 2U; g_nrec_unknown++) {
            const char *how = g_nrec_unknown ? "records unknown"
                                             : "records known";

            set32(cgp(0) + bad[i].off, bad[i].val);
            snprintf(what, sizeof what, "%s, %s, CHECK: RC 8", bad[i].name,
                     how);
            CHECK_EQ(run(0, 0), UFSFSCK_RC_LEFT, what);
            CHECK(g_writes == 0 && g_res.found == 1U
                  && g_res.kind[UFSFSCK_K_HDR] == 1U
                  && said("UFSFSC200W GROUP 0: GROUP BLOCK TABLES OVERLAP"),
                  "one finding, the group block; nothing written");
            snprintf(what, sizeof what, "%s, %s, REPAIR: RC 4", bad[i].name,
                     how);
            CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_FIXED, what);
            snprintf(what, sizeof what, "%s, %s: the next CHECK is clean",
                     bad[i].name, how);
            CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, what);
            restore();
        }
        g_nrec_unknown = 0U;
    }
    layout_free();
}

/* a summary area that lies in the data of a file: the file is not written */
static void
summary_in_file_suite(void)
{
    unsigned f, fsize;

    printf("  summary area in the data of a file\n");
    layout_load("ufs1-wtest.img.gz");
    fsize = g_geo.fsize;
    f = db(lookup("hello.txt"), 0);
    CHECK(f > 72U, "the file has a fragment in the data area");
    set32(g_img + 8192 + 152, f);
    for (g_nrec_unknown = 0U; g_nrec_unknown < 2U; g_nrec_unknown++) {
        CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_LEFT,
                 "REPAIR: RC 8, the fragment is claimed twice");
        CHECK(memcmp(fragp(f), g_orig + (size_t)f * fsize, fsize) == 0,
              "REPAIR does not write the summary into the file");
        CHECK_EQ(run(0, 0), UFSFSCK_RC_LEFT, "and the next CHECK says so too");
    }
    g_nrec_unknown = 0U;
    layout_free();
}

/* fs_maxsymlen above the 60 bytes of the pointer words (ufsd#541): a link
** kept in a block is not taken for one kept in the inode.  The server uses no
** more than 60, so CHECK and REPAIR answer as with the right value and only the
** damaged field stays as it is. */
static void
maxsymlen_suite(const char *img)
{
    static const unsigned bad[] = { 200U, 0xFFFFFFFFU };
    unsigned char *sb;
    unsigned       slow, good, f, g, i;
    char           what[160];

    printf("  fs_maxsymlen too large, %s\n", img);
    layout_load(img);
    sb = g_img + 8192;
    good = be32(sb + 1320);
    CHECK_EQ(good, 60U, "the image has fs_maxsymlen 60");
    slow = lookup("link-slow");
    CHECK(slow != 0U && be32(ip(slow) + 12) > 60U && db(slow, 0) != 0U,
          "the image has a symbolic link kept in a block");
    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        set32(sb + 1320, bad[i]);
        snprintf(what, sizeof what, "fs_maxsymlen 0x%08x, CHECK: RC 0", bad[i]);
        CHECK_EQ(run(0, 0), UFSFSCK_RC_CLEAN, what);
        snprintf(what, sizeof what, "fs_maxsymlen 0x%08x, REPAIR: RC 0", bad[i]);
        CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_CLEAN, what);
        CHECK_EQ(g_writes, 0U, "REPAIR writes nothing");
        set32(sb + 1320, good);
        snprintf(what, sizeof what, "fs_maxsymlen 0x%08x: the disk is as it was",
                 bad[i]);
        CHECK(memcmp(g_img, g_orig, img_bytes()) == 0, what);
        restore();

        /* with something to repair: a free fragment marked in use */
        f = free_block();
        CHECK(f != 0U, "the image has a free block");
        g = f / g_geo.fpg;
        fmap(g)[(f % g_geo.fpg + 1U) >> 3] &=
            (unsigned char)~(1U << ((f % g_geo.fpg + 1U) & 7));
        set32(sb + 1320, bad[i]);
        snprintf(what, sizeof what, "fs_maxsymlen 0x%08x and a lost fragment, "
                 "REPAIR: RC 4", bad[i]);
        CHECK_EQ(run(UFSFSCK_REPAIR, 0), UFSFSCK_RC_FIXED, what);
        set32(sb + 1320, good);
        snprintf(what, sizeof what, "fs_maxsymlen 0x%08x: repaired to the byte",
                 bad[i]);
        CHECK(memcmp(g_img, g_orig, img_bytes()) == 0, what);
        restore();
    }
    layout_free();
}

typedef struct vol {
    const char *name;
    unsigned    sixteenth_mb, bsize, fsize, group_mb, nbpi;
} VOL;

static void
formatted(const VOL *v)
{
    UFSFMT_F2    g;
    UFSFMT_F2_IO io = { fmt_read, fmt_write, NULL };
    char         what[100];
    int          rc;

    g_bsz  = v->bsize;
    g_nrec = (unsigned)((unsigned long long)v->sixteenth_mb * 65536ULL / v->bsize);
    g_img  = (unsigned char *)calloc(g_nrec, g_bsz);
    rc = ufsfmt_f2_geometry(&g, g_nrec, v->bsize, v->fsize, v->group_mb, v->nbpi);
    CHECK_EQ(rc, 0, "the layout is accepted");
    CHECK_EQ(ufsfmt_f2_write(&g, &io, 1U, 0, 0), 0, "UFSFMT writes it");
    snprintf(what, sizeof what, "%s: UFSFMT's image is clean", v->name);
    rc = ufsfsck_run(&g_io, 0, g_bsz, 0, 0, msgfn, NULL, &g_res);
    CHECK_EQ(rc, UFSFSCK_RC_CLEAN, what);
    rc = ufsfsck_run(&g_io, 0, g_bsz, UFSFSCK_REPAIR, 0, msgfn, NULL, &g_res);
    CHECK_EQ(rc, UFSFSCK_RC_CLEAN, "REPAIR on it changes nothing");
    /* the least work area: the same answer, in as many passes as it takes */
    rc = ufsfsck_run(&g_io, 0, g_bsz, 0, UFSFSCK_WORK_MIN, msgfn, NULL, &g_res);
    if (g.fpg > UFSFSCK_WORK_MIN * 8U) {
        CHECK_EQ(rc, UFSFSCK_RC_FATAL, "a group larger than the work area is refused");
    } else {
        unsigned total = g.ncg * g.ipg;
        unsigned win = ((UFSFSCK_WORK_MIN * 8U) / 17U) & ~7U;
        unsigned gpw = (UFSFSCK_WORK_MIN * 8U) / g.fpg;

        if (win > total) win = total;
        if (gpw > g.ncg) gpw = g.ncg;
        CHECK_EQ(rc, UFSFSCK_RC_CLEAN, "and clean with a work area of 4096 bytes");
        CHECK_EQ(g_res.pass_links, (total + win - 1U) / win, "in one pass for each window of inodes");
        CHECK_EQ(g_res.pass_blocks, (g.ncg + gpw - 1U) / gpw, "and one for each window of groups");
    }
    free(g_img);
    g_img = NULL;
    g_bsz = BSZ;
}

/* The work area the statement WORK accepts (src/ufsfsck.c) is the one the
** checker takes: the help text names it, and a smaller one is refused. */
static void
work_range_suite(void)
{
    static char src[65536];
    char        want[64];
    FILE       *f = fopen("src/ufsfsck.c", "r");
    size_t      n = f ? fread(src, 1U, sizeof src - 1U, f) : 0U;

    if (f) fclose(f);
    src[n] = '\0';
    CHECK(n > 0U && n < sizeof src - 1U, "the source of the job step is read");

    snprintf(want, sizeof want, "\"WORK     %u-%u (KB) ", UFSFSCK_WORK_MIN / 1024U,
             UFSFSCK_WORK_MAX / 1024U);
    CHECK(strstr(src, want) != NULL, "the help text names the work area the checker takes");
    CHECK(strstr(src, "UFSFSC014W") == NULL, "a job without SYSIN issues no warning (none is coded)");
    CHECK(strstr(src, "MIKEG1") == NULL, "the example job names no personal data set");

    g_nrec = 0U;
    g_bsz = BSZ;
    CHECK_EQ(run(0, UFSFSCK_WORK_MIN - 1024U), UFSFSCK_RC_FATAL,
             "a work area below the least is refused: RC 12");
    CHECK(said("UFSFSC150E"), "and the report says so");
    CHECK_EQ(run(0, UFSFSCK_WORK_MAX + 1024U), UFSFSCK_RC_FATAL,
             "a work area above the most is refused: RC 12");
}

int
main(void)
{
    static const VOL vols[] = {
        { "f2-1m",      16U * 1U,    4096U, 1024U, 16U, 8192U },
        { "f2-16m",     16U * 16U,   4096U, 1024U, 16U, 8192U },
        { "f2-33m",     16U * 33U,   4096U, 1024U, 16U, 8192U },
        { "f2-100m",    16U * 100U,  4096U, 1024U, 16U, 8192U },
        { "f2-frag512", 16U * 40U,   4096U, 512U,  8U,  8192U },
        { "f2-frag2k",  16U * 40U,   4096U, 2048U, 16U, 8192U },
        { "f2-frag4k",  16U * 40U,   4096U, 4096U, 16U, 8192U },
        { "f2-g8",      16U * 40U,   4096U, 1024U, 8U,  8192U },
        { "f2-g20",     16U * 50U,   4096U, 1024U, 20U, 8192U },
        { "f2-ino4k",   16U * 40U,   4096U, 1024U, 16U, 4096U },
        { "f2-ino1280", 16U * 40U,   4096U, 1024U, 16U, 1280U },
        { "f2-b8k",     16U * 40U,   8192U, 1024U, 16U, 8192U },
        { "f2-b8k-f4k", 16U * 40U,   8192U, 4096U, 32U, 8192U },
    };

    printf("TSTUFSCK: UFSFSCK checks and repairs format 2\n");
    for (unsigned i = 0; i < sizeof vols / sizeof vols[0]; i++)
        formatted(&vols[i]);
    damage_suite("ufs1-wtest.img.gz", 0);
    damage_suite("ufs1-wmulti.img.gz", 1);
    cluster_suite();
    geometry_suite();
    wrap_suite();
    offset_suite();
    order_suite();
    shift_suite();
    size_suite();
    agree_suite();
    addressable_suite();
    overlap_suite();
    summary_in_file_suite();
    maxsymlen_suite("ufs1-wtest.img.gz");
    maxsymlen_suite("ufs1-wmulti.img.gz");
    work_range_suite();
    return mbt_test_summary("TSTUFSCK");
}
