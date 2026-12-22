/* Q4CHECK.C - let the spike allocator write a UFS1 image and run a test life
**             on it (ufsd#230, step B1)
**
** SPIKE CODE, host only. Under the allocator of q3-size sits a memory disk;
** above it this program plays the part of the file system layer UFSD will
** have: inode table, directories, symbolic links, link counts, file data. It
** keeps its own model of the tree (names, types, sizes, content rule) and
** writes, after the run,
**   - the image as the allocator left it (host order),
**   - the same image as big-endian UFS1 (ffsbe.c),
**   - the manifest of the model: one line per path with type, mode, link
**     count, size and the SHA-256 of the content or the link target,
** for fsck_ffs and for the read-only mount under Linux to be compared with.
**
** Usage: q4check OUTDIR [pseudo|makefs] [SIZE_MB] [NSLOTS]
**   pseudo   1 MB pseudo cylinders, 16 MB groups (the layout of the spike)
**   makefs   32 KB cylinders as makefs writes them (the fallback geometry)
**
** Exit code 0 = the run finished and the harness's own read-back agrees with
** the model; the verdict on the image is fsck_ffs's and Linux's.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ffs.h"
#include "ffsbe.h"

int ffs_truncate(struct ffs *f, u32 ino, struct dinode *ip, u32 length);

/* ---- sha-256 ------------------------------------------------------ */
struct sha { u32 h[8]; u8 buf[64]; u32 n; unsigned long long len; };

static const u32 K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void
sha_block(struct sha *s, const u8 *p)
{
    u32 w[64], a, b, c, d, e, f, g, h, t1, t2;
    int i;

    for (i = 0; i < 16; i++)
        w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 |
               (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (; i < 64; i++)
        w[i] = (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10)) +
               w[i - 7] +
               (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) +
               w[i - 16];
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) +
             K256[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) +
             ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void
sha_init(struct sha *s)
{
    static const u32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                               0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };

    memcpy(s->h, iv, sizeof(iv));
    s->n = 0;
    s->len = 0;
}

static void
sha_add(struct sha *s, const u8 *p, u32 n)
{
    s->len += n;
    while (n > 0) {
        u32 k = 64 - s->n < n ? 64 - s->n : n;

        memcpy(s->buf + s->n, p, k);
        s->n += k; p += k; n -= k;
        if (s->n == 64) {
            sha_block(s, s->buf);
            s->n = 0;
        }
    }
}

static void
sha_hex(struct sha *s, char *out)
{
    unsigned long long bits = s->len * 8;
    u8 pad = 0x80, z = 0, lenb[8];
    int i;

    sha_add(s, &pad, 1);
    while (s->n != 56)
        sha_add(s, &z, 1);
    for (i = 0; i < 8; i++)
        lenb[i] = (u8)(bits >> (56 - 8 * i));
    sha_add(s, lenb, 8);
    for (i = 0; i < 8; i++)
        sprintf(out + 8 * i, "%08x", s->h[i]);
}

/* ---- memory disk -------------------------------------------------- */
static u8 *g_img;
static u32 g_bytes;
static unsigned long g_nr, g_nw;

static int
md_read(void *a, u32 dbn, void *buf, u32 size)
{
    (void)a;
    if (size > g_bytes || dbn > (g_bytes - size) / 512U) {
        fprintf(stderr, "read outside the disk: sector %u size %u\n", dbn, size);
        return 1;
    }
    memcpy(buf, g_img + (unsigned long)dbn * 512UL, size);
    g_nr++;
    return 0;
}

static int
md_write(void *a, u32 dbn, const void *buf, u32 size)
{
    (void)a;
    if (size > g_bytes || dbn > (g_bytes - size) / 512U) {
        fprintf(stderr, "write outside the disk: sector %u size %u\n", dbn, size);
        return 1;
    }
    memcpy(g_img + (unsigned long)dbn * 512UL, buf, size);
    g_nw++;
    return 0;
}

static struct ffs F;
static struct ffs_io IO = { md_read, md_write, NULL };
static unsigned g_seed = 12345;
static u32 g_time = 1700000000U;

#define FS (&F.fs)

static void
die(const char *what, int rc)
{
    fprintf(stderr, "FATAL: %s (rc %d)\n", what, rc);
    exit(2);
}

static u32
rnd(void)
{
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}

/* ---- the content rule of a file ------------------------------------ */
static u8
pat(u32 seed, u32 off)
{
    return (u8)(seed * 131U + off * 7U + (off >> 8) + (off >> 17) * 29U);
}

struct mn;
static u8 content(const struct mn *m, u32 off);

/* ---- inode table ---------------------------------------------------- */
static void
iget(u32 ino, struct dinode *ip)
{
    u8 buf[MAXBSIZE];
    u32 fsba = ino_to_fsba(FS, ino);

    if (md_read(NULL, fsbtodb(FS, fsba), buf, (u32)FS->fs_bsize))
        die("iget", 0);
    memcpy(ip, buf + (ino % (u32)FS->fs_inopb) * sizeof(*ip), sizeof(*ip));
}

static void
iput(u32 ino, const struct dinode *ip)
{
    u8 buf[MAXBSIZE];
    u32 fsba = ino_to_fsba(FS, ino);

    if (md_read(NULL, fsbtodb(FS, fsba), buf, (u32)FS->fs_bsize))
        die("iput read", 0);
    memcpy(buf + (ino % (u32)FS->fs_inopb) * sizeof(*ip), ip, sizeof(*ip));
    if (md_write(NULL, fsbtodb(FS, fsba), buf, (u32)FS->fs_bsize))
        die("iput write", 0);
}

/* block map for reading: frag address of logical block lbn, 0 = hole */
static u32
bmap(const struct dinode *ip, u32 lbn)
{
    u32 ni = (u32)FS->fs_nindir, l, nb, idx[3], k, lv;
    i32 ib[MAXBSIZE / 4];

    if (lbn < NDADDR)
        return (u32)ip->di_db[lbn];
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
        if (md_read(NULL, fsbtodb(FS, nb), ib, (u32)FS->fs_bsize))
            die("bmap", 0);
        nb = (u32)ib[idx[k]];
    }
    return nb;
}

static u32
stored(const struct dinode *ip, u32 lbn)
{
    if (lbn >= NDADDR || ip->di_size_lo >= ((lbn + 1) << FS->fs_bshift))
        return (u32)FS->fs_bsize;
    return fragroundup(FS, blkoff(FS, ip->di_size_lo));
}

/* read len bytes at off of a file (from the disk, not the model) */
static void
file_read(const struct dinode *ip, u32 off, u8 *dst, u32 len)
{
    u32 bs = (u32)FS->fs_bsize, lbn, nb, o, n;
    u8 blk[MAXBSIZE];

    while (len > 0) {
        lbn = off / bs;
        o = off % bs;
        n = bs - o < len ? bs - o : len;
        nb = bmap(ip, lbn);
        if (nb == 0) {
            memset(dst, 0, n);
        } else {
            if (md_read(NULL, fsbtodb(FS, nb), blk, stored(ip, lbn)))
                die("file_read", 0);
            memcpy(dst, blk + o, n);
        }
        dst += n; off += n; len -= n;
    }
}

/* set when a write may fail with "no space": the call then stops, keeps what
** was allocated and records the failure here (the scenario that fills the
** disk uses it); any other failure ends the run */
static int g_enospc_ok, g_enospc_hit;

