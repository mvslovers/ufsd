/* TSTUFSMG.C - UFSMIGR, the conversion of a format 1 disk to format 2 (#324)
**
** Host-only.  The source is a format 1 disk built in storage by this test (the
** way UFSFMT FORMAT 1 lays it out: boot block, superblock, inode list, blocks
** of 64-byte entries), the target a format 2 volume that UFSFMT's writer
** formatted, with the /etc it writes.  Below the format 2 layer of the server
** (src/ufsd#u1*.c, the block buffer, the group cache) only the block device is
** a stand-in; the reader (ufsmgrs.c), the names (ufsmgri.c) and the copy
** (ufsmgrc.c) are the production code, and the check at the end is the
** production UFSFSCK (src/ufsfsckf.c) plus the checker of ufsf2chk.h.
**
** The properties under test, each against the source as the oracle:
**
**   - a disk with directories, files of every size class (empty, one block,
**     direct, single and double indirect blocks, a hole in the middle and at
**     the end), a hard link, symbolic links, several owners and groups,
**     times in both forms and one after 2038, converts: the tree, the
**     content, the permission bits, owner and group (as ids), the times, the
**     link counts and the targets of the links are those of the source;
**   - UFSFSCK finds nothing on the result, and the source is byte for byte
**     what it was;
**   - a name without an entry stops the run in the plan, lists every such
**     name once and writes nothing (the target is byte for byte what it was);
**   - NOBODY maps them to 65534; the names of the job's PASSWD and GROUP come
**     before those of the target's /etc;
**   - a target that holds something besides UFSFMT's /etc is refused, and so
**     is one that is too small, and a source /etc/passwd that would collide;
**   - a target whose root directory or /etc cannot be read stops the run, a
**     passwd or group of it that cannot be read is left out with a warning;
**   - an object that is not a directory, file or link is left out with a warning.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ufsd.h"
#include "ufsdf2.h"
#include "ufsfmt.h"
#include "ufsfmtf.h"
#include "ufsfsck.h"
#include "ufsmigr.h"

#define BSZ   4096U
#define TNREC 1024U             /* the target: 4 MB, four groups of 1 MB */

static unsigned char *g_img;    /* the target */
static unsigned       g_nrec;
static unsigned       g_writes;
static unsigned       g_wfail;      /* every write of the target fails     */
static unsigned       g_rfail;      /* this read of the target fails, 0 none */

#include "ufsf2chk.h"

/* ============================================================
** The block device of the target
** ============================================================ */
int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= g_nrec) return UFSD_RC_IO;
    if (g_rfail != 0U && --g_rfail == 0U) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= g_nrec || g_wfail != 0U) return UFSD_RC_IO;
    g_writes++;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

void
wtof(const char *text, ...)
{
    (void)text;
}

/* ============================================================
** The source: a format 1 disk in storage
** ============================================================ */
static unsigned char *s_img;
static unsigned       s_bs;         /* block size                          */
static unsigned       s_nrec;
static unsigned       s_dstart;     /* first data record                   */
static unsigned       s_next;       /* next record to hand out             */
static unsigned       s_nino;       /* next inode number                   */
static unsigned       s_reads;
static unsigned       s_fail;       /* s_read fails at this record, 0 never  */

static void
put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static void
put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static unsigned
get32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3];
}

static unsigned char *
s_rec(unsigned rec)
{
    return s_img + (size_t)rec * s_bs;
}

static unsigned char *
s_inode(unsigned ino)
{
    unsigned ipb = s_bs / 128U;

    if (ipb == 0U) { fprintf(stderr, "the test source is not formatted\n"); exit(2); }
    return s_rec(2U + (ino - 1U) / ipb) + ((ino - 1U) % ipb) * 128U;
}

static unsigned
s_alloc(void)
{
    if (s_next >= s_nrec) { fprintf(stderr, "the test source is full\n"); exit(2); }
    return s_next++;
}

/* The times: v1 is seconds and microseconds, v2 milliseconds. */
typedef struct tv { unsigned w0, w1; } TV;
#define V1(s, us)   ((TV){ (s), (us) })
#define V2(ms_hi, ms_lo) ((TV){ (ms_hi), (ms_lo) })

static void
s_set(unsigned ino, unsigned mode, unsigned nlink, unsigned size,
      const char *owner, const char *group, TV c, TV m, TV a)
{
    unsigned char *p = s_inode(ino);

    memset(p, 0, 128U);
    put16(p, mode);
    put16(p + 2U, nlink);
    put32(p + 4U, size);
    put32(p + 8U, c.w0);  put32(p + 12U, c.w1);
    put32(p + 16U, m.w0); put32(p + 20U, m.w1);
    put32(p + 24U, a.w0); put32(p + 28U, a.w1);
    strncpy((char *)p + 0x20U, owner, 8U);
    strncpy((char *)p + 0x29U, group, 8U);
    put16(p + 0x32U, 0U);
}

/* Logical block lbn of the inode lives at record phys. */
static void
s_map(unsigned ino, unsigned lbn, unsigned phys)
{
    unsigned char *p = s_inode(ino);
    unsigned       n = s_bs / 4U;
    unsigned       ind;
    unsigned       l1;

    if (lbn < 16U) { put32(p + 0x34U + 4U * lbn, phys); return; }
    lbn -= 16U;
    if (lbn < n) {
        ind = get32(p + 0x34U + 64U);
        if (ind == 0U) { ind = s_alloc(); put32(p + 0x34U + 64U, ind); }
        put32(s_rec(ind) + 4U * lbn, phys);
        return;
    }
    lbn -= n;
    ind = get32(p + 0x34U + 68U);
    if (ind == 0U) { ind = s_alloc(); put32(p + 0x34U + 68U, ind); }
    l1 = get32(s_rec(ind) + 4U * (lbn / n));
    if (l1 == 0U) { l1 = s_alloc(); put32(s_rec(ind) + 4U * (lbn / n), l1); }
    put32(s_rec(l1) + 4U * (lbn % n), phys);
}

/* A new disk: record 0 the boot block, 1 the superblock, the inode list from
** 2, inode 1 the monument, inode 2 the root with its block. */
static void
s_format(unsigned bs, unsigned nrec, unsigned irecs)
{
    unsigned char *sb;
    unsigned       root;
    TV             t = V1(1000000000U, 0U);

    free(s_img);
    s_img = (unsigned char *)calloc(nrec, bs);
    s_bs = bs;
    s_nrec = nrec;
    s_dstart = 2U + irecs;
    s_next = s_dstart;
    s_nino = 3U;
    s_reads = 0U;
    put16(s_rec(0), 2U);
    put16(s_rec(0) + 2U, 0xFFFDU);
    put16(s_rec(0) + 4U, bs);
    sb = s_rec(1);
    put32(sb, s_dstart);
    put32(sb + 4U, nrec);
    put32(sb + 0x1F0U, bs / 128U);
    {
        unsigned sh = 0U;

        while ((1U << sh) < bs) sh++;
        put32(sb + 0x1F4U, sh);
    }
    put32(sb + 0x1F8U, 2U);
    memset(s_inode(1U), 0xFF, 128U);

    root = s_alloc();
    s_set(2U, 0x41EDU, 3U, bs, "IBMUSER", "STAFF", t, t, t);
    s_map(2U, 0U, root);
    put32(s_rec(root), 2U);          memcpy(s_rec(root) + 4U, ".", 2U);
    put32(s_rec(root) + 64U, 2U);    memcpy(s_rec(root) + 68U, "..", 3U);
}

/* The entry (name, ino) in directory dir: the first free slot of its blocks,
** else a new block. */
static void
s_enter(unsigned dir, const char *name, unsigned ino)
{
    unsigned char *p = s_inode(dir);
    unsigned       size = get32(p + 4U);
    unsigned       nblk = size / s_bs;
    unsigned       nde = s_bs / 64U;
    unsigned       b;
    unsigned       i;

    for (b = 0U; b < nblk; b++) {
        unsigned phys = b < 16U ? get32(p + 0x34U + 4U * b) : 0U;
        unsigned char *blk = s_rec(phys);

        if (b >= 16U) { fprintf(stderr, "test directory too large\n"); exit(2); }
        for (i = 0U; i < nde; i++)
            if (get32(blk + 64U * i) == 0U) {
                put32(blk + 64U * i, ino);
                strncpy((char *)blk + 64U * i + 4U, name, 59U);
                return;
            }
    }
    {
        unsigned phys = s_alloc();

        s_map(dir, nblk, phys);
        put32(s_rec(phys), ino);
        strncpy((char *)s_rec(phys) + 4U, name, 59U);
        put32(p + 4U, size + s_bs);
    }
}

