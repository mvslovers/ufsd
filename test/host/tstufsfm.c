/* TSTUFSFM.C - UFSFMT writes format 2 (plan-2.0 step B.5, ufsd#237)
**
** Host-only.  src/ufsfmtf.c formats RAM volumes of several sizes and layouts;
** each is checked three ways:
**
**   structure  an audit of the image that shares no code with the writer: the
**              superblock fields, every group block (its bitmaps counted
**              against its own counters, the summary area and the totals of
**              the superblock), the root inode and the root directory, and
**              that nothing else on the disk was written
**   mount      UFSD's own reader (src/ufsd#u1.c through ufsdfs.h) mounts the
**              volume, lists "." and ".." and nothing else in the root, and
**              reports the free counts of the superblock
**   geometry   the refusals: a block size, a fragment size or a group size
**              that does not fit is refused and nothing is written
**   etc        a root with /etc/passwd and /etc/group (ufsfmt_f2_write_etc,
**              #288): the audit follows the three inodes and their fragments,
**              UFSD lists /etc and reads both files, and the identity reader
**              (src/ufsd#idr.c) maps the users the text names
**
** With UFSFM_DUMP=dir in the environment every volume is also written to
** dir/NAME.img, for fsck_ffs and Linux (tools/check-format2.sh); the names are
** this compiler's characters, ASCII on the host, which is what those tools
** expect.  On MVS the same source writes the EBCDIC ones UFSD reads.
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsfmt.h"
#include "ufsfmtf.h"
#include "ufsdidn.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define MAXBSZ     8192U

static unsigned char *g_img;
static unsigned       g_nrec;
static unsigned       g_bsz;
static unsigned       g_writes;
static unsigned       g_failat;     /* fail the Nth write (0: never)       */
static unsigned       g_readfail;   /* fail every read (0: no)             */
static UFSD_DISK      g_disk;

/* ============================================================
** The block device, below the reader, and the callbacks of the writer
** ============================================================ */
int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= g_nrec) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * g_bsz, g_bsz);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk; (void)sector; (void)buf;
    return UFSD_RC_IO;
}

void wtof(const char *text, ...) { (void)text; }
void mtime64(mtime64_t *t) { memset(t, 0, sizeof *t); }      /* ufsd#dir.c */

/* what ufsd#sym.c calls in ufsd#fil.c; the test resolves paths only */
int  ufsd_req_string_ok(const UFSREQ *req, unsigned off) { (void)req; (void)off; return 0; }
int  ufsd_check_write(UFSD_DISK *d, UFSD_SESSION *s) { (void)d; (void)s; return UFSD_RC_OK; }
void ufsd_stamp(UFSD_DINODE *dino) { (void)dino; }
int  ufsd_inode_release(UFSD_DISK *d, unsigned ino) { (void)d; (void)ino; return UFSD_RC_OK; }

/* what ufsd#dir.c calls in ufsd#nam.c; the test creates no directory */
int  ufsd_nam_dir_nlink(UFSD_DISK *d, unsigned ino, int delta) { (void)d; (void)ino; (void)delta; return UFSD_RC_OK; }

static int
io_read(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    if (g_readfail || rec >= g_nrec) return 1;
    memcpy(buf, g_img + (size_t)rec * g_bsz, g_bsz);
    return 0;
}

static int
io_write(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    g_writes++;
    if (g_failat && g_writes == g_failat) return 1;
    if (rec >= g_nrec) return 1;
    memcpy(g_img + (size_t)rec * g_bsz, buf, g_bsz);
    return 0;
}

static const UFSFMT_F2_IO g_io = { io_read, io_write, NULL };

/* ============================================================
** The audit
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

/* the bytes of a fragment address of the image */
static const unsigned char *
at(const UFSFMT_F2 *g, unsigned frag)
{
    return g_img + (size_t)(frag / g->frag) * g->bsize
           + (size_t)(frag % g->frag) * g->fsize;
}

static int
bit(const unsigned char *map, unsigned i)
{
    return (map[i >> 3] >> (i & 7U)) & 1;
}

static unsigned g_problems;

/* the /etc of the volume being checked: NULL for the root of step B */
static const UFSFMT_F2_ETC *g_etc;
static char           g_passwd[UFSFMT_F2_ETC_MAX];
static char           g_group[UFSFMT_F2_ETC_MAX];
static UFSFMT_F2_ETC  g_etcbuf;

#define AUDIT(cond, what) \
    do { if (!(cond)) { g_problems++; printf("  AUDIT: %s\n", what); } } while (0)

/* what the group block says of itself */
static void
audit_cg_header(const UFSFMT_F2 *g, unsigned cgx, const unsigned char *cg)
{
    unsigned ndblk = g->size - cgx * g->fpg;

    if (ndblk > g->fpg) ndblk = g->fpg;
    AUDIT(be32(cg + 4U) == 0x090255U, "cg magic");
    AUDIT(be32(cg + 12U) == cgx, "cg number");
    AUDIT(be32(cg + 20U) == ndblk, "cg_ndblk");
    AUDIT(be16(cg + 18U) == g->ipg, "cg_niblk");
    AUDIT(be16(cg + 16U) == (cgx == g->ncg - 1U ? g->ncyl % g->cpg : g->cpg),
          "cg_ncyl");
}