/* write len bytes at off; src NULL means the content rule of `seed`. The
** file grows (blocks and fragments from the allocator) as far as needed. The
** allocator hands out blocks without clearing them (its contract), so this
** layer zeroes what lies between the old end of the file and the new data. */
static void
file_write(u32 ino, u32 off, const u8 *src, u32 seed, u32 len)
{
    struct dinode di;
    u32 bs = (u32)FS->fs_bsize, newsize, osz, lbn, bstart, endin, need, nb;
    u32 from, to, i, old_end, z, tail_lbn = 0, tail_off = 0;
    int rc, tail = 0, first = 1, hole;
    u8 blk[MAXBSIZE];

    iget(ino, &di);
    osz = di.di_size_lo;
    newsize = osz > off + len ? osz : off + len;
    if (off > osz && osz % bs != 0 && osz / bs < NDADDR && off / bs > osz / bs) {
        tail = 1;                       /* a short last block will be grown */
        tail_lbn = osz / bs;
        tail_off = osz % bs;
    }
    for (lbn = off / bs; lbn * bs < off + len; lbn++) {
        bstart = lbn * bs;
        endin = newsize - bstart < bs ? newsize - bstart : bs;
        need = lbn >= NDADDR ? bs : fragroundup(FS, endin);
        hole = bmap(&di, lbn) == 0;      /* a block never written (or cut away) */
        rc = ffs_balloc(&F, ino, &di, lbn, need, &nb);
        if (rc == FFS_ENOSPC && g_enospc_ok) {
            g_enospc_hit = 1;
            iput(ino, &di);
            return;
        }
        if (rc) {
            fprintf(stderr, "ffs_balloc: ino %u lbn %u need %u size %u db0 %d\n",
                    ino, lbn, need, di.di_size_lo, di.di_db[0]);
            die("ffs_balloc", rc);
        }
        if (first && tail) {            /* zero what the growth of the old tail added */
            u32 tb = (u32)di.di_db[tail_lbn];

            if (md_read(NULL, fsbtodb(FS, tb), blk, bs))
                die("tail read", 0);
            memset(blk + tail_off, 0, bs - tail_off);
            if (md_write(NULL, fsbtodb(FS, tb), blk, bs))
                die("tail write", 0);
        }
        first = 0;
        old_end = osz > bstart && !hole ? (osz - bstart < bs ? osz - bstart : bs) : 0;
        memset(blk, 0, sizeof(blk));
        if (md_read(NULL, fsbtodb(FS, nb), blk, need))
            die("file_write read", 0);
        from = off > bstart ? off - bstart : 0;
        to = off + len - bstart < bs ? off + len - bstart : bs;
        if (from > old_end)
            memset(blk + old_end, 0, from - old_end);
        for (i = from; i < to; i++)
            blk[i] = src ? src[bstart + i - off] : pat(seed, bstart + i);
        z = to > old_end ? to : old_end;
        if (z < need)
            memset(blk + z, 0, need - z);
        if (md_write(NULL, fsbtodb(FS, nb), blk, need))
            die("file_write write", 0);
        if (bstart + endin > di.di_size_lo)
            di.di_size_lo = bstart + endin;
    }
    di.di_mtime = di.di_ctime = (i32)++g_time;
    iput(ino, &di);
}

/* ---- directories ---------------------------------------------------- */
#define DIRBLKSIZ 512U
#define DT_DIR 4
#define DT_REG 8
#define DT_LNK 10
#define DIRSIZ(n) (8U + (((u32)(n) + 1U + 3U) & ~3U))

struct dent { u32 d_ino; u16 d_reclen; u8 d_type; u8 d_namlen; char d_name[4]; };

static void
dent_set(u8 *p, u32 ino, u32 reclen, int type, const char *name)
{
    struct dent *d = (struct dent *)p;
    u32 n = (u32)strlen(name);

    d->d_ino = ino;
    d->d_reclen = (u16)reclen;
    d->d_type = (u8)type;
    d->d_namlen = (u8)n;
    memset(p + 8, 0, reclen - 8);
    memcpy(p + 8, name, n);
}

static void
dir_init(u32 ino, u32 parent)
{
    u8 chunk[DIRBLKSIZ];

    memset(chunk, 0, sizeof(chunk));
    dent_set(chunk, ino, DIRSIZ(1), DT_DIR, ".");
    dent_set(chunk + DIRSIZ(1), parent, DIRBLKSIZ - DIRSIZ(1), DT_DIR, "..");
    file_write(ino, 0, chunk, 0, DIRBLKSIZ);
}

static u8 *
dir_slurp(u32 dino, u32 *size)
{
    struct dinode di;
    u8 *p;

    iget(dino, &di);
    *size = di.di_size_lo;
    p = (u8 *)malloc(*size ? *size : 1);
    file_read(&di, 0, p, *size);
    return p;
}

static void
dir_enter(u32 dino, const char *name, u32 ino, int type)
{
    u32 size, off, chunk, need = DIRSIZ(strlen(name));
    u8 *d = dir_slurp(dino, &size);
    u8 nc[DIRBLKSIZ];

    for (chunk = 0; chunk < size; chunk += DIRBLKSIZ) {
        for (off = chunk; off < chunk + DIRBLKSIZ;) {
            struct dent *e = (struct dent *)(d + off);
            u32 used = e->d_ino ? DIRSIZ(e->d_namlen) : 0;

            if (e->d_reclen - used >= need) {
                u32 rl = e->d_reclen;

                if (used) {
                    e->d_reclen = (u16)used;
                    dent_set(d + off + used, ino, rl - used, type, name);
                } else {
                    dent_set(d + off, ino, rl, type, name);
                }
                /* write the whole chunk back, as a buffer would */
                file_write(dino, chunk, d + chunk, 0, DIRBLKSIZ);
                free(d);
                return;
            }
            off += e->d_reclen;
        }
    }
    memset(nc, 0, sizeof(nc));
    dent_set(nc, ino, DIRBLKSIZ, type, name);
    file_write(dino, size, nc, 0, DIRBLKSIZ);
    free(d);
}

static void
dir_remove(u32 dino, const char *name)
{
    u32 size, off, chunk;
    u8 *d = dir_slurp(dino, &size);

    for (chunk = 0; chunk < size; chunk += DIRBLKSIZ) {
        struct dent *prev = NULL;

        for (off = chunk; off < chunk + DIRBLKSIZ;) {
            struct dent *e = (struct dent *)(d + off);

            if (e->d_ino && e->d_namlen == strlen(name) &&
                memcmp(d + off + 8, name, e->d_namlen) == 0) {
                if (prev)
                    prev->d_reclen = (u16)(prev->d_reclen + e->d_reclen);
                else
                    e->d_ino = 0;
                file_write(dino, chunk, d + chunk, 0, DIRBLKSIZ);
                free(d);
                return;
            }
            prev = e;
            off += e->d_reclen;
        }
    }
    die("dir_remove: name not found", 0);
}

/* ---- the model ------------------------------------------------------- */
enum { T_DIR, T_REG, T_LNK };

struct mn {
    char name[80];
    int parent, type, live, link_of;
    u32 size, seed, ino, ha, hb;      /* [ha, hb) reads as zeros */
    char target[300];
};
static struct mn *M;
static int nM;

static u8
content(const struct mn *m, u32 off)
{
    return (off >= m->ha && off < m->hb) ? 0 : pat(m->seed, off);
}

static int
mnew(int parent, const char *name, int type)
{
    struct mn *m = &M[nM];

    if (nM >= 40000)
        die("model full", nM);
    memset(m, 0, sizeof(*m));
    snprintf(m->name, sizeof(m->name), "%s", name);
    m->parent = parent;
    m->type = type;
    m->live = 1;
    m->link_of = -1;
    return nM++;
}