static unsigned
s_dir(unsigned parent, const char *name, unsigned mode, const char *owner,
      const char *group, TV t)
{
    unsigned ino = s_nino++;
    unsigned phys = s_alloc();

    s_set(ino, 0x4000U | mode, 2U, s_bs, owner, group, t, t, t);
    s_map(ino, 0U, phys);
    put32(s_rec(phys), ino);          memcpy(s_rec(phys) + 4U, ".", 2U);
    put32(s_rec(phys) + 64U, parent); memcpy(s_rec(phys) + 68U, "..", 3U);
    s_enter(parent, name, ino);
    return ino;
}

/* The byte j of the test pattern of a file with the given seed. */
static unsigned char
pat(unsigned seed, unsigned j)
{
    return (unsigned char)(seed * 31U + j * 7U + (j >> 8) * 13U + 1U);
}

/* A file of `size` bytes of pattern; the logical blocks from hole_from to
** hole_to (exclusive) are holes. */
static unsigned
s_file(unsigned parent, const char *name, unsigned mode, unsigned size,
       unsigned seed, const char *owner, const char *group, TV c, TV m, TV a,
       unsigned hole_from, unsigned hole_to)
{
    unsigned ino = s_nino++;
    unsigned nblk = (size + s_bs - 1U) / s_bs;
    unsigned b;
    unsigned j;

    s_set(ino, 0x8000U | mode, 1U, size, owner, group, c, m, a);
    for (b = 0U; b < nblk; b++) {
        unsigned phys;
        unsigned n;

        if (b >= hole_from && b < hole_to) continue;
        phys = s_alloc();
        n = size - b * s_bs;
        if (n > s_bs) n = s_bs;
        for (j = 0U; j < n; j++) s_rec(phys)[j] = pat(seed, b * s_bs + j);
        s_map(ino, b, phys);
    }
    s_enter(parent, name, ino);
    return ino;
}

static unsigned
s_symlink(unsigned parent, const char *name, const char *target,
          const char *owner, const char *group, TV t)
{
    unsigned ino = s_nino++;
    unsigned phys = s_alloc();

    s_set(ino, 0xA1FFU, 1U, (unsigned)strlen(target), owner, group, t, t, t);
    memcpy(s_rec(phys), target, strlen(target));
    s_map(ino, 0U, phys);
    s_enter(parent, name, ino);
    return ino;
}

static void
s_hardlink(unsigned parent, const char *name, unsigned ino)
{
    unsigned char *p = s_inode(ino);

    s_enter(parent, name, ino);
    put16(p + 2U, (unsigned)(((unsigned)p[2] << 8 | p[3]) + 1U));
}

static int
s_read(void *arg, unsigned rec, void *buf)
{
    (void)arg;
    s_reads++;
    if (rec >= s_nrec || (s_fail != 0U && rec == s_fail)) return 1;
    memcpy(buf, s_rec(rec), s_bs);
    return 0;
}

/* ============================================================
** The target: a format 2 volume as UFSFMT leaves it
** ============================================================ */
static UFSD_DISK g_disk;
static UFSD_STC  g_stc;

typedef struct rec_io {
    unsigned char *img;
    unsigned       nrec;
} REC_IO;

static int
fmt_read(void *arg, unsigned rec, void *buf)
{
    const REC_IO *a = (const REC_IO *)arg;

    if (rec >= a->nrec) return 1;
    memcpy(buf, a->img + (size_t)rec * BSZ, BSZ);
    return 0;
}

static int
fmt_write(void *arg, unsigned rec, void *buf)
{
    const REC_IO *a = (const REC_IO *)arg;

    if (rec >= a->nrec) return 1;
    memcpy(a->img + (size_t)rec * BSZ, buf, BSZ);
    return 0;
}

/* nrec records, formatted; with_etc writes /etc/passwd and /etc/group for the
** owner and group given ("" for none). */
static void
t_format(unsigned nrec, unsigned nbpi, int with_etc, const char *owner,
         const char *group, unsigned uid, unsigned gid)
{
    UFSFMT_F2     g;
    REC_IO        a;
    UFSFMT_F2_IO  io;
    UFSFMT_F2_ETC etc;
    char          passwd[UFSFMT_F2_ETC_MAX];
    char          grp[UFSFMT_F2_ETC_MAX];
    int           rc;

    free(g_img);
    g_img  = (unsigned char *)calloc(nrec, BSZ);
    g_nrec = nrec;
    a.img  = g_img;
    a.nrec = nrec;
    io.read = fmt_read;
    io.write = fmt_write;
    io.arg = &a;
    rc = ufsfmt_f2_geometry(&g, nrec, BSZ, 1024U, 1U, nbpi);
    CHECK_EQ(rc, UFSFMT_F2_OK, "the target's layout is accepted");
    if (with_etc) {
        CHECK_EQ(ufsfmt_f2_etc_text(owner, group, uid, gid, passwd, grp), 0,
                 "the /etc text of the target");
        etc.passwd = passwd;
        etc.group  = grp;
        rc = ufsfmt_f2_write_etc(&g, &io, 1U, uid, gid, &etc);
    } else {
        rc = ufsfmt_f2_write(&g, &io, 1U, uid, gid);
    }
    CHECK_EQ(rc, 0, "UFSFMT's writer formats the target");
}

static int
t_mount(int rw)
{
    int rc;

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN | (rw ? 0U : UFSD_DISK_RDONLY);
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = rw ? UFSD_MOUNT_RW : UFSD_MOUNT_RO;
    strcpy(g_disk.mountpath, "/");
    rc = ufsd_fs_mount(&g_disk);
    if (rc != UFSD_RC_OK) return 0;
    if (!rw) return 1;
    memset(&g_stc, 0, sizeof g_stc);
    g_stc.bc_max = 8U;
    g_stc.cg_max = 4U;
    return ufsd_fs_attach(&g_stc, &g_disk) == UFSD_RC_OK;
}

static void
t_unmount(int rw)
{
    if (rw) {
        CHECK(ufsd_fs_close(&g_disk) == UFSD_RC_OK, "the mount is written at close");
        (void)ufsd_bc_detach(&g_stc, &g_disk);
        (void)ufsd_cg_detach(&g_stc, &g_disk);
    }
    ufsd_f2_umount(&g_disk);
}

/* ============================================================
** The report
** ============================================================ */
#define MAXLINES 400
#define LINELEN  512
static char     g_line[MAXLINES][LINELEN];
static unsigned g_nline;

static void
say(void *arg, const char *line)
{
    (void)arg;
    if (g_nline < MAXLINES) {
        strncpy(g_line[g_nline], line, LINELEN - 1U);
        g_line[g_nline][LINELEN - 1U] = '\0';
        g_nline++;
    }
}

static unsigned
said(const char *id)
{
    unsigned i;
    unsigned n = 0U;

    for (i = 0U; i < g_nline; i++)
        if (strncmp(g_line[i], id, strlen(id)) == 0) n++;
    return n;
}

static int
said_text(const char *id, const char *text)
{
    unsigned i;

    for (i = 0U; i < g_nline; i++)
        if (strncmp(g_line[i], id, strlen(id)) == 0 && strstr(g_line[i], text))
            return 1;
    return 0;
}

/* ============================================================
** One conversion: plan (read-only mount), then copy (read/write)
** ============================================================ */
typedef struct run_res {
    int      plan_rc;
    int      copy_rc;
    MIG_RES  res;
} RUN_RES;