/* the free whole blocks, free fragments and runs of the fragment map, counted */
typedef struct freecount FREECOUNT;
struct freecount {
    unsigned nbfree;
    unsigned nffree;
    unsigned runs[9];
};

static void
count_block(const UFSFMT_F2 *g, const unsigned char *map, unsigned blk,
            FREECOUNT *fc)
{
    unsigned nf = 0;
    unsigned k = 0;

    for (unsigned j = 0; j < g->frag; j++) nf += (unsigned)bit(map, blk + j);
    if (nf == g->frag) {
        fc->nbfree++;
        return;
    }
    fc->nffree += nf;
    while (k < g->frag) {
        unsigned r = 0;

        while (k + r < g->frag && bit(map, blk + k + r)) r++;
        if (r != 0U) fc->runs[r]++;
        k += r + (r == 0U ? 1U : 0U);
    }
}

static void
audit_free_counts(const UFSFMT_F2 *g, unsigned cgx, const unsigned char *cg,
                  unsigned *nifree_out)
{
    const unsigned char *map = cg + be32(cg + 96U);
    const unsigned char *inos = cg + be32(cg + 92U);
    const unsigned char *cs = at(g, g->csaddr) + cgx * 16U;
    unsigned ndblk = g->size - cgx * g->fpg;
    unsigned nifree = 0;
    unsigned sumt = 0;
    unsigned sumb = 0;
    FREECOUNT fc;

    if (ndblk > g->fpg) ndblk = g->fpg;
    memset(&fc, 0, sizeof fc);
    for (unsigned blk = 0; blk + g->frag <= ndblk; blk += g->frag)
        count_block(g, map, blk, &fc);
    for (unsigned i = 0; i < g->ipg; i++) nifree += (unsigned)!bit(inos, i);

    AUDIT(be32(cg + 28U) == fc.nbfree, "free blocks of the group block");
    AUDIT(be32(cg + 36U) == fc.nffree, "free fragments of the group block");
    AUDIT(be32(cg + 32U) == nifree, "free inodes of the group block");
    for (unsigned k = 1; k < g->frag; k++)
        AUDIT(be32(cg + 52U + 4U * k) == fc.runs[k], "free run counts");
    AUDIT(be32(cs) == be32(cg + 24U) && be32(cs + 4U) == fc.nbfree
          && be32(cs + 8U) == nifree && be32(cs + 12U) == fc.nffree,
          "the summary area says what the group says");

    /* the cylinder counters add up to the free blocks */
    for (unsigned cyl = 0; cyl < g->cpg; cyl++) {
        sumt += be32(cg + be32(cg + 84U) + 4U * cyl);
        sumb += be16(cg + be32(cg + 88U) + 2U * cyl);
    }
    AUDIT(sumt == fc.nbfree && sumb == fc.nbfree, "free blocks per cylinder");
    *nifree_out = nifree;
}

/* what must not be free: group 0 below its data area, the summary area and
** the root fragment; in every other group from its superblock copy to its
** data area; and what must: the fragments in front of the copy */
static void
audit_reserved(const UFSFMT_F2 *g, unsigned cgx, const unsigned char *cg)
{
    const unsigned char *map = cg + be32(cg + 96U);
    const unsigned char *inos = cg + be32(cg + 92U);

    if (cgx == 0U) {
        unsigned fixed = g_etc ? 4U : 1U;     /* root, /etc, passwd, group */

        for (unsigned i = 0; i < g->dblkno + g->cssize / g->fsize + fixed; i++)
            AUDIT(!bit(map, i), "a table or the summary area is marked free");
        if (g_etc) {
            AUDIT((inos[0] & 0x3FU) == 0x3FU && !bit(inos, 6),
                  "inodes 0 to 5 in use, 6 not");
            AUDIT(be32(cg + 24U) == 2U, "two directories");
            AUDIT(be32(cg + 32U) == g->ipg - 6U, "six inodes used");
            return;
        }
        AUDIT((inos[0] & 7U) == 7U, "inodes 0 to 2 in use");
        AUDIT(be32(cg + 24U) == 1U, "one directory");
        AUDIT(be32(cg + 32U) == g->ipg - 3U, "three inodes used");
        return;
    }
    for (unsigned i = 0; i < g->sblkno; i += g->frag)
        AUDIT(bit(map, i), "fragments before the superblock copy are data");
    for (unsigned i = g->sblkno; i < g->dblkno; i++)
        AUDIT(!bit(map, i), "a table is marked free");
    AUDIT(be32(cg + 24U) == 0U, "no directory");
}