static int
mroot(void)
{
    return 0;
}

static int
mcanon(int i)
{
    return M[i].link_of >= 0 ? M[i].link_of : i;
}

static void
mpath(int i, char *out, size_t n)
{
    char tmp[1024];

    if (i == 0) {
        out[0] = 0;
        (void)n;
        return;
    }
    mpath(M[i].parent, tmp, sizeof(tmp));
    snprintf(out, n, "%s/%s", tmp, M[i].name);
}

static int
nlinks_of(int i)
{
    int c = mcanon(i), k, n = 0;

    for (k = 0; k < nM; k++)
        if (M[k].live && mcanon(k) == c)
            n++;
    return n;
}

static int
ndirs_in(int i)
{
    int k, n = 0;

    for (k = 1; k < nM; k++)
        if (M[k].live && M[k].parent == i && M[k].type == T_DIR)
            n++;
    return n;
}

static int
nchildren(int i)
{
    int k, n = 0;

    for (k = 1; k < nM; k++)
        if (M[k].live && M[k].parent == i)
            n++;
    return n;
}

/* ---- operations (the file system layer) -------------------------------- */
static int g_valloc_ok;             /* running out of inodes is expected */

static int
inode_new(u32 *ino, u32 parent_ino, int isdir, u32 mode, struct dinode *di)
{
    int rc = ffs_valloc(&F, parent_ino, isdir, ino);

    if (rc == FFS_ENOSPC && g_valloc_ok)
        return rc;
    if (rc)
        die("ffs_valloc", rc);
    memset(di, 0, sizeof(*di));
    di->di_mode = (u16)mode;
    di->di_nlink = isdir ? 2 : 1;
    di->di_atime = di->di_mtime = di->di_ctime = (i32)++g_time;
    di->di_uid = 1000;
    di->di_gid = 1000;
    di->di_gen = (i32)(rnd() & 0xffffff);
    iput(*ino, di);
    return 0;
}

static void
nlink_add(u32 ino, int d)
{
    struct dinode di;

    iget(ino, &di);
    di.di_nlink = (i16)(di.di_nlink + d);
    di.di_ctime = (i32)++g_time;
    iput(ino, &di);
}

static int
op_mkdir(int parent, const char *name)
{
    int i = mnew(parent, name, T_DIR);
    struct dinode di;
    u32 ino;

    inode_new(&ino, M[parent].ino, 1, IFDIR | 0755, &di);
    M[i].ino = ino;
    dir_init(ino, M[parent].ino);
    dir_enter(M[parent].ino, name, ino, DT_DIR);
    nlink_add(M[parent].ino, 1);
    return i;
}

static int
op_create(int parent, const char *name, u32 size, u32 seed)
{
    int i;
    struct dinode di;
    u32 ino;

    if (inode_new(&ino, M[parent].ino, 0, IFREG | 0644, &di) != 0)
        return -1;                      /* no inode left (only when allowed) */
    i = mnew(parent, name, T_REG);
    M[i].ino = ino;
    M[i].seed = seed;
    dir_enter(M[parent].ino, name, ino, DT_REG);
    if (size)
        file_write(ino, 0, NULL, seed, size);
    M[i].size = size;
    return i;
}

static int g_last_node;
static int op_grow_try(int i, u32 newsize);

/* create a file whose data may not fit: g_last_node is the new node */
static int
op_create_try(int parent, const char *name, u32 size, u32 seed)
{
    int i = op_create(parent, name, 0, seed);

    g_last_node = i;
    return size ? op_grow_try(i, size) : 0;
}

static int
op_symlink(int parent, const char *name, const char *target)
{
    int i = mnew(parent, name, T_LNK);
    struct dinode di;
    u32 ino, len = (u32)strlen(target);

    inode_new(&ino, M[parent].ino, 0, IFLNK | 0777, &di);
    M[i].ino = ino;
    snprintf(M[i].target, sizeof(M[i].target), "%s", target);
    M[i].size = len;
    if (len < (u32)FS->fs_maxsymlinklen) {
        iget(ino, &di);
        memcpy(&di.di_db[0], target, len);      /* the pointers hold the text */
        di.di_size_lo = len;
        iput(ino, &di);
    } else {
        file_write(ino, 0, (const u8 *)target, 0, len);
    }
    dir_enter(M[parent].ino, name, ino, DT_LNK);
    return i;
}

static int
op_link(int parent, const char *name, int orig)
{
    int i = mnew(parent, name, T_REG);

    M[i].link_of = mcanon(orig);
    M[i].ino = M[orig].ino;
    dir_enter(M[parent].ino, name, M[i].ino, DT_REG);
    nlink_add(M[i].ino, 1);
    return i;
}

static void
op_grow(int i, u32 newsize)
{
    int c = mcanon(i);
    struct dinode di;

    iget(M[c].ino, &di);
    if (newsize <= di.di_size_lo)
        die("op_grow: not larger", (int)newsize);
    file_write(M[c].ino, di.di_size_lo, NULL, M[c].seed, newsize - di.di_size_lo);
    M[c].size = newsize;
}

static void
op_trunc(int i, u32 newlen)
{
    int c = mcanon(i), rc;
    struct dinode di;

    iget(M[c].ino, &di);
    rc = ffs_truncate(&F, M[c].ino, &di, newlen);
    if (rc)
        die("ffs_truncate", rc);
    di.di_mtime = di.di_ctime = (i32)++g_time;
    iput(M[c].ino, &di);
    M[c].size = newlen;
    if (newlen <= M[c].ha)
        M[c].ha = M[c].hb = 0;
    else if (newlen < M[c].hb)
        M[c].hb = newlen;
}

/* write past the end of the file: the gap is a hole */
static void
op_sparse(int i, u32 gap, u32 len)
{
    int c = mcanon(i);
    u32 off = M[c].size + gap;

    if (M[c].hb != 0)
        die("op_sparse: file has a hole already", i);
    file_write(M[c].ino, off, NULL, M[c].seed, len);
    M[c].ha = M[c].size;
    M[c].hb = off;
    M[c].size = off + len;
}

/* the same growth as op_grow, but the disk may fill up: the file keeps what
** was allocated, the model follows the size the inode ended with */
static int
op_grow_try(int i, u32 newsize)
{
    int c = mcanon(i);
    struct dinode di;

    iget(M[c].ino, &di);
    if (newsize <= di.di_size_lo)
        return 0;
    g_enospc_ok = 1;
    g_enospc_hit = 0;
    file_write(M[c].ino, di.di_size_lo, NULL, M[c].seed, newsize - di.di_size_lo);
    g_enospc_ok = 0;
    iget(M[c].ino, &di);
    M[c].size = di.di_size_lo;
    return g_enospc_hit;
}

/* drop one name; at the last one free the inode as UFS does */
static void
unlink_node(int i)
{
    int c = mcanon(i), rc;
    struct dinode di;
    u32 ino = M[i].ino;

    dir_remove(M[M[i].parent].ino, M[i].name);
    M[i].live = 0;
    iget(ino, &di);
    di.di_nlink--;
    if (di.di_nlink > 0) {
        iput(ino, &di);
        return;
    }
    if ((di.di_mode & IFMT) == IFLNK && di.di_blocks == 0) {
        memset(di.di_db, 0, sizeof(di.di_db));  /* fast link: text, no blocks */
        memset(di.di_ib, 0, sizeof(di.di_ib));
    } else {
        rc = ffs_free_all(&F, ino, &di);
        if (rc)
            die("ffs_free_all", rc);
    }
    {
        i32 gen = di.di_gen + 1;

        memset(&di, 0, sizeof(di));
        di.di_gen = gen;
    }
    iput(ino, &di);
    rc = ffs_vfree(&F, ino, 0);
    if (rc)
        die("ffs_vfree", rc);
    (void)c;
}