static int
convert(MIG_IDS *ids, unsigned opt, RUN_RES *out)
{
    MIG_SRC *src;
    MIG_CTX *c;
    int      rc;

    g_nline = 0U;
    memset(out, 0, sizeof *out);
    out->plan_rc = -1;
    out->copy_rc = -1;
    rc = migs_open(&src, s_read, NULL, s_bs);
    CHECK_EQ(rc, MIGS_OK, "the source opens");
    if (rc != MIGS_OK) return 0;
    c = mig_new(src, ids, opt, say, NULL, &out->res);
    CHECK(c != NULL, "the context");

    CHECK(t_mount(0), "the target mounts read-only");
    out->plan_rc = mig_plan(c, &g_disk);
    t_unmount(0);
    if ((out->plan_rc == MIG_RC_OK || out->plan_rc == MIG_RC_WARN)
        && !(opt & MIG_CHECK)) {
        CHECK(t_mount(1), "the target mounts read/write");
        out->copy_rc = mig_copy(c, &g_disk);
        t_unmount(1);
    }
    mig_free(c);
    migs_close(src);
    return 1;
}

static MIG_IDS *
ids_all(void)
{
    MIG_IDS *ids = mig_ids_new();
    static const char pw[] =
        "# the users\n"
        "ibmuser:x:1001:200:Mike:/u/ibmuser:/bin/sh\n"
        "alice:x:1002:300:Alice:/u/alice:/bin/sh\n"
        "BOB:x:1003:301:Bob:/u/bob:/bin/sh\n"
        "\n"
        "staff:x:5000:5000:a user of the name of a group:/:\n";
    static const char gr[] =
        "root:x:0:root\n"
        "staff:x:200:ibmuser,alice\n"
        "dev:x:300:\n";

    CHECK_EQ(mig_ids_text(ids, MIG_PASSWD, pw, (unsigned)strlen(pw), NULL, NULL), 0,
             "passwd parses");
    CHECK_EQ(mig_ids_text(ids, MIG_GROUP, gr, (unsigned)strlen(gr), NULL, NULL), 0,
             "group parses");
    return ids;
}

/* ============================================================
** The expected tree
** ============================================================ */
/* Look a path up in the target; returns the inode number, 0 when absent. */
static unsigned
t_lookup(const char *path, UFSD_DISK *d)
{
    unsigned ino = UFSD_ROOT_INO;
    char     part[64];
    const char *p = path;

    while (*p == '/') p++;
    while (*p && ino) {
        unsigned n = 0U;

        while (p[n] && p[n] != '/') n++;
        memcpy(part, p, n);
        part[n] = '\0';
        if (ufsd_fs_dir_lookup(d, ino, part, &ino) != UFSD_RC_OK) return 0U;
        p += n;
        while (*p == '/') p++;
    }
    return ino;
}

static unsigned
t_read(UFSD_DISK *d, unsigned ino, const UFSD_DINODE *di, unsigned char *out)
{
    UFSD_BMWALK w;
    unsigned    lbn;
    unsigned    phys;
    unsigned    done = 0U;
    unsigned char *rec = (unsigned char *)malloc(BSZ);

    (void)ino;
    ufsd_fs_bmap_init(&w, d, di);
    for (lbn = 0U; done < di->filesize; lbn++) {
        unsigned n = di->filesize - done;

        if (n > BSZ) n = BSZ;
        if (ufsd_fs_bmap_get(&w, lbn, &phys) != UFSD_RC_OK) { done = 0xFFFFFFFFU; break; }
        if (phys == 0U) memset(out + done, 0, n);
        else {
            if (ufsd_fs_data_read(d, phys, rec) != UFSD_RC_OK) { done = 0xFFFFFFFFU; break; }
            memcpy(out + done, rec, n);
        }
        done += n;
    }
    ufsd_fs_bmap_end(&w);
    free(rec);
    return done;
}

typedef struct want {
    const char *path;
    unsigned    mode;       /* with the type */
    unsigned    nlink;
    const char *uid;
    const char *gid;
    unsigned    size;
    unsigned    seed;       /* file: pattern; 0 = skip the content */
    unsigned    hole_from, hole_to;     /* blocks of the source's block size */
    unsigned    sbs;
    unsigned    mtime;      /* seconds */
    unsigned    mtime_us;
} WANT;

static void
expect(UFSD_DISK *d, const WANT *w)
{
    UFSD_DINODE di;
    unsigned    ino = t_lookup(w->path, d);
    char        what[200];

    snprintf(what, sizeof what, "%s is in the target", w->path);
    CHECK(ino != 0U, what);
    if (ino == 0U) return;
    CHECK_EQ(ufsd_fs_ino_read(d, ino, &di), UFSD_RC_OK, "its inode reads");
    snprintf(what, sizeof what, "%s: mode and permission bits", w->path);
    CHECK_EQ((unsigned)di.mode, w->mode, what);
    snprintf(what, sizeof what, "%s: link count", w->path);
    CHECK_EQ((unsigned)di.nlink, w->nlink, what);
    snprintf(what, sizeof what, "%s: owner", w->path);
    CHECK(strcmp(di.owner, w->uid) == 0, what);
    snprintf(what, sizeof what, "%s: group", w->path);
    CHECK(strcmp(di.group, w->gid) == 0, what);
    snprintf(what, sizeof what, "%s: modification time", w->path);
    CHECK_EQ(di.mtime.v1.seconds, w->mtime, what);
    CHECK_EQ(di.mtime.v1.useconds, w->mtime_us, what);
    if ((w->mode & UFSD_IFMT) == UFSD_IFREG) {
        unsigned char *got;
        unsigned       j;
        unsigned       bad = 0U;

        snprintf(what, sizeof what, "%s: size", w->path);
        CHECK_EQ(di.filesize, w->size, what);
        got = (unsigned char *)calloc(w->size + 1U, 1U);
        CHECK_EQ(t_read(d, ino, &di, got), w->size, "all of it reads");
        for (j = 0U; j < w->size; j++) {
            unsigned b = j / w->sbs;
            unsigned char exp = (b >= w->hole_from && b < w->hole_to) ? 0U : pat(w->seed, j);

            if (got[j] != exp) bad++;
        }
        snprintf(what, sizeof what, "%s: content", w->path);
        CHECK_EQ(bad, 0U, what);
        free(got);
    }
}

static void
fsck_msg(void *arg, const char *line)
{
    (void)arg;
    (void)line;
}

static unsigned
fsck_findings(void)
{
    UFSFSCK_IO  io;
    UFSFSCK_RES r;
    REC_IO      a;
    int         rc;

    a.img = g_img;
    a.nrec = g_nrec;
    io.read = fmt_read;
    io.write = fmt_write;
    io.arg = &a;
    rc = ufsfsck_run(&io, 0U, BSZ, 0U, 0U, fsck_msg, NULL, &r);
    return rc == UFSFSCK_RC_CLEAN ? 0U : r.found + 1U;
}

/* ============================================================
** The expected values
** ============================================================ */
static unsigned g_ex_sec;
static unsigned g_ex_us;

/* Milliseconds in two words to seconds and microseconds, with a 64-bit type
** that the reader does not use. */
static void
ms_to(unsigned hi, unsigned lo)
{
    unsigned long long m = ((unsigned long long)hi << 32) | lo;

    g_ex_sec = (unsigned)(m / 1000ULL);
    g_ex_us  = (unsigned)(m % 1000ULL) * 1000U;
}

static WANT
W(const char *path, unsigned mode, unsigned nlink, const char *uid, const char *gid,
  unsigned size, unsigned seed, unsigned sec, unsigned us)
{
    WANT w;

    memset(&w, 0, sizeof w);
    w.path = path; w.mode = mode; w.nlink = nlink; w.uid = uid; w.gid = gid;
    w.size = size; w.seed = seed; w.mtime = sec; w.mtime_us = us;
    w.hole_from = 0U;
    w.hole_to   = 0U;
    return w;
}

/* ============================================================
** The big tree
**
** The source block size sbs sets how big "big.bin" must be to use the double
** indirect block: n = sbs / 4 entries a block, 16 + n blocks are direct and
** single indirect.
** ============================================================ */
static unsigned s_index_ino;