/* the copy of the superblock is the superblock but for the totals */
static void
audit_copy(const UFSFMT_F2 *g, unsigned cgx)
{
    const unsigned char *copy = at(g, cgx * g->fpg + g->sblkno);
    const unsigned char *prim = g_img + 8192U;

    AUDIT(memcmp(copy, prim, 192U) == 0
          && memcmp(copy + 208U, prim + 208U, g->sbsize - 208U) == 0,
          "a copy of the superblock equals the superblock but for the totals");
    AUDIT(be32(copy + 192U) == 0U && be32(copy + 196U) == 0U
          && be32(copy + 200U) == 0U && be32(copy + 204U) == 0U,
          "a copy carries no totals");
}

static void
audit_group(const UFSFMT_F2 *g, unsigned cgx, unsigned *tot)
{
    const unsigned char *cg = at(g, cgx * g->fpg + g->cblkno);
    unsigned nifree = 0;

    audit_cg_header(g, cgx, cg);
    audit_free_counts(g, cgx, cg, &nifree);
    audit_reserved(g, cgx, cg);
    audit_copy(g, cgx);

    tot[0] += be32(cg + 24U);
    tot[1] += be32(cg + 28U);
    tot[2] += nifree;
    tot[3] += be32(cg + 36U);
}

/* /etc: inodes 3 (the directory), 4 (passwd) and 5 (group), each one
** fragment, and the bytes of the two files */
static void
audit_etc(const UFSFMT_F2 *g, unsigned uid, unsigned gid)
{
    const unsigned char *ino;
    const unsigned char *dir;
    const char *text[2];
    unsigned i;

    text[0] = g_etc->passwd;
    text[1] = g_etc->group;

    ino = at(g, g->iblkno) + 3U * 128U;
    AUDIT(be16(ino) == (0040000U | 0755U) && be16(ino + 2U) == 2U
          && be32(ino + 12U) == 512U && be32(ino + 40U) == g->root_frag + 1U
          && be32(ino + 104U) == g->fsize / 512U
          && be32(ino + 112U) == uid && be32(ino + 116U) == gid,
          "/etc is a directory of one fragment, owned like the root");
    dir = at(g, g->root_frag + 1U);
    AUDIT(be32(dir) == 3U && be16(dir + 4U) == 12U && dir[7] == 1U
          && be32(dir + 12U) == 2U && be16(dir + 16U) == 12U && dir[19] == 2U,
          "/etc has . and ..");
    AUDIT(be32(dir + 24U) == 4U && be16(dir + 28U) == 16U && dir[30] == 8U
          && dir[31] == 6U && memcmp(dir + 32U, "passwd", 6) == 0,
          "/etc has passwd (inode 4, a file)");
    AUDIT(be32(dir + 40U) == 5U && be16(dir + 44U) == 512U - 40U && dir[46] == 8U
          && dir[47] == 5U && memcmp(dir + 48U, "group", 5) == 0,
          "/etc has group (inode 5, a file), to the end of the chunk");
    for (i = 0; i < 2U; i++) {
        unsigned len = (unsigned)strlen(text[i]);

        ino = at(g, g->iblkno) + (4U + i) * 128U;
        AUDIT(be16(ino) == (0100000U | 0644U) && be16(ino + 2U) == 1U
              && be32(ino + 12U) == len
              && be32(ino + 40U) == g->root_frag + 2U + i
              && be32(ino + 104U) == g->fsize / 512U
              && be32(ino + 112U) == uid && be32(ino + 116U) == gid,
              "a file of /etc: mode 0644, one link, one fragment");
        AUDIT(memcmp(at(g, g->root_frag + 2U + i), text[i], len) == 0,
              "its bytes are the text");
    }
}