static void
op_unlink(int i)
{
    unlink_node(i);
}

static void
op_rmdir(int i)
{
    struct dinode di;
    u32 ino = M[i].ino;
    int rc;

    if (nchildren(i) != 0)
        die("op_rmdir: not empty", i);
    dir_remove(M[M[i].parent].ino, M[i].name);
    M[i].live = 0;
    nlink_add(M[M[i].parent].ino, -1);
    iget(ino, &di);
    rc = ffs_free_all(&F, ino, &di);
    if (rc)
        die("ffs_free_all dir", rc);
    {
        i32 gen = di.di_gen + 1;

        memset(&di, 0, sizeof(di));
        di.di_gen = gen;
    }
    iput(ino, &di);
    rc = ffs_vfree(&F, ino, 1);
    if (rc)
        die("ffs_vfree dir", rc);
}

/* ---- verify the disk against the model, with the harness's own reader --- */
static unsigned long g_vchecks, g_vfail;
#define VCHECK(c, ...) do { g_vchecks++; if (!(c)) { g_vfail++; \
    if (g_vfail < 40) { printf("  MISMATCH %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } } while (0)


/* sectors an inode owns by its pointers, and whether any pointer lies past
** the end of the file (what fsck_ffs calls a partially truncated inode) */
static u32
tree_sectors(u32 root, int level, u32 *lbn, u32 nblks, u32 *stray)
{
    u32 ni = (u32)FS->fs_nindir, i, sec = (u32)FS->fs_bsize / 512U;
    i32 *ib = (i32 *)malloc((u32)FS->fs_bsize);
    u32 span = 1, k;

    for (k = 1; k < (u32)level; k++)
        span *= ni;
    if (md_read(NULL, fsbtodb(FS, root), ib, (u32)FS->fs_bsize))
        die("tree_sectors", 0);
    for (i = 0; i < ni; i++, *lbn += span) {
        if (ib[i] == 0)
            continue;
        if (*lbn >= nblks)
            (*stray)++;
        if (level > 1) {
            u32 save = *lbn;

            sec += tree_sectors((u32)ib[i], level - 1, lbn, nblks, stray);
            *lbn = save;
        } else {
            sec += (u32)FS->fs_bsize / 512U;
        }
    }
    free(ib);
    return sec;
}

static u32
inode_sectors(const struct dinode *ip, u32 *stray)
{
    u32 nblks = howmany(ip->di_size_lo, (u32)FS->fs_bsize), lbn, sec = 0, base, t, span;
    u32 ni = (u32)FS->fs_nindir;

    *stray = 0;
    for (lbn = 0; lbn < NDADDR; lbn++) {
        if (ip->di_db[lbn] == 0)
            continue;
        if (lbn >= nblks)
            (*stray)++;
        sec += stored(ip, lbn) / 512U;
    }
    base = NDADDR;
    span = ni;
    for (t = 0; t < NIADDR; t++) {
        if (ip->di_ib[t] != 0) {
            u32 l = base;

            sec += tree_sectors((u32)ip->di_ib[t], (int)t + 1, &l, nblks, stray);
        }
        base += span;
        span *= ni;
    }
    return sec;
}

static void
verify_node(int i)
{
    struct dinode di;
    char path[1024];
    int c = mcanon(i);
    u32 size, off, k, got;
    u8 *buf;

    mpath(i, path, sizeof(path));
    iget(M[i].ino, &di);
    VCHECK(di.di_mode != 0, "%s: inode %u is free", path, M[i].ino);
    VCHECK((int)di.di_nlink == (M[i].type == T_DIR ? 2 + ndirs_in(i) : nlinks_of(i)),
           "%s: nlink %d", path, di.di_nlink);
    if (!(M[i].type == T_LNK && di.di_blocks == 0)) {
        u32 stray, sec = inode_sectors(&di, &stray);

        VCHECK(stray == 0, "%s: %u block pointers past the end", path, stray);
        VCHECK((u32)di.di_blocks == sec, "%s: di_blocks %d, pointers own %u", path,
               di.di_blocks, sec);
    }
    if (M[i].type == T_DIR) {
        u32 dsz;
        u8 *d = dir_slurp(M[i].ino, &dsz);
        int seen = 0;

        for (off = 0; off < dsz;) {
            struct dent *e = (struct dent *)(d + off);

            if (e->d_ino && !(e->d_namlen == 1 && d[off + 8] == '.') &&
                !(e->d_namlen == 2 && d[off + 8] == '.' && d[off + 9] == '.')) {
                int found = 0;

                for (k = 1; k < (u32)nM; k++)
                    if (M[k].live && M[k].parent == i &&
                        strlen(M[k].name) == e->d_namlen &&
                        memcmp(M[k].name, d + off + 8, e->d_namlen) == 0 &&
                        M[k].ino == e->d_ino) {
                        found = 1;
                        break;
                    }
                VCHECK(found, "%s: unknown entry ino %u", path, e->d_ino);
                seen++;
            }
            off += e->d_reclen;
        }
        VCHECK(seen == nchildren(i), "%s: %d entries on disk, %d in the model",
               path, seen, nchildren(i));
        free(d);
        return;
    }
    size = M[c].size;
    VCHECK(di.di_size_lo == size, "%s: size %u, model %u", path, di.di_size_lo, size);
    if (M[i].type == T_LNK) {
        char t[300];

        if (size < (u32)FS->fs_maxsymlinklen)
            memcpy(t, di.di_db, size);
        else
            file_read(&di, 0, (u8 *)t, size);
        VCHECK(memcmp(t, M[i].target, size) == 0, "%s: link text", path);
        return;
    }
    buf = (u8 *)malloc(65536);
    for (off = 0; off < size; off += k) {
        k = size - off < 65536U ? size - off : 65536U;
        file_read(&di, off, buf, k);
        for (got = 0; got < k; got++)
            if (buf[got] != content(&M[c], off + got)) {
                VCHECK(0, "%s: byte %u is %02x, expected %02x", path, off + got,
                       buf[got], content(&M[c], off + got));
                off = size;             /* one report per file is enough */
                break;
            }
    }
    free(buf);
}

static void
verify_all(const char *tag)
{
    int i;

    for (i = 0; i < nM; i++)
        if (M[i].live)
            verify_node(i);
    printf("verify %s: %lu checks, %lu mismatches\n", tag, g_vchecks, g_vfail);
}

/* ---- the manifest of the model ----------------------------------------- */
static int
cmp_path(const void *a, const void *b)
{
    const char *const *x = (const char *const *)a, *const *y = (const char *const *)b;

    return strcmp(*x, *y);
}

static void
manifest(const char *file)
{
    FILE *fp = fopen(file, "w");
    char **lines = (char **)calloc((size_t)nM + 1, sizeof(char *));
    int i, n = 0;

    if (!fp)
        die("manifest", 0);
    for (i = 1; i < nM; i++) {
        char path[1024], line[2048], hex[65];
        int c = mcanon(i);
        struct sha s;

        if (!M[i].live)
            continue;
        mpath(i, path, sizeof(path));
        if (M[i].type == T_DIR) {
            snprintf(line, sizeof(line), "%s|d|755|%d|-|-", path, 2 + ndirs_in(i));
        } else if (M[i].type == T_LNK) {
            snprintf(line, sizeof(line), "%s|l|777|%d|%u|%s", path, nlinks_of(i),
                     M[i].size, M[i].target);
        } else {
            u32 off;

            u8 chunk[4096];
            u32 n, k;

            sha_init(&s);
            for (off = 0; off < M[c].size; off += n) {
                n = M[c].size - off < sizeof(chunk) ? M[c].size - off
                                                    : (u32)sizeof(chunk);
                for (k = 0; k < n; k++)
                    chunk[k] = content(&M[c], off + k);
                sha_add(&s, chunk, n);
            }
            sha_hex(&s, hex);
            snprintf(line, sizeof(line), "%s|f|644|%d|%u|%s", path, nlinks_of(i),
                     M[c].size, hex);
        }
        lines[n++] = strdup(line);
    }
    {
        char ipath[600];
        FILE *ip;

        snprintf(ipath, sizeof(ipath), "%s.inodes", file);
        ip = fopen(ipath, "w");
        for (i = 1; ip && i < nM; i++) {
            char path[1024];

            if (!M[i].live)
                continue;
            mpath(i, path, sizeof(path));
            fprintf(ip, "%u %s\n", M[i].ino, path);
        }
        if (ip)
            fclose(ip);
    }
    qsort(lines, (size_t)n, sizeof(char *), cmp_path);
    for (i = 0; i < n; i++) {
        fprintf(fp, "%s\n", lines[i]);
        free(lines[i]);
    }
    free(lines);
    fclose(fp);
}

/* ---- space report -------------------------------------------------------- */
static void
report(const char *tag)
{
    u32 c;
    int rc;

    rc = ffs_sync(&F);
    if (rc)
        die("ffs_sync", rc);
    printf("%s: total nbfree %d nffree %d nifree %d ndir %d (dsize %d frags)\n",
           tag, FS->fs_cstotal.cs_nbfree, FS->fs_cstotal.cs_nffree,
           FS->fs_cstotal.cs_nifree, FS->fs_cstotal.cs_ndir, FS->fs_dsize);
    for (c = 0; c < (u32)FS->fs_ncg; c++)
        printf("  cg %u: nbfree %d nffree %d nifree %d ndir %d\n", c,
               F.cs[c].cs_nbfree, F.cs[c].cs_nffree, F.cs[c].cs_nifree,
               F.cs[c].cs_ndir);
}

/* ---- the scenario -------------------------------------------------------- */
static void
scen_basic(void)
{
    int d1, f;

    op_create(mroot(), "hello.txt", 28, 1);
    d1 = op_mkdir(mroot(), "dir1");
    op_create(d1, "note.txt", 12, 2);
    op_create(d1, "pattern.bin", 20000, 3);
    op_create(d1, "big.bin", 70000, 4);
    f = op_create(mroot(), "empty", 0, 5);
    (void)f;
    /* a name in EBCDIC bytes, as UFSD will store them */
    op_create(mroot(), "\xC8\xC5\xD3\xD3\xD6\x4B\xE3\xE7\xE3", 18, 6);
    op_symlink(mroot(), "link.fast", "dir1/note.txt");
    op_symlink(d1, "link59", "01234567890123456789012345678901234567890123456789012345678");   /* 59: fast */
    op_symlink(d1, "link60", "012345678901234567890123456789012345678901234567890123456789");   /* 60: a block */
    {
        char t[200];
        int i;

        for (i = 0; i < 150; i++)
            t[i] = (char)('a' + i % 26);
        t[150] = 0;
        op_symlink(d1, "link.long", t);
    }
    op_link(mroot(), "hello.hard", 1);
    verify_all("basic");
}

/* every size step of one file: fragment extension, fragment -> block,
** direct -> single indirect -> double indirect */
static void
scen_grow(void)
{
    static const u32 steps[] = { 1, 100, 1024, 1025, 2048, 3000, 3072, 4096, 4097,
        5000, 8191, 8192, 8193, 12000, 16384, 20001, 49151, 49152, 49153,
        65536, 100000, 200000, 500000, 1000000, 2000000, 4000000, 4194304,
        4300000, 4300001, 6000000, 8000000 };
    int d = op_mkdir(mroot(), "grow"), f, i;

    f = op_create(d, "stairs.dat", 0, 17);
    for (i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])); i++)
        op_grow(f, steps[i]);
    verify_all("grow");
}