static void
build_tree(unsigned sbs)
{
    TV       t1  = V1(1100000000U, 123456U);
    TV       t2  = V1(1200000000U, 0U);
    TV       far = V1(0xE0000000U, 7U);          /* after January 2038 */
    TV       ms  = V2(0x00000187U, 0xA1B2C3D4U); /* a time in milliseconds */
    unsigned n   = sbs / 4U;
    unsigned ipb = sbs / 128U;
    unsigned home;
    unsigned alice;
    unsigned www;

    s_format(sbs, (16U * 1024U * 1024U) / sbs, 512U / ipb + 1U);
    home  = s_dir(2U, "home", 0755U, "IBMUSER", "STAFF", t1);
    alice = s_dir(home, "alice", 0700U, "ALICE", "DEV", t2);
    www   = s_dir(2U, "www", 0775U, "BOB", "DEV", ms);
    (void)s_dir(www, "empty", 0755U, "", "", t1);
    s_file(2U, "empty.txt", 0644U, 0U, 1U, "IBMUSER", "STAFF", t1, t1, t1, 0U, 0U);
    s_file(home, "one.txt", 0640U, 100U, 2U, "IBMUSER", "STAFF", t1, t2, t1, 0U, 0U);
    s_file(alice, "notes", 0600U, 3U * sbs + 17U, 3U, "ALICE", "DEV", t1, ms, t2, 0U, 0U);
    s_index_ino = s_file(www, "index.html", 0644U, sbs, 4U, "BOB", "DEV", t1, t2, ms, 0U, 0U);
    s_file(www, "big.bin", 0755U, (16U + n + 40U) * sbs + 5U, 5U, "BOB", "DEV", t1, far, t2, 0U, 0U);
    s_file(home, "sparse", 0644U, 30U * sbs, 6U, "IBMUSER", "STAFF", t1, t2, t1, 3U, 20U);
    s_file(home, "sparse-end", 0644U, 24U * sbs + 3U, 7U, "IBMUSER", "STAFF", t1, t2, t1, 20U, 25U);
    s_symlink(home, "link-to-notes", "alice/notes", "IBMUSER", "STAFF", t1);
    s_symlink(www, "up", "/home/one.txt", "BOB", "DEV", t2);
    s_hardlink(www, "index-again.html", s_index_ino);
}

static void
verify_tree(unsigned sbs)
{
    UFSD_DISK *d = &g_disk;
    WANT       w;
    char       buf[300];
    unsigned   len;
    unsigned   ino;
    UFSD_DINODE di;

    CHECK(t_mount(0), "the converted target mounts");
    w = W("/", 0x41EDU, 5U, "1001", "200", 0U, 0U, 1000000000U, 0U);
    expect(d, &w);
    w = W("/home", 0x41EDU, 3U, "1001", "200", 0U, 0U, 1100000000U, 123456U);
    expect(d, &w);
    w = W("/home/alice", 0x41C0U, 2U, "1002", "300", 0U, 0U, 1200000000U, 0U);
    expect(d, &w);
    ms_to(0x187U, 0xA1B2C3D4U);
    w = W("/www", 0x41FDU, 3U, "1003", "300", 0U, 0U, g_ex_sec, g_ex_us);
    expect(d, &w);
    w = W("/www/empty", 0x41EDU, 2U, "0", "0", 0U, 0U, 1100000000U, 123456U);
    expect(d, &w);
    w = W("/empty.txt", 0x81A4U, 1U, "1001", "200", 0U, 1U, 1100000000U, 123456U);
    expect(d, &w);
    w = W("/home/one.txt", 0x81A0U, 1U, "1001", "200", 100U, 2U, 1200000000U, 0U);
    w.sbs = sbs;
    expect(d, &w);
    ms_to(0x187U, 0xA1B2C3D4U);
    w = W("/home/alice/notes", 0x8180U, 1U, "1002", "300", 3U * sbs + 17U, 3U, g_ex_sec, g_ex_us);
    w.sbs = sbs;
    expect(d, &w);
    w = W("/www/index.html", 0x81A4U, 2U, "1003", "300", sbs, 4U, 1200000000U, 0U);
    w.sbs = sbs;
    expect(d, &w);
    w = W("/www/index-again.html", 0x81A4U, 2U, "1003", "300", sbs, 4U, 1200000000U, 0U);
    w.sbs = sbs;
    expect(d, &w);
    CHECK_EQ(t_lookup("/www/index.html", d), t_lookup("/www/index-again.html", d),
             "the hard link is the same inode");
    w = W("/www/big.bin", 0x81EDU, 1U, "1003", "300", (16U + sbs / 4U + 40U) * sbs + 5U, 5U,
          MIG_TIME_MAX, 7U);
    w.sbs = sbs;
    expect(d, &w);
    w = W("/home/sparse", 0x81A4U, 1U, "1001", "200", 30U * sbs, 6U, 1200000000U, 0U);
    w.sbs = sbs; w.hole_from = 3U; w.hole_to = 20U;
    expect(d, &w);
    w = W("/home/sparse-end", 0x81A4U, 1U, "1001", "200", 24U * sbs + 3U, 7U, 1200000000U, 0U);
    w.sbs = sbs; w.hole_from = 20U; w.hole_to = 25U;
    expect(d, &w);

    ino = t_lookup("/home/link-to-notes", d);
    CHECK(ino != 0U, "the symbolic link is there");
    CHECK_EQ(ufsd_fs_ino_read(d, ino, &di), UFSD_RC_OK, "its inode reads");
    CHECK_EQ((unsigned)di.mode, 0xA1FFU, "its mode");
    CHECK_EQ(ufsd_fs_link_read(d, &di, buf, sizeof buf, &len), UFSD_RC_OK, "its target reads");
    CHECK(strcmp(buf, "alice/notes") == 0, "the target of the link");
    ino = t_lookup("/www/up", d);
    CHECK_EQ(ufsd_fs_ino_read(d, ino, &di), UFSD_RC_OK, "the second link reads");
    CHECK_EQ(ufsd_fs_link_read(d, &di, buf, sizeof buf, &len), UFSD_RC_OK, "its target reads");
    CHECK(strcmp(buf, "/home/one.txt") == 0, "the absolute target of the link");
    CHECK(t_lookup("/etc/passwd", d) != 0U && t_lookup("/etc/group", d) != 0U,
          "UFSFMT's /etc is still there");
    t_unmount(0);
}

static void
check_full(unsigned sbs)
{
    RUN_RES        r;
    MIG_IDS       *ids;
    unsigned char *before;
    unsigned       before_len;
    char           what[100];

    build_tree(sbs);
    before_len = s_bs * s_nrec;
    before = (unsigned char *)malloc(before_len);
    memcpy(before, s_img, before_len);
    t_format(TNREC * 4U, 8192U, 1, "", "", 0U, 0U);

    ids = ids_all();
    CHECK(convert(ids, 0U, &r), "the run");
    snprintf(what, sizeof what, "block size %u: the plan goes through, with the time of 2038 as a warning", sbs);
    CHECK_EQ(r.plan_rc, MIG_RC_WARN, what);
    CHECK_EQ(r.copy_rc, MIG_RC_WARN, "the copy ends with the same warning");
    CHECK_EQ(r.res.dirs, 4U, "four directories");
    CHECK_EQ(r.res.files, 7U, "seven files");
    CHECK_EQ(r.res.symlinks, 2U, "two symbolic links");
    CHECK_EQ(r.res.hardlinks, 1U, "one further name of a file");
    CHECK_EQ(r.res.clamped, 1U, "one time after 2038");
    CHECK_EQ(r.res.skipped, 0U, "nothing left out");
    CHECK_EQ(r.res.written, 1U, "the copy wrote");
    CHECK_EQ(said("UFSMIG116W"), 1U, "the warning about 2038 is given once");
    CHECK_EQ(said("UFSMIG1"), said("UFSMIG115I") + said("UFSMIG116W"),
             "and nothing else is said");

    verify_tree(sbs);
    CHECK_EQ(check_image("the converted target"), 0U, "the checker of the host tests finds nothing");
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");
    CHECK(memcmp(before, s_img, before_len) == 0, "the source is byte for byte what it was");
    free(before);
    mig_ids_free(ids);
}