static void
audit_image(const UFSFMT_F2 *g, unsigned uid, unsigned gid)
{
    const unsigned char *sb = g_img + 8192U;
    unsigned tot[4] = { 0, 0, 0, 0 };
    const unsigned char *ino;
    const unsigned char *dir;

    AUDIT(be32(sb + 1372U) == 0x00011954U, "magic at byte 9564");
    AUDIT(be32(sb + 48U) == g->bsize && be32(sb + 52U) == g->fsize
          && be32(sb + 56U) == g->frag, "block, fragment, fragments per block");
    AUDIT(be32(sb + 44U) == g->ncg && be32(sb + 184U) == g->ipg
          && be32(sb + 188U) == g->fpg && be32(sb + 180U) == g->cpg,
          "groups, inodes and fragments per group");
    AUDIT(be32(sb + 36U) == g->size && be32(sb + 40U) == g->dsize, "sizes");
    AUDIT(be32(sb + 1324U) == 2U, "4.4BSD inodes");
    {
        unsigned long long n = g->bsize / 4U;
        unsigned long long mx = (unsigned long long)g->bsize
                                * (12ULL + n + n * n + n * n * n) - 1ULL;
        AUDIT(((unsigned long long)be32(sb + 1328U) << 32 | be32(sb + 1332U))
              == mx, "maximum file size");
    }
    AUDIT(sb[209] == 1U, "clean");
    AUDIT(be32(sb + 1336U) == 0U && be32(sb + 1340U) == g->bsize - 1U
          && be32(sb + 1344U) == 0U && be32(sb + 1348U) == g->fsize - 1U,
          "block and fragment masks");

    for (unsigned cgx = 0; cgx < g->ncg; cgx++) audit_group(g, cgx, tot);
    AUDIT(be32(sb + 192U) == tot[0] && be32(sb + 196U) == tot[1]
          && be32(sb + 200U) == tot[2] && be32(sb + 204U) == tot[3],
          "the totals of the superblock are the sum of the groups");
    AUDIT(g->ndir == tot[0] && g->nbfree == tot[1] && g->nifree == tot[2]
          && g->nffree == tot[3], "the totals the writer reports");

    /* the root: inode 2, a directory of 512 bytes in one fragment */
    ino = at(g, g->iblkno) + 2U * 128U;
    AUDIT(be16(ino) == (0040000U | 0755U), "root mode drwxr-xr-x");
    AUDIT(be16(ino + 2U) == (g_etc ? 3U : 2U), "root link count");
    AUDIT(be32(ino + 12U) == 512U, "root size");
    AUDIT(be32(ino + 40U) == g->root_frag, "root block");
    AUDIT(be32(ino + 104U) == g->fsize / 512U, "root blocks in sectors");
    AUDIT(be32(ino + 112U) == uid && be32(ino + 116U) == gid, "root owner");
    AUDIT(be32(ino + 16U) == be32(sb + 32U), "root time is the format time");
    dir = at(g, g->root_frag);
    AUDIT(be32(dir) == 2U && be16(dir + 4U) == 12U && dir[6] == 4U
          && dir[7] == 1U && dir[8] == (unsigned char)'.', "entry .");
    AUDIT(be32(dir + 12U) == 2U && be16(dir + 16U) == (g_etc ? 12U : 500U)
          && dir[18] == 4U && dir[19] == 2U && dir[20] == (unsigned char)'.'
          && dir[21] == (unsigned char)'.', "entry ..");
    if (g_etc) audit_etc(g, uid, gid);

    /* the boot area is not touched, and the inode table has only the root */
    {
        unsigned i;
        int zero = 1;
        for (i = 0; i < 8192U; i++) if (g_img[i]) zero = 0;
        AUDIT(zero, "the boot area stays zero");
        zero = 1;
        for (i = 0; i < 128U * 2U; i++) if (at(g, g->iblkno)[i]) zero = 0;
        for (i = 128U * (g_etc ? 6U : 3U); i < g->inopb * 128U; i++)
            if (at(g, g->iblkno)[i]) zero = 0;
        AUDIT(zero, "inodes 0, 1 and the ones above the last used are zero");
    }
}

/* ============================================================
** The reader mounts it
** ============================================================ */
/* UFSD reads /etc through its own layers, and the reader of the identity
** tables maps what the text says */
static void
etc_check(const UFSFMT_F2 *g)
{
    static UFSD_STC stc;
    UFSD_IDINFO     info;
    UFSD_IDTAB     *t = NULL;
    UFSD_DINODE     di;
    unsigned        ino, uid, gid, grp[UFSD_ID_MAXGRP], ng;

    (void)g;
    CHECK(ufsd_fs_path_lookup(&g_disk, UFSD_ROOT_INO, "/etc/passwd", NULL, NULL,
                              &ino) == UFSD_RC_OK, "/etc/passwd is looked up");
    CHECK(ino == 4U, "/etc/passwd is inode 4");
    CHECK(ufsd_fs_ino_read(&g_disk, ino, &di) == UFSD_RC_OK
          && (di.mode & UFSD_IFMT) == UFSD_IFREG
          && di.filesize == (unsigned)strlen(g_passwd), "a regular file of the size of the text");
    CHECK(ufsd_fs_path_lookup(&g_disk, UFSD_ROOT_INO, "/etc/group", NULL, NULL,
                              &ino) == UFSD_RC_OK, "/etc/group is looked up");
    CHECK(ino == 5U, "/etc/group is inode 5");

    stc.disks[0] = &g_disk;
    stc.ndisks   = 1U;
    CHECK_EQ(ufsd_idr_load(&stc, &t, &info), UFSD_RC_OK, "the identity tables load from the disk");
    CHECK(t != NULL && info.skipped == 0U, "and every line is good");
    CHECK(ufsd_idn_user(t, "ROOT", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng) && uid == 0U && gid == 0U,
          "root is uid 0");
    CHECK(ufsd_idn_user(t, "nobody", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng)
          && uid == 65534U && gid == 65534U, "nobody is 65534");
    if (g_etcbuf.passwd != NULL && strstr(g_passwd, "HERC01:") != NULL) {
        CHECK(ufsd_idn_user(t, "herc01", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng)
              && uid == 1001U && gid == 100U, "the owner is the uid and gid the root has");
        CHECK(ng == 0U, "in no other group");
    }
    ufsd_idn_free(t);
}