/* three files grow in turns, so a fragment run cannot extend in place and
** has to move */
static void
scen_interleave(void)
{
    int d = op_mkdir(mroot(), "weave"), f[6], i, round;

    for (i = 0; i < 6; i++) {
        char nm[32];

        snprintf(nm, sizeof(nm), "w%d.dat", i);
        f[i] = op_create(d, nm, 0, 40 + (u32)i);
    }
    for (round = 1; round <= 40; round++)
        for (i = 0; i < 6; i++)
            op_grow(f[i], (u32)round * (300U + 97U * (u32)i));
    verify_all("interleave");
}

/* many small files in one directory: the directory itself grows from one
** fragment through four to several blocks */
static void
scen_bigdir(void)
{
    int d = op_mkdir(mroot(), "many"), i;
    char nm[40];

    for (i = 0; i < 900; i++) {
        snprintf(nm, sizeof(nm), "file_number_%05d.dat", i);
        op_create(d, nm, (u32)((i * 37) % 3500), 100 + (u32)i);
    }
    verify_all("bigdir");
}

static void
scen_truncate(void)
{
    static const u32 cuts[] = { 7900000, 5000000, 4300000, 4194304, 100000,
        49153, 49152, 20000, 12289, 12288, 10000, 4097, 4096, 3000, 1025, 1 };
    int d = op_mkdir(mroot(), "trunc"), f, i, g;

    f = op_create(d, "cut.dat", 8000000, 61);
    verify_all("trunc-start");
    for (i = 0; i < (int)(sizeof(cuts) / sizeof(cuts[0])); i++) {
        op_trunc(f, cuts[i]);
        if (i % 4 == 3)
            verify_all("trunc-step");
    }
    op_trunc(f, 0);
    op_grow(f, 30000);                  /* regrow after a cut to zero */
    op_trunc(f, 20000);
    op_grow(f, 90000);
    op_trunc(f, 5000);
    op_grow(f, 60000);
    g = op_create(d, "cut2.dat", 400000, 62);
    op_trunc(g, 12 * 4096);
    op_trunc(g, 12 * 4096 - 1);
    op_trunc(g, 2 * 4096 + 17);
    verify_all("truncate");
}

static void
scen_delete(void)
{
    int d = op_mkdir(mroot(), "gone"), s = op_mkdir(d, "sub"), a, b, i;
    int victims[40];

    a = op_create(d, "a.dat", 3000000, 71);
    b = op_create(s, "b.dat", 123456, 72);
    for (i = 0; i < 40; i++) {
        char nm[16];

        snprintf(nm, sizeof(nm), "v%02d", i);
        victims[i] = op_create(s, nm, (u32)(i * 1100), 80 + (u32)i);
    }
    op_symlink(d, "ln", "sub/b.dat");
    op_link(d, "a.hard", a);
    verify_all("delete-before");
    op_unlink(a);                       /* a name goes, the file stays */
    verify_all("delete-hard");
    for (i = 0; i < 40; i += 2)
        op_unlink(victims[i]);
    op_unlink(b);
    verify_all("delete-some");
    /* the blocks and inodes that were freed are used again */
    for (i = 0; i < 20; i++) {
        char nm[16];

        snprintf(nm, sizeof(nm), "n%02d", i);
        op_create(s, nm, (u32)(i * 900 + 50), 200 + (u32)i);
    }
    verify_all("delete-reuse");
}