/* ============================================================
** A small tree for the rest
** ============================================================ */
static void
build_small(void)
{
    TV t = V1(1100000000U, 0U);
    unsigned d;

    s_format(1024U, 4096U, 8U);
    d = s_dir(2U, "data", 0755U, "IBMUSER", "STAFF", t);
    s_file(d, "a.txt", 0644U, 2500U, 9U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    s_file(2U, "b.txt", 0600U, 10U, 10U, "ALICE", "DEV", t, t, t, 0U, 0U);
    s_file(2U, "c.txt", 0600U, 10U, 11U, "BOB", "DEV", t, t, t, 0U, 0U);
    s_file(2U, "d.txt", 0600U, 10U, 12U, "CAROL", "OPS", t, t, t, 0U, 0U);
}

static unsigned char *
save_target(void)
{
    unsigned char *c = (unsigned char *)malloc((size_t)g_nrec * BSZ);

    memcpy(c, g_img, (size_t)g_nrec * BSZ);
    return c;
}

static void
check_missing_names(void)
{
    RUN_RES        r;
    MIG_IDS       *ids = mig_ids_new();
    unsigned char *saved;
    static const char pw[] = "ibmuser:x:1001:200:Mike:/:\n";
    static const char gr[] = "staff:x:200:\n";

    build_small();
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    saved = save_target();
    g_writes = 0U;
    mig_ids_text(ids, MIG_PASSWD, pw, (unsigned)strlen(pw), NULL, NULL);
    mig_ids_text(ids, MIG_GROUP, gr, (unsigned)strlen(gr), NULL, NULL);

    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "a name without an entry refuses the plan");
    CHECK_EQ(r.copy_rc, -1, "and no copy follows");
    CHECK_EQ(said("UFSMIG120E"), 3U, "three owners are named: ALICE, BOB, CAROL");
    CHECK_EQ(said("UFSMIG121E"), 2U, "two groups: DEV and OPS");
    CHECK(said_text("UFSMIG120E", "ALICE") && said_text("UFSMIG120E", "BOB")
          && said_text("UFSMIG120E", "CAROL"), "each owner is listed");
    CHECK(said_text("UFSMIG121E", "DEV") && said_text("UFSMIG121E", "OPS"),
          "each group is listed");
    CHECK_EQ(said("UFSMIG122E"), 1U, "and the count is said once");
    CHECK_EQ(r.res.missing, 5U, "five names");
    CHECK_EQ(g_writes, 0U, "nothing was written to the target");
    CHECK(memcmp(saved, g_img, (size_t)g_nrec * BSZ) == 0, "the target is byte for byte what it was");

    /* The same with CHECK is the same answer. */
    CHECK(convert(ids, MIG_CHECK, &r), "CHECK");
    CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "CHECK refuses too");

    /* And NOBODY takes the five. */
    CHECK(convert(ids, MIG_NOBODY, &r), "NOBODY");
    CHECK_EQ(r.plan_rc, MIG_RC_OK, "NOBODY lets the plan through");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "and the copy");
    CHECK_EQ(r.res.mapped, 5U, "five names are mapped to 65534");
    CHECK_EQ(said("UFSMIG123I"), 5U, "and each is said");
    CHECK(t_mount(0), "the target mounts");
    {
        UFSD_DINODE di;
        unsigned    ino = t_lookup("/c.txt", &g_disk);

        CHECK_EQ(ufsd_fs_ino_read(&g_disk, ino, &di), UFSD_RC_OK, "c.txt reads");
        CHECK(strcmp(di.owner, "65534") == 0 && strcmp(di.group, "65534") == 0,
              "its owner and group are 65534");
        ino = t_lookup("/data/a.txt", &g_disk);
        CHECK_EQ(ufsd_fs_ino_read(&g_disk, ino, &di), UFSD_RC_OK, "a.txt reads");
        CHECK(strcmp(di.owner, "1001") == 0 && strcmp(di.group, "200") == 0,
              "a name with an entry keeps it");
    }
    t_unmount(0);
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");
    free(saved);
    mig_ids_free(ids);
}

static void
check_check_writes_nothing(void)
{
    RUN_RES        r;
    MIG_IDS       *ids = ids_all();
    unsigned char *saved;

    build_small();
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    {
        static const char pw[] = "carol:x:1004:400::\n";
        static const char gr[] = "ops:x:400:\n";

        mig_ids_text(ids, MIG_PASSWD, pw, (unsigned)strlen(pw), NULL, NULL);
        mig_ids_text(ids, MIG_GROUP, gr, (unsigned)strlen(gr), NULL, NULL);
    }
    saved = save_target();
    g_writes = 0U;
    CHECK(convert(ids, MIG_CHECK, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_OK, "CHECK says it would go through");
    CHECK_EQ(r.copy_rc, -1, "and does not copy");
    CHECK_EQ(g_writes, 0U, "nothing was written");
    CHECK(memcmp(saved, g_img, (size_t)g_nrec * BSZ) == 0, "the target is byte for byte what it was");
    CHECK_EQ(r.res.files, 4U, "and it counted the four files");
    free(saved);
    mig_ids_free(ids);
}

static void
check_target_names_and_precedence(void)
{
    RUN_RES  r;
    MIG_IDS *ids;
    UFSD_DINODE di;
    static const char pw[] = "ibmuser:x:7777:777::\n";

    /* The target's /etc has IBMUSER 1001 and STAFF 200; the job's passwd
    ** has ibmuser again, and comes first. */
    ids = mig_ids_new();
    mig_ids_text(ids, MIG_PASSWD, pw, (unsigned)strlen(pw), NULL, NULL);
    s_format(1024U, 4096U, 8U);
    s_file(2U, "x", 0644U, 5U, 1U, "IBMUSER", "STAFF", V1(1U, 0U), V1(1U, 0U), V1(1U, 0U), 0U, 0U);
    t_format(TNREC, 8192U, 1, "IBMUSER", "STAFF", 1001U, 200U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_OK, "the names of the target's /etc are found");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "and it converts");
    CHECK(t_mount(0), "mounts");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, t_lookup("/x", &g_disk), &di), UFSD_RC_OK, "reads");
    CHECK(strcmp(di.owner, "7777") == 0, "the job's passwd wins over the target's");
    CHECK(strcmp(di.group, "200") == 0, "a group comes from the target's group file");
    t_unmount(0);
    mig_ids_free(ids);

    /* Without the job's names only the target's. */
    ids = mig_ids_new();
    t_format(TNREC, 8192U, 1, "IBMUSER", "STAFF", 1001U, 200U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "converts");
    CHECK(t_mount(0), "mounts");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, t_lookup("/x", &g_disk), &di), UFSD_RC_OK, "reads");
    CHECK(strcmp(di.owner, "1001") == 0, "the target's passwd");
    t_unmount(0);
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");
    mig_ids_free(ids);
}