/* A name that cannot fit: -1, no overrun, the line left out. */
static void
test_etc_toolong(void)
{
    static char big[400], pw[UFSFMT_F2_ETC_MAX], gr[UFSFMT_F2_ETC_MAX];

    printf("=== the /etc text refuses a line that does not fit\n");
    memset(big, 'A', sizeof big - 1U);
    CHECK_EQ(ufsfmt_f2_etc_text("HERC01", "STAFF", 1001U, 100U, pw, gr), 0, "fits");
    CHECK(strstr(pw, "HERC01:x:1001:100:HERC01:/:\n") != NULL, "the owner line");
    CHECK(ufsfmt_f2_etc_text(big, "STAFF", 1001U, 100U, pw, gr) != 0, "a long owner is refused");
    CHECK(strlen(pw) < UFSFMT_F2_ETC_MAX && strstr(pw, "AAAA") == NULL, "and its line is not there");
    CHECK(ufsfmt_f2_etc_text("HERC01", big, 1001U, 100U, pw, gr) != 0, "a long group is refused");
    CHECK(strlen(gr) < UFSFMT_F2_ETC_MAX, "and the group text ends");
}

static void
mount_check(const UFSFMT_F2 *g)
{
    UFSD_DINODE root;
    UFSD_DIRITEM item;
    unsigned pos = 0;
    unsigned n = 0;
    unsigned dots = 0;
    UFSD_FSSTAT st;
    int rc;

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = (int)g->bsize;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_RDONLY;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RO;
    strcpy(g_disk.mountpath, "/");
    CHECK(ufsd_fs_mount(&g_disk) == UFSD_RC_OK, "UFSD mounts the volume");
    CHECK(g_disk.f2 != NULL && g_disk.f2->contig == 0U,
          "nothing in it keeps UFSD from writing it (ufsd#524)");
    CHECK(ufsd_fs_size_check(&g_disk, "/data", UFSD_MOUNT_RW) == UFSD_RC_OK,
          "its last record is there (ufsd#553)");
    CHECK(ufsd_fs_ino_read(&g_disk, UFSD_ROOT_INO, &root) == UFSD_RC_OK
          && (root.mode & UFSD_IFMT) == UFSD_IFDIR, "inode 2 is a directory");
    while ((rc = ufsd_fs_dir_next(&g_disk, &root, &pos, &item)) == UFSD_RC_OK) {
        n++;
        if (strcmp(item.name, ".") == 0 || strcmp(item.name, "..") == 0)
            dots++;
    }
    if (g_etc == NULL) {
        CHECK(rc == UFSD_FS_END && n == 2U && dots == 2U,
              "the root lists \".\" and \"..\" and nothing else");
        CHECK(ufsd_fs_dir_isempty(&g_disk, UFSD_ROOT_INO) == 1, "it is empty");
    } else {
        CHECK(rc == UFSD_FS_END && n == 3U && dots == 2U,
              "the root lists \".\", \"..\" and etc");
        CHECK(ufsd_fs_dir_isempty(&g_disk, UFSD_ROOT_INO) == 0, "it is not empty");
        etc_check(g);
    }
    ufsd_fs_stat(&g_disk, &st);
    CHECK(st.bsize == g->bsize && st.bfree == g->nbfree
          && st.ifree == g->nifree
          && st.inodes == g->ipg * g->ncg - 2U
          && st.blocks == g->dsize / g->frag,
          "STATFS reports the totals");
    ufsd_f2_umount(&g_disk);
}

/* ============================================================
** One volume
** ============================================================ */
static void
dump_image(const char *name)
{
    const char *dir = getenv("UFSFM_DUMP");
    char  path[300];
    FILE *fp;

    if (!dir || !dir[0]) return;
    snprintf(path, sizeof path, "%s/%s.img", dir, name);
    fp = fopen(path, "wb");
    if (!fp) { printf("  cannot write %s\n", path); return; }
    fwrite(g_img, g_bsz, g_nrec, fp);
    fclose(fp);
}

/* one volume to format: size in sixteenths of a megabyte, so a disk can be
** "1.5 MB" */
typedef struct vol VOL;
struct vol {
    const char *name;
    unsigned    mb_x16;
    unsigned    bsize;
    unsigned    fsize;
    unsigned    group_mb;
    unsigned    nbpi;
    unsigned    uid;
    unsigned    gid;
    const char *owner;      /* non-NULL: the root gets /etc, for this owner and group */
    const char *group;
};