/* directories spread over the groups, a file big enough to leave its group */
static void
scen_groups(void)
{
    int i, d, top = op_mkdir(mroot(), "spread");
    char nm[32];

    for (i = 0; i < 24; i++) {
        snprintf(nm, sizeof(nm), "d%02d", i);
        d = op_mkdir(top, nm);
        op_create(d, "data1", 300000 + (u32)i * 70000, 300 + (u32)i);
        op_create(d, "data2", 5000 + (u32)i * 3000, 400 + (u32)i);
        if (i % 6 == 0)
            op_create(d, "huge", 9000000 + (u32)i * 200000, 500 + (u32)i);
    }
    verify_all("groups");
}

/* holes: a write past the end, then growth, cuts through the hole, a hole
** that starts inside a fragment tail */
static void
scen_sparse(void)
{
    int d = op_mkdir(mroot(), "sparse"), f, i;
    static const u32 gaps[] = { 1, 700, 1024, 4095, 4096, 5000, 12288, 50000,
        200000, 4200000 };

    for (i = 0; i < (int)(sizeof(gaps) / sizeof(gaps[0])); i++) {
        char nm[24];

        snprintf(nm, sizeof(nm), "gap%u", gaps[i]);
        f = op_create(d, nm, 100 + (u32)i * 1500, 600 + (u32)i);
        op_sparse(f, gaps[i], 3000 + (u32)i);
        op_grow(f, M[f].size + 5000);
        if (i % 3 == 0)
            op_trunc(f, M[f].ha + (M[f].hb - M[f].ha) / 2);   /* cut inside the hole */
        if (i % 3 == 1)
            op_trunc(f, M[f].ha);                             /* hole gone */
    }
    f = op_create(d, "fromzero", 0, 650);
    op_sparse(f, 100000, 10);
    /* far out in the double indirect range: the second level indices matter */
    f = op_create(d, "far", 5000, 651);
    op_sparse(f, 600000000U, 20000);
    op_grow(f, M[f].size + 70000);
    verify_all("sparse");
}

/* a directory of three thousand names: its data needs the indirect block */
static void
scen_hugedir(void)
{
    int d = op_mkdir(mroot(), "huge"), i;
    char nm[40];

    for (i = 0; i < 2600; i++) {
        snprintf(nm, sizeof(nm), "entry_with_a_longer_name_%05d", i);
        op_create(d, nm, 0, 1);
    }
    verify_all("hugedir");
}

/* fill the disk: files until nothing fits, growth until nothing fits, fragments
** until nothing fits; then give space back and fill again */
static void
scen_fill(const char *tag, void (*snap)(const char *))
{
    int d = op_mkdir(mroot(), "fill"), i, n, hits, nf = 0;
    int pre[420], *f = (int *)calloc(4000, sizeof(int));
    char nm[40];

    /* make room in the directory first: a full disk cannot grow it */
    for (i = 0; i < 420; i++) {
        snprintf(nm, sizeof(nm), "p%04d", i);
        pre[i] = op_create(d, nm, 0, 1);
    }
    for (i = 0; i < 420; i++)
        op_unlink(pre[i]);
    for (hits = 0, n = 0; n < 3000 && hits < 4; n++) {
        snprintf(nm, sizeof(nm), "b%04d", n);
        if (op_create_try(d, nm, (rnd() % 4) ? 100000 + rnd() % 3000000
                                              : 2000 + rnd() % 30000, 700 + (u32)n))
            hits++;
        f[nf++] = g_last_node;
    }
    printf("fill %s: %d files, first ENOSPC after %d creates\n", tag, nf, n);
    for (hits = 0, i = 0; i < nf * 3 && hits < 40; i++) {
        int k = f[rnd() % (u32)nf];

        if (M[k].live && op_grow_try(k, M[k].size + 1 + rnd() % 500000))
            hits++;
    }
    for (hits = 0, n = 0; n < 380 && hits < 40; n++) {
        snprintf(nm, sizeof(nm), "t%04d", n);
        if (op_create_try(d, nm, 1 + rnd() % 3500, 5000 + (u32)n))
            hits++;
        f[nf++] = g_last_node;
    }
    verify_all("fill-full");
    report("full");
    if (snap)
        snap("full");
    /* give half of it back, cut some, and fill again */
    for (i = 0; i < nf; i += 2)
        if (M[f[i]].live)
            op_unlink(f[i]);
    for (i = 1; i < nf; i += 4)
        if (M[f[i]].live && M[f[i]].size > 10)
            op_trunc(f[i], 1 + M[f[i]].size / 3);
    verify_all("fill-freed");
    for (hits = 0, n = 0; n < 380 && hits < 20; n++) {
        snprintf(nm, sizeof(nm), "r%04d", n);
        if (op_create_try(d, nm, (rnd() % 3) ? 200000 + rnd() % 900000
                                              : 100 + rnd() % 9000, 9000 + (u32)n))
            hits++;
        f[nf++] = g_last_node;
    }
    verify_all("fill-again");
    report("full again");
    if (snap)
        snap("full-again");
    free(f);
}

/* a lot of one-fragment files, half of them removed, then the rest grown a
** fragment at a time: free fragments in partial blocks pass the limit at which
** the allocator switches from time to space optimization and back */
static void
scen_optim(void)
{
    int d = op_mkdir(mroot(), "optim"), i, n = 0, *f = (int *)calloc(6000, sizeof(int));
    char nm[32];

    for (i = 0; i < 6000; i++) {
        snprintf(nm, sizeof(nm), "o%04d", i);
        f[i] = op_create(d, nm, 1024, 1100 + (u32)i);
    }
    for (i = 0; i < 6000; i++)
        if (rnd() & 1)
            op_unlink(f[i]), f[i] = -1;
    verify_all("optim-holes");
    printf("optim: %d free fragments, fs_optim %d\n", FS->fs_cstotal.cs_nffree,
           FS->fs_optim);
    for (n = 0; n < 3; n++)
        for (i = 0; i < 6000; i++)
            if (f[i] >= 0 && M[f[i]].size < 4096U)
                op_grow(f[i], M[f[i]].size + 1024U);
    printf("optim: %d free fragments after growth, fs_optim %d\n",
           FS->fs_cstotal.cs_nffree, FS->fs_optim);
    verify_all("optim");
    free(f);
}

/* every inode taken: allocation says no, nothing leaks, and the inodes come
** back when the files go */
static void
scen_inodes(void)
{
    int d = op_mkdir(mroot(), "inodes"), i, n = 0, cap = 40000;
    int *f = (int *)calloc((size_t)cap, sizeof(int));
    char nm[32];

    g_valloc_ok = 1;
    for (;;) {
        snprintf(nm, sizeof(nm), "i%05d", n);
        i = op_create(d, nm, (n % 7 == 0) ? 700 : 0, 1300 + (u32)n);
        if (i < 0)
            break;
        f[n++] = i;
        if (n >= cap)
            die("scen_inodes: more inodes than expected", n);
    }
    g_valloc_ok = 0;
    printf("inodes: %d files until the inodes were gone, free inodes %d\n", n,
           FS->fs_cstotal.cs_nifree);
    verify_all("inodes-full");
    for (i = 0; i < n; i += 2)
        op_unlink(f[i]);
    verify_all("inodes-half");
    for (i = 1; i < n; i += 2)
        op_unlink(f[i]);
    printf("inodes: all removed, free inodes %d\n", FS->fs_cstotal.cs_nifree);
    verify_all("inodes-removed");
    free(f);
}