static void
check_target_not_empty(void)
{
    RUN_RES        r;
    MIG_IDS       *ids = ids_all();
    unsigned char *saved;
    TV             t = V1(1100000000U, 0U);
    unsigned       etc;

    /* A source with an /etc of its own: it joins the target's. */
    s_format(1024U, 4096U, 8U);
    etc = s_dir(2U, "etc", 0750U, "IBMUSER", "STAFF", t);
    s_file(etc, "hosts", 0644U, 30U, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    s_file(2U, "top", 0644U, 30U, 2U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "a source /etc joins UFSFMT's");
    CHECK_EQ(r.res.dirs, 0U, "and is not a new directory");
    CHECK(t_mount(0), "mounts");
    CHECK(t_lookup("/etc/hosts", &g_disk) != 0U && t_lookup("/etc/passwd", &g_disk) != 0U
          && t_lookup("/etc/group", &g_disk) != 0U, "hosts, passwd and group are in /etc");
    {
        UFSD_DINODE di;

        CHECK_EQ(ufsd_fs_ino_read(&g_disk, t_lookup("/etc", &g_disk), &di), UFSD_RC_OK, "etc reads");
        CHECK_EQ((unsigned)di.mode, 0x41E8U, "/etc takes the mode of the source's");
        CHECK_EQ((unsigned)di.nlink, 2U, "and keeps its count");
    }
    t_unmount(0);
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");

    /* The target now holds files. */
    saved = save_target();
    g_writes = 0U;
    CHECK(convert(ids, 0U, &r), "the second run");
    CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "a target with files is refused");
    CHECK_EQ(r.copy_rc, -1, "no copy");
    CHECK(said("UFSMIG101E") >= 2U, "what it holds is listed");
    CHECK(said_text("UFSMIG101E", "/top") && said_text("UFSMIG101E", "/etc/hosts"),
          "/top and /etc/hosts");
    CHECK_EQ(said("UFSMIG102E"), 1U, "and the refusal said once");
    CHECK_EQ(g_writes, 0U, "nothing was written");
    CHECK(memcmp(saved, g_img, (size_t)g_nrec * BSZ) == 0, "the target is as it was");
    free(saved);

    /* A target without /etc is empty too. */
    t_format(TNREC, 8192U, 0, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the third run");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "a target of only a root directory is converted");
    CHECK(t_mount(0), "mounts");
    CHECK(t_lookup("/etc/hosts", &g_disk) != 0U, "/etc/hosts came with the tree");
    t_unmount(0);
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");
    mig_ids_free(ids);
}

static void
check_collision(void)
{
    RUN_RES        r;
    MIG_IDS       *ids = ids_all();
    unsigned char *saved;
    TV             t = V1(1100000000U, 0U);
    unsigned       etc;

    s_format(1024U, 4096U, 8U);
    etc = s_dir(2U, "etc", 0755U, "IBMUSER", "STAFF", t);
    s_file(etc, "passwd", 0644U, 30U, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    s_file(etc, "group", 0644U, 30U, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    saved = save_target();
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "files that collide with UFSFMT's are refused");
    CHECK_EQ(said("UFSMIG112E"), 2U, "both are named");
    CHECK_EQ(said("UFSMIG114E"), 1U, "and counted");
    CHECK(memcmp(saved, g_img, (size_t)g_nrec * BSZ) == 0, "the target is as it was");
    free(saved);
    mig_ids_free(ids);
}

static void
check_too_small(void)
{
    RUN_RES   r;
    MIG_IDS  *ids = ids_all();
    TV        t = V1(1100000000U, 0U);
    unsigned  i;
    char      name[16];
    unsigned  d;

    /* Inodes: 64 files into a target of 16 inodes. */
    s_format(1024U, 4096U, 16U);
    d = s_dir(2U, "many", 0755U, "IBMUSER", "STAFF", t);
    for (i = 0U; i < 64U; i++) {
        snprintf(name, sizeof name, "f%02u", i);
        s_file(d, name, 0644U, 5U, i, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    }
    t_format(256U, 65536U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "too few inodes");
    CHECK_EQ(said("UFSMIG130E"), 1U, "is said");
    CHECK_EQ(r.res.written, 0U, "nothing was written");

    /* Space: 2 MB of data into 1 MB. */
    s_format(4096U, 1024U, 4U);
    s_file(2U, "huge", 0644U, 2U * 1024U * 1024U, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    t_format(256U, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "too little space");
    CHECK_EQ(said("UFSMIG131E"), 1U, "is said");
    mig_ids_free(ids);
}

static void
check_skipped(void)
{
    RUN_RES   r;
    MIG_IDS  *ids = ids_all();
    TV        t = V1(1100000000U, 0U);
    unsigned  dev;

    s_format(1024U, 4096U, 8U);
    s_file(2U, "ok", 0644U, 5U, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    dev = s_nino++;
    s_set(dev, 0x2000U | 0600U, 1U, 0U, "IBMUSER", "STAFF", t, t, t);
    s_enter(2U, "tty0", dev);
    dev = s_symlink(2U, "bad", "x", "IBMUSER", "STAFF", t);
    put32(s_inode(dev) + 4U, 0U);               /* a link of size 0 */
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_WARN, "objects left out are a warning");
    CHECK_EQ(r.copy_rc, MIG_RC_WARN, "also for the copy");
    CHECK_EQ(r.res.skipped, 2U, "two objects");
    CHECK_EQ(said("UFSMIG113W"), 2U, "each is said once");
    CHECK_EQ(r.res.files, 1U, "the file is converted");
    CHECK(t_mount(0), "mounts");
    CHECK(t_lookup("/tty0", &g_disk) == 0U && t_lookup("/bad", &g_disk) == 0U
          && t_lookup("/ok", &g_disk) != 0U, "only the file is in the target");
    t_unmount(0);
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");
    mig_ids_free(ids);
}

static void
check_wide_and_deep(void)
{
    RUN_RES   r;
    MIG_IDS  *ids = ids_all();
    TV        t = V1(1100000000U, 0U);
    unsigned  i;
    unsigned  d;
    char      name[16];
    char      path[300];

    /* A directory of 100 entries (13 blocks of 8 at 512) and a chain of
    ** 40 directories one inside the other. */
    s_format(512U, 16384U, 64U);
    d = s_dir(2U, "wide", 0755U, "IBMUSER", "STAFF", t);
    for (i = 0U; i < 100U; i++) {
        snprintf(name, sizeof name, "file-%03u", i);
        s_file(d, name, 0644U, i * 3U, i, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    }
    d = 2U;
    strcpy(path, "");
    for (i = 0U; i < 40U; i++) {
        snprintf(name, sizeof name, "d%02u", i);
        d = s_dir(d, name, 0755U, "IBMUSER", "STAFF", t);
        strcat(path, "/");
        strcat(path, name);
    }
    s_file(d, "bottom", 0644U, 700U, 77U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "converts");
    CHECK_EQ(r.res.dirs, 41U, "41 directories");
    CHECK_EQ(r.res.files, 101U, "101 files");
    CHECK(t_mount(0), "mounts");
    strcat(path, "/bottom");
    {
        WANT w = W(path, 0x81A4U, 1U, "1001", "200", 700U, 77U, 1100000000U, 0U);

        w.sbs = 512U;
        expect(&g_disk, &w);
        w = W("/wide/file-099", 0x81A4U, 1U, "1001", "200", 297U, 99U, 1100000000U, 0U);
        w.sbs = 512U;
        expect(&g_disk, &w);
    }
    t_unmount(0);
    CHECK_EQ(fsck_findings(), 0U, "UFSFSCK finds nothing");
    mig_ids_free(ids);
}

/* ============================================================
** The reader and the names on their own
** ============================================================ */
static void
check_reader(void)
{
    MIG_SRC  *s;
    MIG_INODE in;

    /* Not format 1. */
    s_format(1024U, 256U, 4U);
    memset(s_rec(0), 0, 8U);
    CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_NOTF1, "a zero boot block is not format 1");
    put16(s_rec(0), 2U);
    put16(s_rec(0) + 2U, 0xFFFEU);
    CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_NOTF1, "a wrong check word is not format 1");
    put16(s_rec(0) + 2U, 0xFFFDU);
    CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_OK, "the boot block of format 1");
    migs_close(s);
    CHECK_EQ(migs_open(&s, s_read, NULL, 2048U), MIGS_BADSB, "a block size that is not the data set's");
    put32(s_rec(1) + 4U, 0U);
    CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_BADSB, "a volume of no records");
    put32(s_rec(1) + 4U, 256U);
    put32(s_rec(1) + 0x1F8U, 3U);
    CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_BADSB, "an inode list that is not at record 2");
    put32(s_rec(1) + 0x1F8U, 2U);
    put32(s_rec(1), 256U);
    CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_BADSB, "a data area outside the volume");
    put32(s_rec(1), 6U);

    /* The times. */
    {
        TV        v1 = V1(1500000000U, 999999U);
        TV        v2 = V2(0x00000187U, 0xA1B2C3D4U);
        TV        edge = V1(0x7FFFFFFFU, 5U);
        TV        past = V1(0x80000000U, 5U);
        TV        zero_t = V1(0U, 0U);
        TV        huge = V2(0x7FFFFFFFU, 0xFFFFFFFFU);

        CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_OK, "opens");
        s_set(3U, 0x8000U, 1U, 0U, "A", "B", v1, v2, edge);
        CHECK_EQ(migs_inode(s, 3U, &in), MIGS_OK, "an inode reads");
        CHECK_EQ(in.sec[MIG_T_CTIME], 1500000000U, "v1 seconds");
        CHECK_EQ(in.usec[MIG_T_CTIME], 999999U, "v1 microseconds");
        ms_to(0x187U, 0xA1B2C3D4U);
        CHECK_EQ(in.sec[MIG_T_MTIME], g_ex_sec, "v2 seconds");
        CHECK_EQ(in.usec[MIG_T_MTIME], g_ex_us, "v2 microseconds");
        CHECK_EQ(in.sec[MIG_T_ATIME], 0x7FFFFFFFU, "the last second is kept");
        CHECK_EQ((unsigned)in.clamped, 0U, "and not counted");
        migs_close(s);                  /* the inode record is cached */
        s_set(3U, 0x8000U, 1U, 0U, "A", "B", past, zero_t, huge);
        CHECK_EQ(migs_open(&s, s_read, NULL, 1024U), MIGS_OK, "opens again");
        CHECK_EQ(migs_inode(s, 3U, &in), MIGS_OK, "another inode reads");
        CHECK_EQ(in.sec[MIG_T_CTIME], 0x7FFFFFFFU, "a second past it is the last");
        CHECK_EQ(in.usec[MIG_T_CTIME], 5U, "with its microseconds");
        CHECK_EQ(in.sec[MIG_T_MTIME], 0U, "zero is zero");
        CHECK_EQ(in.sec[MIG_T_ATIME], 0x7FFFFFFFU, "milliseconds of the year 2^47 are the last second");
        CHECK_EQ((unsigned)in.clamped, 2U, "two times were cut");
        CHECK_EQ(migs_inode(s, 0U, &in), MIGS_BADINO, "inode 0 is no inode");
        CHECK_EQ(migs_inode(s, migs_ninodes(s) + 1U, &in), MIGS_BADINO, "nor one past the list");
        migs_close(s);
    }
}