static void
volume(const VOL *v)
{
    UFSFMT_F2 g;
    int rc;
    char what[160];

    g_bsz  = v->bsize;
    g_nrec = (unsigned)((unsigned long)v->mb_x16 * (1048576UL / 16UL) / v->bsize);
    g_img  = (unsigned char *)calloc(g_nrec, v->bsize);
    g_writes = 0;
    g_problems = 0;

    printf("--- %s: %u records of %u, fragments of %u, groups of %u MB\n",
           v->name, g_nrec, v->bsize, v->fsize, v->group_mb);
    rc = ufsfmt_f2_geometry(&g, g_nrec, v->bsize, v->fsize, v->group_mb, v->nbpi);
    snprintf(what, sizeof what, "%s: the geometry is accepted", v->name);
    CHECK_EQ(rc, UFSFMT_F2_OK, what);
    if (rc != UFSFMT_F2_OK) { free(g_img); return; }
    printf("  %u groups of %u fragments, %u inodes each, group block %u, "
           "summary %u, data from fragment %u\n",
           g.ncg, g.fpg, g.ipg, g.cgsize, g.cssize, g.dblkno);

    g_etc = NULL;
    if (v->owner != NULL) {
        ufsfmt_f2_etc_text(v->owner, v->group, v->uid, v->gid, g_passwd, g_group);
        g_etcbuf.passwd = g_passwd;
        g_etcbuf.group  = g_group;
        g_etc = &g_etcbuf;
    }
    rc = ufsfmt_f2_write_etc(&g, &g_io, 1766000000U, v->uid, v->gid, g_etc);
    snprintf(what, sizeof what, "%s: the format is written", v->name);
    CHECK_EQ(rc, 0, what);
    if (rc == 0) {
        printf("  %u record writes\n", g_writes);
        audit_image(&g, v->uid, v->gid);
        snprintf(what, sizeof what, "%s: the audit finds nothing", v->name);
        CHECK_EQ(g_problems, 0U, what);
        mount_check(&g);
        dump_image(v->name);
    }
    free(g_img);
    g_img = NULL;
}

/* ============================================================
** Geometry: what is refused
** ============================================================ */
static void
test_geometry(void)
{
    UFSFMT_F2 g;

    printf("--- geometry\n");
    CHECK_EQ(ufsfmt_f2_geometry(NULL, 8192, 4096, 1024, 16, 8192),
             UFSFMT_F2_ARG, "no geometry to fill");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 2048, 512, 16, 8192),
             UFSFMT_F2_BSIZE, "a block of 2048 bytes is not format 2");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 16384, 4096, 16, 8192),
             UFSFMT_F2_BSIZE, "nor is one of 16384");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1000, 16, 8192),
             UFSFMT_F2_FSIZE, "a fragment of 1000 bytes");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 256, 16, 8192),
             UFSFMT_F2_FSIZE, "a fragment smaller than a sector");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 8192, 512, 16, 8192),
             UFSFMT_F2_FSIZE, "more than eight fragments in a block");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 8192, 16, 8192),
             UFSFMT_F2_FSIZE, "a fragment bigger than the block");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 0, 8192),
             UFSFMT_F2_GROUP, "a group of 0 MB");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 65, 8192),
             UFSFMT_F2_GROUP, "a group of 65 MB");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 32, 8192),
             UFSFMT_F2_NOFIT, "a group of 32 MB: its block is more than 4096 bytes");
    CHECK(g.cgsize > 4096U, "and it says how many bytes the group block would need");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 16, 256),
             UFSFMT_F2_INODES, "an inode for each 256 bytes: too many inodes for a group");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 16, 512),
             UFSFMT_F2_INODES, "512 bytes an inode: 32768 inodes, one more than a group can count");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 16, 1024),
             UFSFMT_F2_NOFIT, "1024 bytes an inode: the group block would need 6 KB");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 1, 512),
             UFSFMT_F2_INODES, "a group of 1 MB with an inode for each 512 bytes: the table fills it");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 16, 512 - 1),
             UFSFMT_F2_INODES, "an inode for fewer bytes than a fragment holds is no density");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 512, 16, 8192),
             UFSFMT_F2_NOFIT, "fragments of 512 bytes in a group of 16 MB: the map does not fit");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8, 4096, 1024, 16, 8192),
             UFSFMT_F2_TOOSMALL, "a disk of 8 blocks");
    CHECK(g.size == 0U && g.ncg == 0U, "a refused geometry is left zeroed");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 255, 4096, 1024, 16, 8192),
             UFSFMT_F2_TOOSMALL, "255 blocks are less than one cylinder");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 256, 4096, 1024, 16, 8192),
             UFSFMT_F2_OK, "256 blocks are one cylinder: the least");
    CHECK(g.ncg == 1U && g.ncyl == 1U && g.size == 1024U, "one group of one cylinder");

    CHECK_EQ(ufsfmt_f2_geometry(&g, 8192, 4096, 1024, 16, 8192),
             UFSFMT_F2_OK, "32 MB at the defaults");
    CHECK(g.ncg == 2U && g.cpg == 16U && g.fpg == 16384U && g.ipg == 2048U
          && g.inopb == 32U && g.cgsize == 3072U && g.frag == 4U,
          "two groups of 16 MB, 2048 inodes each, a group block of 3072 bytes");
    CHECK_EQ(ufsfmt_f2_geometry(&g, 8448, 4096, 1024, 16, 8192),
             UFSFMT_F2_OK, "33 MB");
    CHECK(g.ncg == 3U && g.ncyl == 33U, "a last group of one cylinder holds its tables and stays");
}