/* the edges of "no space": a file that needs an indirect block (or two, or a
** block for a moved fragment run) when only some of them are left. Run with
** minfree 0 so the count of free blocks can be set exactly. */
static void
scen_edge(void (*snap)(const char *))
{
    static const struct { const char *kind; int k; } trials[] = {
        { "single", 0 }, { "single", 1 }, { "single", 2 },
        { "double", 0 }, { "double", 1 }, { "double", 2 }, { "double", 3 },
        { "double2", 0 }, { "double2", 1 }, { "double2", 2 },
        { "frag", 0 }, { "frag", 1 }
    };
    int d = op_mkdir(mroot(), "edge"), i, filler, n, ntr = (int)(sizeof(trials) / sizeof(trials[0]));
    int tgt[16], spacer[16], nb4 = 0;
    /* (the trials' targets and spacers must fit the disk: run with --mb 64) */
    char nm[40];

    for (i = 0; i < ntr; i++) {
        /* "double2": the double indirect root exists and its first second-level
        ** block is full, so one more block needs a second-level block (hanging
        ** on the root, not on the inode) and the data block: two blocks */
        u32 sz = !strcmp(trials[i].kind, "single") ? 12U * 4096U
               : !strcmp(trials[i].kind, "double") ? (12U + 1024U) * 4096U
               : !strcmp(trials[i].kind, "double2") ? (12U + 1024U + 1024U) * 4096U : 3000U;

        snprintf(nm, sizeof(nm), "%s_%d_%d", trials[i].kind, trials[i].k, i);
        tgt[i] = op_create(d, nm, sz, 900 + (u32)i);
        if (!strcmp(trials[i].kind, "frag")) {
            snprintf(nm, sizeof(nm), "neighbour_%d", i);
            op_create(d, nm, 900, 950 + (u32)i);   /* takes the fragment behind it */
        }
        snprintf(nm, sizeof(nm), "spacer_%d", i);
        spacer[i] = op_create(d, nm, (u32)trials[i].k * 4096U, 970 + (u32)i);
    }
    filler = op_create(d, "filler", 0, 990);
    for (n = 0; FS->fs_cstotal.cs_nbfree > 0 && n < 100000; n++) {
        if (op_grow_try(filler, M[filler].size + 4096U) != 0)
            break;
    }
    nb4 = FS->fs_cstotal.cs_nbfree;
    printf("edge: filler %u bytes, %d free blocks and %d free fragments left\n",
           M[filler].size, nb4, FS->fs_cstotal.cs_nffree);
    for (i = 0; i < ntr; i++) {
        int hit;
        u32 before = M[tgt[i]].size;

        while (FS->fs_cstotal.cs_nbfree > 0)       /* back to no free block */
            if (op_grow_try(filler, M[filler].size + 4096U))
                break;
        if (trials[i].k > 0)
            op_unlink(spacer[i]);
        printf("edge trial %d: %s, %d free blocks: ", i, trials[i].kind,
               FS->fs_cstotal.cs_nbfree);
        hit = op_grow_try(tgt[i], before + (!strcmp(trials[i].kind, "frag") ? 1096U : 4096U));
        printf("%s, size %u -> %u, free blocks now %d\n", hit ? "no space" : "grown",
               before, M[tgt[i]].size, FS->fs_cstotal.cs_nbfree);
        verify_node(tgt[i]);
        {
            char tag[32];

            snprintf(tag, sizeof(tag), "edge%d", i);
            if (snap)
                snap(tag);
        }
    }
    verify_all("edge");
}

/* random life: every kind of operation, many times, on a handful of directories */
static void
scen_churn(u32 nops)
{
    int dirs[64], nd = 0, i, k, f;
    u32 op;
    int *files = (int *)calloc(16384, sizeof(int)), nf = 0;
    char nm[48];
    int root = op_mkdir(mroot(), "churn");

    for (i = 0; i < 8; i++) {
        snprintf(nm, sizeof(nm), "c%d", i);
        dirs[nd++] = op_mkdir(root, nm);
    }
    for (op = 0; op < nops; op++) {
        u32 r = rnd() % 100;

        if (freespace(&F, FS->fs_minfree) < 2500 && nf > 8)
            r = 99;                     /* nearly full: make room, do not hit ENOSPC */
        if (r < 28 || nf < 4) {
            if (nf >= 15000)
                continue;
            snprintf(nm, sizeof(nm), "f%u", op);
            f = op_create(dirs[rnd() % (u32)nd], nm,
                          (rnd() % 4 == 0) ? rnd() % 200000 : rnd() % 9000,
                          rnd() & 0xffff);
            files[nf++] = f;
        } else if (r < 50) {
            k = (int)(rnd() % (u32)nf);
            if (M[files[k]].live && M[files[k]].link_of < 0 &&
                nlinks_of(files[k]) == 1)
                op_grow(files[k], M[files[k]].size + 1 + rnd() % 30000);
        } else if (r < 66) {
            k = (int)(rnd() % (u32)nf);
            if (M[files[k]].live && M[files[k]].link_of < 0 &&
                nlinks_of(files[k]) == 1 && M[files[k]].size > 1)
                op_trunc(files[k], 1 + rnd() % (M[files[k]].size - 1));
        } else if (r < 70) {
            k = (int)(rnd() % (u32)nf);
            if (M[files[k]].live && M[files[k]].link_of < 0 &&
                nlinks_of(files[k]) == 1 && M[files[k]].hb == 0)
                op_sparse(files[k], 1 + rnd() % 20000, 1 + rnd() % 9000);
        } else if (r < 73) {
            snprintf(nm, sizeof(nm), "s%u", op);
            op_symlink(dirs[rnd() % (u32)nd], nm,
                       (rnd() & 1) ? "short/target" : "a/rather/long/target/path/that/does/not/fit/the/inode/for/sure/0123456789");
        } else if (r < 76) {
            k = (int)(rnd() % (u32)nf);
            if (M[files[k]].live && M[files[k]].type == T_REG && nf < 15000) {
                snprintf(nm, sizeof(nm), "h%u", op);
                files[nf++] = op_link(dirs[rnd() % (u32)nd], nm, files[k]);
            }
        } else if (r < 79) {
            if (nd < 60) {
                int up = dirs[rnd() % (u32)nd];

                snprintf(nm, sizeof(nm), "m%u", op);
                dirs[nd] = op_mkdir(up, nm);
                nd++;
            }
        } else if (r < 81) {
            /* remove a directory that is empty (the leaves of the churn tree) */
            k = 8 + (int)(rnd() % (u32)(nd > 8 ? nd - 8 : 1));
            if (nd > 8 && k < nd && M[dirs[k]].live && nchildren(dirs[k]) == 0) {
                op_rmdir(dirs[k]);
                dirs[k] = dirs[--nd];
            }
        } else {
            k = (int)(rnd() % (u32)nf);
            if (M[files[k]].live)
                op_unlink(files[k]);
            files[k] = files[--nf];
        }
        if (op % 1000 == 999)
            verify_all("churn");
    }
    free(files);
}

/* take everything away again, deepest first: what is left is the root */
static void
scen_rmall(void)
{
    int i, again;

    do {
        again = 0;
        for (i = nM - 1; i > 0; i--) {
            if (!M[i].live)
                continue;
            if (M[i].type == T_DIR) {
                if (nchildren(i) == 0)
                    op_rmdir(i);
                else
                    again = 1;
            } else {
                op_unlink(i);
            }
        }
    } while (again);
    verify_all("rmall");
}