static void
check_names(void)
{
    MIG_IDS *ids = mig_ids_new();
    unsigned id;

    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "", 0U), MIGI_OK, "an empty line");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "   # comment", 12U), MIGI_OK, "a comment");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "a:x:1", 5U), MIGI_BAD, "too few fields");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, ":x:1:2", 6U), MIGI_BAD, "no name");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "a:x:one:2", 9U), MIGI_BAD, "a uid that is not a number");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "a:x:1:two", 9U), MIGI_BAD, "a gid that is not a number");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "a:x:4294967296:2", 16U), MIGI_BAD, "a uid of 2^32");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "big:x:4294967295:2", 18U), MIGI_OK, "a uid of 2^32-1");
    CHECK(mig_ids_uid(ids, "BIG", &id) && id == 4294967295U, "and it is looked up");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "Mike:x:5:6", 10U), MIGI_OK, "a line without the rest");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "mike:x:9:9:again:/:", 19U), MIGI_OK, "the same name again");
    CHECK(mig_ids_uid(ids, "MIKE", &id) && id == 5U, "the first line counts");
    CHECK(mig_ids_uid(ids, "mike", &id) && id == 5U, "in any case");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "toolongname:x:1:1", 17U), MIGI_OK, "a name of 11 characters");
    CHECK(!mig_ids_uid(ids, "TOOLONGNAME", &id), "is dropped");
    CHECK_EQ(mig_ids_line(ids, MIG_PASSWD, "pad:x:11:12:comment   ", 22U), MIGI_OK, "a padded record");
    CHECK(mig_ids_uid(ids, "PAD", &id) && id == 11U, "read");
    CHECK_EQ(mig_ids_line(ids, MIG_GROUP, "grp:x:50:", 9U), MIGI_OK, "a group");
    CHECK_EQ(mig_ids_line(ids, MIG_GROUP, "g2:x", 4U), MIGI_BAD, "a group of two fields");
    CHECK(mig_ids_gid(ids, "grp", &id) && id == 50U, "the group is found");
    CHECK(mig_ids_gid(ids, "mike", &id) && id == 6U, "a group that is a user takes the user's gid");
    CHECK(mig_ids_gid(ids, "", &id) && id == 0U, "no group is root");
    CHECK(mig_ids_uid(ids, "", &id) && id == 0U, "no owner is root");
    CHECK(!mig_ids_uid(ids, "NOBODY", &id), "an unknown owner has no id");
    CHECK(!mig_ids_gid(ids, "NOGROUP", &id), "nor an unknown group");
    mig_ids_free(ids);

    {
        MIG_IDS *t = mig_ids_new();
        static const char text[] = "a:x:1:1\nbad\n\nb:x:2:2\n  \nworse:x:q:1\n";

        CHECK_EQ(mig_ids_text(t, MIG_PASSWD, text, (unsigned)sizeof text - 1U, NULL, NULL), 2,
                 "a text counts its bad lines");
        CHECK(mig_ids_uid(t, "b", &id) && id == 2U, "the good ones are read");
        mig_ids_free(t);
    }
}

static void
check_failures(void)
{
    RUN_RES   r;
    MIG_IDS  *ids = ids_all();
    TV        t = V1(1100000000U, 0U);
    unsigned  d;
    unsigned  file;
    unsigned  phys;
    UFSD_FSSTAT st;

    /* The target fills up in the middle of the copy: the plan could not know
    ** (it counts the data, not the indirect blocks). */
    s_format(4096U, 1024U, 4U);
    t_format(256U, 65536U, 1, "", "", 0U, 0U);
    CHECK(t_mount(0), "mounts");
    ufsd_fs_stat(&g_disk, &st);
    file = (st.bfree * g_disk.f2->frag + g_disk.f2->nffree - 1U) * 1024U;
    t_unmount(0);
    s_file(2U, "full", 0644U, file, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_OK, "the plan counts the data and lets it through");
    CHECK_EQ(r.copy_rc, MIG_RC_FAILED, "the copy fails for want of space");
    CHECK_EQ(said("UFSMIG150E"), 1U, "and says so once");
    CHECK(said_text("UFSMIG150E", "NO SPACE"), "with the reason");
    CHECK_EQ(said("UFSMIG152E"), 1U, "and that the target is incomplete");
    CHECK_EQ(r.res.written, 1U, "it was written to");

    /* A record of the source that cannot be read: in a directory, the plan
    ** stops; in the data of a file, the copy stops. */
    s_format(1024U, 4096U, 8U);
    d = s_dir(2U, "dir", 0755U, "IBMUSER", "STAFF", t);
    file = s_file(d, "f", 0644U, 3000U, 5U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    phys = get32(s_inode(file) + 0x34U + 4U);       /* its second block */
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    s_fail = phys;
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_OK, "the plan reads no data");
    CHECK_EQ(r.copy_rc, MIG_RC_FAILED, "a data block that cannot be read fails the copy");
    CHECK(said_text("UFSMIG111E", "/dir/f"), "and the message names the file");
    s_fail = get32(s_inode(d) + 0x34U);             /* the block of /dir */
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_FAILED, "a directory that cannot be read fails the plan");
    CHECK_EQ(r.res.written, 0U, "and nothing was written");
    CHECK(said_text("UFSMIG111E", "/dir"), "and the message names it");
    s_fail = 0U;

    /* A block pointer outside the volume, as a damaged disk has it (the
    ** indirect block of a file written over by data): the plan, which reads no
    ** data, does not see it; the copy stops, names the file and says that the
    ** target is incomplete.  The source is only read. */
    s_format(1024U, 4096U, 8U);
    file = s_file(2U, "f", 0644U, 24U * 1024U, 5U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    phys = get32(s_inode(file) + 0x34U + 64U);      /* its indirect block */
    put32(s_rec(phys) + 4U, 4096U + 7U);            /* the second block of it */
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_OK, "the plan reads no data");
    CHECK_EQ(r.copy_rc, MIG_RC_FAILED, "an indirect pointer outside the volume fails the copy");
    CHECK(said_text("UFSMIG111E", "/f: A BLOCK POINTER IS OUTSIDE THE VOLUME"), "and the message names the file and the cause");
    CHECK_EQ(said("UFSMIG152E"), 1U, "and that the target is incomplete");
    put32(s_inode(file) + 0x34U + 64U, 4096U + 3U); /* the indirect block itself */
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.copy_rc, MIG_RC_FAILED, "an indirect block outside the volume fails the copy");
    CHECK(said_text("UFSMIG111E", "/f: A BLOCK POINTER IS OUTSIDE THE VOLUME"), "with the same cause");
    mig_ids_free(ids);

    /* An id that UFSD_DINODE cannot carry (more than eight digits) is refused
    ** with the name, before anything is written. */
    {
        static const char pw[] = "ibmuser:x:123456789:200::\n";
        static const char gr[] = "staff:x:200:\n";

        ids = mig_ids_new();
        mig_ids_text(ids, MIG_PASSWD, pw, (unsigned)strlen(pw), NULL, NULL);
        mig_ids_text(ids, MIG_GROUP, gr, (unsigned)strlen(gr), NULL, NULL);
        s_format(1024U, 4096U, 8U);
        s_file(2U, "x", 0644U, 5U, 1U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
        t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
        CHECK(convert(ids, 0U, &r), "the run");
        CHECK_EQ(r.plan_rc, MIG_RC_REFUSED, "an id of nine digits is refused");
        CHECK_EQ(said("UFSMIG124E"), 1U, "once");
        CHECK(said_text("UFSMIG124E", "IBMUSER") && said_text("UFSMIG124E", "123456789"),
              "with the name and the id");
        CHECK_EQ(r.res.written, 0U, "nothing was written");
        mig_ids_free(ids);
    }
}