/* ============================================================
** The number of groups: what UFSD mounts (ufsd#273)
**
** ufsd_f2_mount refuses a superblock of more than UFSD_F2_MAXCG groups
** (UFSD124E); a layout of UFSFMT may not have more either.  The table is the
** block counts at 4096 bytes a block, fragments of 1024, groups of 16 MB:
** the group count is the megabytes divided by 16, rounded up.
** ============================================================ */
static void
test_group_limit(void)
{
    static const struct { unsigned nrec; unsigned gmb; unsigned ncg; } t[] = {
        { 983040U, 16U, 240U },     /* 3840 MB: the last that UFSD mounts   */
        { 983296U, 16U, 241U },     /* 3841 MB: one group more              */
        { 1048575U, 16U, 256U },    /* the largest extent UFSFMT accepts    */
        { 61440U,   1U, 240U },     /* GROUPSIZE 1: 240 MB                  */
        { 61696U,   1U, 241U }
    };
    UFSFMT_F2 g;
    char what[80];
    unsigned i;

    printf("--- group limit\n");
    CHECK_EQ(UFSFMT_F2_MAX_GROUPS, UFSD_F2_MAXCG,
             "UFSFMT and UFSD agree on the most groups");
    for (i = 0U; i < sizeof t / sizeof t[0]; i++) {
        int rc = ufsfmt_f2_geometry(&g, t[i].nrec, 4096, 1024, t[i].gmb, 8192);

        snprintf(what, sizeof what, "%u blocks, groups of %u MB: %u groups",
                 t[i].nrec, t[i].gmb, t[i].ncg);
        if (t[i].ncg <= UFSD_F2_MAXCG) {
            CHECK_EQ(rc, UFSFMT_F2_OK, what);
            CHECK_EQ(g.ncg, t[i].ncg, "and that is what the layout has");
        } else {
            CHECK_EQ(rc, UFSFMT_F2_TOOMANY, what);
            CHECK(g.size == 0U && g.dsize == 0U,
                  "refused: nothing of the layout is left");
            CHECK_EQ(g.ncg, t[i].ncg, "and it says how many groups it would be");
        }
        /* whatever is accepted, UFSD can mount */
        CHECK(rc != UFSFMT_F2_OK || g.ncg <= UFSD_F2_MAXCG,
              "an accepted layout is not above what UFSD mounts");
    }
}

/* ============================================================
** The first extent that is too big (ufsd#273)
**
** UFSFMT reads the data set for this block before it writes a byte: it is
** the first number of records that ufsfmt_f2_geometry refuses as too many.
** ============================================================ */
static void
test_toomany_from(void)
{
    static const struct { unsigned gmb; unsigned maxrec; } t[] = {
        { 16U, 1048576U }, { 1U, 1048576U }, { 2U, 1048576U },
        { 4U, 1048576U }, { 256U, 1048576U }
    };
    UFSFMT_F2 g;
    unsigned i;

    printf("--- first extent that is too big\n");
    for (i = 0U; i < sizeof t / sizeof t[0]; i++) {
        unsigned n = ufsfmt_f2_toomany_from(t[i].maxrec, 4096, 1024, t[i].gmb,
                                            8192);
        char what[80];

        snprintf(what, sizeof what, "groups of %u MB: %u blocks is the first",
                 t[i].gmb, n);
        if (n == 0U) {
            /* none: even the most blocks give a layout that UFSD mounts */
            CHECK(ufsfmt_f2_geometry(&g, t[i].maxrec, 4096, 1024, t[i].gmb,
                                     8192) != UFSFMT_F2_TOOMANY, what);
            continue;
        }
        CHECK_EQ(ufsfmt_f2_geometry(&g, n, 4096, 1024, t[i].gmb, 8192),
                 UFSFMT_F2_TOOMANY, what);
        CHECK(ufsfmt_f2_geometry(&g, n - 1U, 4096, 1024, t[i].gmb, 8192)
              != UFSFMT_F2_TOOMANY, "and one block less is not too many");
    }
    CHECK_EQ(ufsfmt_f2_toomany_from(983040U, 4096, 1024, 16U, 8192), 0U,
             "no more than 3840 MB of 16 MB groups: none is too big");
    CHECK(ufsfmt_f2_toomany_from(1048576U, 4096, 1024, 16U, 8192) > 983040U,
          "of 16 MB groups it takes more than 3840 MB");
    CHECK_EQ(ufsfmt_f2_toomany_from(1048576U, 4096, 1024, 1U, 8192) > 61440U,
             1, "of 1 MB groups it takes more than 240 MB");
    CHECK_EQ(ufsfmt_f2_toomany_from(1048576U, 3000, 1024, 16U, 8192), 0U,
             "a layout refused for another reason: none");
}

/* ============================================================
** A failing disk: nothing is called a success
** ============================================================ */
/* the first failing write of 1..total that is not reported as a failed write, or
** that leaves the superblock on the disk before the last one: 0 when none */
static unsigned
first_bad_failure(UFSFMT_F2 *g, unsigned total)
{
    for (unsigned n = 1U; n <= total; n++) {
        int rc;

        memset(g_img, 0, (size_t)g_nrec * g_bsz);
        g_writes = 0;
        g_failat = n;
        rc = ufsfmt_f2_write(g, &g_io, 1U, 0, 0);
        if (rc != UFSFMT_F2_EWRITE) return n;
        if (n < total && be32(g_img + 8192U + 1372U) == 0x00011954U) return n;
    }
    return 0U;
}