/* ---- main ----------------------------------------------------------------- */
static void
dump_file(const char *dir, const char *name, const u8 *p, u32 n)
{
    char path[512];
    FILE *fp;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    fp = fopen(path, "wb");
    if (!fp || fwrite(p, 1, n, fp) != n)
        die("write image", 0);
    fclose(fp);
}

static const char *g_out = ".";
static int g_snaps;

/* the image as it stands, big-endian, for fsck_ffs */
static void
snapshot(const char *tag)
{
    u8 *be;
    char name[128], err[200];

    if (!g_snaps)
        return;
    if (ffs_sync(&F))
        die("snapshot sync", 0);
    be = (u8 *)malloc(g_bytes);
    memcpy(be, g_img, g_bytes);
    if (ffs_export_be(be, g_bytes, err, sizeof(err)) != 0) {
        fprintf(stderr, "export: %s\n", err);
        exit(3);
    }
    snprintf(name, sizeof(name), "snap-%s.img", tag);
    dump_file(g_out, name, be, g_bytes);
    free(be);
}

int
main(int argc, char **argv)
{
    const char *geom = "pseudo", *what = "std";
    unsigned mb = 128, nslots = 2, minfree = 5, nops = 6000;
    struct ffs_mkparm p;
    char path[512], err[200];
    u8 *be;
    int rc, i;
    u32 c, nused = 0;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (!strcmp(a, "--out") && i + 1 < argc) g_out = argv[++i];
        else if (!strcmp(a, "--geom") && i + 1 < argc) geom = argv[++i];
        else if (!strcmp(a, "--mb") && i + 1 < argc) mb = (unsigned)atoi(argv[++i]);
        else if (!strcmp(a, "--slots") && i + 1 < argc) nslots = (unsigned)atoi(argv[++i]);
        else if (!strcmp(a, "--minfree") && i + 1 < argc) minfree = (unsigned)atoi(argv[++i]);
        else if (!strcmp(a, "--seed") && i + 1 < argc) g_seed = (unsigned)atoi(argv[++i]);
        else if (!strcmp(a, "--ops") && i + 1 < argc) nops = (unsigned)atoi(argv[++i]);
        else if (!strcmp(a, "--what") && i + 1 < argc) what = argv[++i];
        else if (!strcmp(a, "--snaps")) g_snaps = 1;
        else {
            fprintf(stderr, "usage: q4check [--out DIR] [--geom pseudo|makefs] [--mb N] "
                    "[--slots N] [--minfree N] [--seed N] [--ops N] "
                    "[--what std|basic|sparse|edge|optim|fill|churn|rmall|all] "
                    "[--snaps]\n");
            return 64;
        }
    }
    if (g_seed == 0)
        g_seed = 1;
    memset(&p, 0, sizeof(p));
    g_bytes = mb * 1048576U;
    g_img = (u8 *)calloc(g_bytes, 1);
    p.nfrags = g_bytes / 1024U;
    p.bsize = 4096;
    p.fsize = 1024;
    p.nbpi = 8192;
    p.minfree = minfree;
    if (strcmp(geom, "makefs") == 0) {
        p.ntrak = 1;
        p.nsect = 64;               /* 32 KB cylinders */
        p.fpg_target = 0;
    } else {
        p.ntrak = 1;
        p.nsect = 2048;             /* 1 MB pseudo cylinders */
        p.fpg_target = 16U * 1048576U / 1024U;
    }
    M = (struct mn *)calloc(40000, sizeof(struct mn));
    nM = 0;
    mnew(-1, "", T_DIR);            /* index 0: the root */

    if ((rc = ffs_mkfs(&p, &IO, NULL)) != FFS_OK)
        die("ffs_mkfs", rc);
    if ((rc = ffs_mount(&F, &IO, (int)nslots)) != FFS_OK)
        die("ffs_mount", rc);
    printf("geometry %s: %u MB, ncg %d, cpg %d, fpg %d, ipg %d, cgsize %d, "
           "cssize %d, dsize %d, minfree %u, cache slots %u, seed %u\n", geom, mb,
           FS->fs_ncg, FS->fs_cpg, FS->fs_fpg, FS->fs_ipg, FS->fs_cgsize,
           FS->fs_cssize, FS->fs_dsize, minfree, nslots, g_seed);

    /* the root directory, as a format utility makes it */
    {
        struct dinode di;

        memset(&di, 0, sizeof(di));
        di.di_mode = IFDIR | 0755;
        di.di_nlink = 2;
        di.di_atime = di.di_mtime = di.di_ctime = (i32)++g_time;
        di.di_uid = 1000;
        di.di_gid = 1000;
        iput(ROOTINO, &di);
        M[0].ino = ROOTINO;
        dir_init(ROOTINO, ROOTINO);
    }
    snapshot("mkfs");

    if (!strcmp(what, "basic")) {
        scen_basic();
        scen_grow();
        scen_interleave();
        snapshot("basic");
    }
    if (!strcmp(what, "std") || !strcmp(what, "all")) {
        scen_basic();
        snapshot("basic");
        scen_grow();
        scen_interleave();
        snapshot("grow");
        report("after grow");
        /* remount between the phases */
        ffs_sync(&F);
        ffs_unmount(&F);
        if ((rc = ffs_mount(&F, &IO, (int)nslots)) != FFS_OK)
            die("remount", rc);
        scen_bigdir();
        scen_hugedir();
        snapshot("dirs");
        scen_truncate();
        snapshot("truncate");
        scen_sparse();
        snapshot("sparse");
        scen_optim();
        snapshot("optim");
        scen_inodes();
        snapshot("inodes");
        scen_delete();
        snapshot("delete");
        scen_groups();
        report("after groups");
        snapshot("groups");
    }
    if (!strcmp(what, "optim")) {
        scen_optim();
        scen_inodes();
        snapshot("optim");
    }
    if (!strcmp(what, "edge")) {
        scen_edge(snapshot);
    }
    if (!strcmp(what, "sparse")) {
        scen_sparse();
        snapshot("sparse");
    }
    if (!strcmp(what, "std") || !strcmp(what, "churn") || !strcmp(what, "all")) {
        scen_churn(nops);
        verify_all("churn-final");
        snapshot("churn");
    }
    if (!strcmp(what, "fill") || !strcmp(what, "all")) {
        scen_fill(geom, snapshot);
    }
    if (!strcmp(what, "rmall") || !strcmp(what, "all")) {
        scen_rmall();
        report("after rmall");
        snapshot("rmall");
    }
    verify_all("final");
    report("final");

    for (c = 0; c < (u32)FS->fs_ncg; c++)
        if (F.cs[c].cs_nbfree < (i32)(FS->fs_fpg / FS->fs_frag) - 8)
            nused++;
    printf("groups holding data: %u of %d; io: %lu reads, %lu writes\n", nused,
           FS->fs_ncg, g_nr, g_nw);
    ffs_sync(&F);
    ffs_unmount(&F);

    snprintf(path, sizeof(path), "%s/model.manifest", g_out);
    manifest(path);
    dump_file(g_out, "ufs1-host.img", g_img, g_bytes);
    be = (u8 *)malloc(g_bytes);
    memcpy(be, g_img, g_bytes);
    if (ffs_export_be(be, g_bytes, err, sizeof(err)) != 0) {
        fprintf(stderr, "export: %s\n", err);
        return 3;
    }
    dump_file(g_out, "ufs1-be.img", be, g_bytes);
    printf("wrote %s/ufs1-be.img (%u bytes), model: %d nodes\n", g_out, g_bytes, nM);
    return g_vfail ? 1 : 0;
}