/* A chain of n directories below the root, names of one character. */
static void
s_chain(unsigned n)
{
    TV       t = V1(1100000000U, 0U);
    unsigned d = 2U;
    unsigned i;

    s_format(512U, 16384U, 64U);
    for (i = 0U; i < n; i++)
        d = s_dir(d, "d", 0755U, "IBMUSER", "STAFF", t);
    t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
}

/* 127 directories one inside the other convert, the 128th is refused, and the
** message says so although its path is longer than 255 characters. */
static void
check_depth(void)
{
    RUN_RES  r;
    MIG_IDS *ids = ids_all();

    s_chain(127U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.copy_rc, MIG_RC_OK, "127 directories below the root convert");
    CHECK_EQ(r.res.dirs, 127U, "all of them");
    s_chain(128U);
    CHECK(convert(ids, 0U, &r), "the run");
    CHECK_EQ(r.plan_rc, MIG_RC_FAILED, "the 128th is refused");
    CHECK_EQ(r.res.written, 0U, "and nothing was written");
    CHECK(said_text("UFSMIG111E", ": DIRECTORIES ARE NESTED MORE THAN 127 DEEP"),
          "and the message names the levels below the root");
    mig_ids_free(ids);
}

static void
check_statements(void)
{
    CHECK_EQ(mig_statements(0, 0), MIG_RC_OK, "good statements go on");
    CHECK_EQ(mig_statements(0, 1), MIG_RC_WARN, "HELP ends with 4");
    CHECK_EQ(mig_statements(8, 0), MIG_RC_REFUSED, "a statement error ends with 8");
    CHECK_EQ(mig_statements(8, 1), MIG_RC_REFUSED, "also when HELP is given");
}

/* The close of the copy writes the superblock with the clean mark: a write that
** fails there is the failure of the step. */
static void
check_close(void)
{
    MIG_IDS *ids = ids_all();
    TV       t = V1(1100000000U, 0U);
    unsigned fail;

    s_format(1024U, 4096U, 8U);
    s_file(2U, "f", 0644U, 3000U, 5U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);

    for (fail = 0U; fail <= 1U; fail++) {
        MIG_SRC *src;
        MIG_CTX *c;
        MIG_RES  res;
        int      rc;

        t_format(TNREC, 8192U, 1, "", "", 0U, 0U);
        g_nline = 0U;
        memset(&res, 0, sizeof res);
        CHECK_EQ(migs_open(&src, s_read, NULL, s_bs), MIGS_OK, "the source opens");
        c = mig_new(src, ids, 0U, say, NULL, &res);
        CHECK(t_mount(0), "mounts read-only");
        CHECK_EQ(mig_plan(c, &g_disk), MIG_RC_OK, "the plan");
        t_unmount(0);
        CHECK(t_mount(1), "mounts read/write");
        rc = mig_copy(c, &g_disk);
        CHECK_EQ(rc, MIG_RC_OK, "the copy");

        g_wfail = fail;
        rc = mig_close(c, &g_disk, rc);
        g_wfail = 0U;
        CHECK_EQ(rc, fail ? MIG_RC_FAILED : MIG_RC_OK,
                 fail ? "a close that cannot write fails the step" : "a close that writes");
        CHECK_EQ(said("UFSMIG152E"), fail, "UFSMIG152E says the target is incomplete");
        (void)ufsd_bc_detach(&g_stc, &g_disk);
        (void)ufsd_cg_detach(&g_stc, &g_disk);
        ufsd_f2_umount(&g_disk);

        CHECK(t_mount(0), "mounts again");
        CHECK_EQ((unsigned)g_disk.f2->clean, fail ? 0U : 1U,
                 fail ? "the target is not clean" : "the target is clean");
        t_unmount(0);
        mig_free(c);
        migs_close(src);
    }
    mig_ids_free(ids);
}

/* A block of the target that cannot be read, each read of the plan in turn.
** The check for an empty target reads the root directory, /etc and the inodes
** of passwd and group: a failure there ends the run (UFSMIG100E).  After it the
** two files are looked up and read: a failure there leaves the file out
** (UFSMIG104W) and the run goes on.  Nothing is written in either case. */
static void
check_target_unreadable(void)
{
    MIG_IDS *ids = ids_all();
    TV       t = V1(1100000000U, 0U);
    unsigned n;
    unsigned stopped = 0U;      /* runs that ended with UFSMIG100E           */
    unsigned passwd = 0U;       /* runs that left out /etc/passwd            */
    unsigned group = 0U;        /* ... and /etc/group                        */
    unsigned other = 0U;        /* runs that did neither, or in another order */
    unsigned left = 0U;

    s_format(1024U, 4096U, 8U);
    s_file(2U, "f", 0644U, 3000U, 5U, "IBMUSER", "STAFF", t, t, t, 0U, 0U);
    t_format(TNREC, 8192U, 1, "IBMUSER", "STAFF", 1001U, 200U);
    g_writes = 0U;

    for (n = 1U; n < 200U && left == 0U; n++) {
        MIG_SRC *src;
        MIG_CTX *c;
        MIG_RES  res;
        int      rc;

        g_nline = 0U;
        memset(&res, 0, sizeof res);
        CHECK_EQ(migs_open(&src, s_read, NULL, s_bs), MIGS_OK, "the source opens");
        c = mig_new(src, ids, 0U, say, NULL, &res);
        CHECK(t_mount(0), "mounts read-only");
        g_rfail = n;
        rc = mig_plan(c, &g_disk);
        left = g_rfail;                 /* not 0: the plan has fewer reads */
        g_rfail = 0U;

        if (left != 0U) {
            CHECK_EQ(rc, MIG_RC_OK, "no read failed: the plan goes through");
            CHECK_EQ(said("UFSMIG100E") + said("UFSMIG104W"), 0U, "and neither message comes");
        } else if (rc == MIG_RC_FAILED && said("UFSMIG100E") == 1U
                   && said("UFSMIG104W") == 0U && passwd + group == 0U) {
            stopped++;
        } else if (rc == MIG_RC_OK && said("UFSMIG100E") == 0U
                   && said("UFSMIG104W") == 1U) {
            if (said_text("UFSMIG104W", "/etc/passwd")) passwd++;
            else if (said_text("UFSMIG104W", "/etc/group")) group++;
            else other++;
        } else {
            other++;
        }
        t_unmount(0);
        mig_free(c);
        migs_close(src);
    }
    CHECK(left != 0U, "every read of the plan had its turn");
    CHECK(stopped >= 6U, "the check stops for the inode and the entries of / and /etc, and the inodes of passwd and group");
    CHECK(passwd != 0U, "a later read leaves /etc/passwd out");
    CHECK(group != 0U, "and /etc/group");
    CHECK_EQ(other, 0U, "no failed read passes without its message");
    CHECK_EQ(g_writes, 0U, "nothing was written to the target");
    mig_ids_free(ids);
}

int
main(void)
{
    check_reader();
    check_names();
    check_full(512U);
    check_full(1024U);
    check_full(4096U);
    check_missing_names();
    check_check_writes_nothing();
    check_target_names_and_precedence();
    check_target_not_empty();
    check_target_unreadable();
    check_collision();
    check_too_small();
    check_skipped();
    check_wide_and_deep();
    check_failures();
    check_depth();
    check_statements();
    check_close();
    free(g_img);
    free(s_img);
    return mbt_test_summary("TSTUFSMG");
}