static void
test_failures(void)
{
    UFSFMT_F2 g;
    unsigned total;
    int rc;

    printf("--- a disk that fails\n");
    g_bsz = 4096U;
    g_nrec = 8192U;
    g_img = (unsigned char *)calloc(g_nrec, g_bsz);
    CHECK_EQ(ufsfmt_f2_geometry(&g, g_nrec, 4096, 1024, 16, 8192),
             UFSFMT_F2_OK, "geometry");

    g_writes = 0;
    g_failat = 0;
    rc = ufsfmt_f2_write(&g, &g_io, 1U, 0, 0);
    total = g_writes;
    CHECK(rc == 0 && total > 4U, "a format is a handful of writes");

    /* the superblock is the last write: a failure of any earlier write ends
    ** the format and the superblock is not written */
    CHECK_EQ(first_bad_failure(&g, total), 0U,
             "every failing write is reported, and the superblock is only on "
             "disk when every other write went down");

    g_failat = 0;
    g_writes = 0;
    g_readfail = 1;
    rc = ufsfmt_f2_write(&g, &g_io, 1U, 0, 0);
    CHECK_EQ(rc, UFSFMT_F2_EREAD, "a record that cannot be read is reported");
    g_readfail = 0;
    free(g_img);
    g_img = NULL;
}

/* The help text of the job step, and a SYSIN that is not there: libc370 gives
** stdin a NULLFILE, so there is no message for it to issue. */
static void
job_step_text_suite(void)
{
    static char src[131072];
    FILE       *f = fopen("src/ufsfmt.c", "r");
    size_t      n = f ? fread(src, 1U, sizeof src - 1U, f) : 0U;

    if (f) fclose(f);
    src[n] = '\0';
    CHECK(n > 0U && n < sizeof src - 1U, "the source of the job step is read");
    CHECK(strstr(src, "UFSFMT14W") == NULL, "a job without SYSIN issues no warning (none is coded)");
    CHECK(strstr(src, "MIKEG1") == NULL, "the example job names no personal data set");
}

int
main(void)
{
    static const VOL vols[] = {
        /* name, size in 1/16 MB, block, fragment, group MB, bytes per inode */
        { "f2-1m",      16U * 1U,    4096U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-2m",      16U * 2U,    4096U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-16m",     16U * 16U,   4096U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-17m",     16U * 17U,   4096U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-32m",     16U * 32U,   4096U, 1024U, 16U, 8192U, 1000U, 100U, NULL, NULL },
        { "f2-33m",     16U * 33U,   4096U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-100m",    16U * 100U,  4096U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-frag512", 16U * 40U,   4096U, 512U,  8U,  8192U, 0U, 0U, NULL, NULL },
        { "f2-frag2k",  16U * 40U,   4096U, 2048U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-frag4k",  16U * 40U,   4096U, 4096U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-g8",      16U * 40U,   4096U, 1024U, 8U,  8192U, 0U, 0U, NULL, NULL },
        { "f2-g20",     16U * 50U,   4096U, 1024U, 20U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-ino4k",   16U * 40U,   4096U, 1024U, 16U, 4096U, 0U, 0U, NULL, NULL },
        { "f2-ino1280", 16U * 40U,   4096U, 1024U, 16U, 1280U, 0U, 0U, NULL, NULL },
        { "f2-b8k",     16U * 40U,   8192U, 1024U, 16U, 8192U, 0U, 0U, NULL, NULL },
        { "f2-b8k-f4k", 16U * 40U,   8192U, 4096U, 32U, 8192U, 0U, 0U, NULL, NULL },
        /* with /etc (ufsfmt_f2_write_etc): the same layouts, an owner and a group */
        { "f2e-2m",     16U * 2U,    4096U, 1024U, 16U, 8192U, 1001U, 100U, "HERC01", "STAFF" },
        { "f2e-32m",    16U * 32U,   4096U, 1024U, 16U, 8192U, 0U, 0U, "", "" },
        { "f2e-frag512", 16U * 40U,  4096U, 512U,  8U,  8192U, 1001U, 100U, "HERC01", "STAFF" },
        { "f2e-frag4k", 16U * 40U,   4096U, 4096U, 16U, 8192U, 1001U, 100U, "HERC01", "STAFF" },
        { "f2e-b8k",    16U * 40U,   8192U, 1024U, 16U, 8192U, 1001U, 100U, "HERC01", "STAFF" },
        { "f2e-b8k-f4k", 16U * 40U,  8192U, 4096U, 32U, 8192U, 1001U, 100U, "ROOT", "root" },
    };

    printf("TSTUFSFM: UFSFMT writes format 2\n");
    test_geometry();
    test_group_limit();
    test_toomany_from();
    test_etc_toolong();
    for (unsigned i = 0; i < sizeof vols / sizeof vols[0]; i++)
        volume(&vols[i]);
    test_failures();
    job_step_text_suite();
    return mbt_test_summary("TSTUFSFM");
}
