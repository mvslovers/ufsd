/* FFSBE.C - export an allocator image as a big-endian UFS1 image
**
** SPIKE CODE for ufsd#230 (step B1). Host only, not production code.
**
** The spike allocator keeps every on-disk field in the byte order of the
** host (question 3 of the spike); UFSD on MVS needs no swapping because the
** host order there is the disk order. To give the BSD tools a big-endian
** image from a little-endian host, this file walks a finished image and
** swaps every multi-byte field by structure: data blocks of directories,
** indirect blocks, the inode table, the cylinder group blocks, the summary
** area and the superblock copies. Regular file data and the names inside
** directory entries are bytes and stay as they are.
**
** The walk reads each structure in host order before it converts it, and
** converts the data (directories, indirect blocks) first, the inodes next,
** the groups and superblocks last. It trusts nothing it does not need: a
** broken block pointer ends the export with an error instead of a guess.
*/
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ffs.h"
#include "ffsbe.h"

static u32
sw32(u32 v)
{
    return (v >> 24) | ((v >> 8) & 0xff00U) | ((v << 8) & 0xff0000U) |
           (v << 24);
}

static u16
sw16(u16 v)
{
    return (u16)((v >> 8) | (v << 8));
}

static void
swp32(void *p)
{
    u32 v;

    memcpy(&v, p, 4);
    v = sw32(v);
    memcpy(p, &v, 4);
}

static void
swp16(void *p)
{
    u16 v;

    memcpy(&v, p, 2);
    v = sw16(v);
    memcpy(p, &v, 2);
}

static void
swwords(u8 *p, u32 nbytes)
{
    u32 i;

    for (i = 0; i + 4 <= nbytes; i += 4)
        swp32(p + i);
}

struct xp {
    u8 *img;
    u32 bytes;
    struct fs fs;               /* host-order copy, taken before any swap */
    const char *err;
};

#define FADDR(x, frag) ((u8 *)(x)->img + (unsigned long)(frag) * (x)->fs.fs_fsize)

static int
inimg(const struct xp *x, u32 frag, u32 nfrags)
{
    unsigned long end = ((unsigned long)frag + nfrags) * (u32)x->fs.fs_fsize;

    return frag != 0 && end <= x->bytes;
}

/* swap the entries of one directory block run (size bytes, 512-byte chunks) */
static int
swap_dirblock(struct xp *x, u8 *p, u32 size)
{
    u32 chunk, off, reclen;

    for (chunk = 0; chunk + 512U <= size; chunk += 512U) {
        off = 0;
        while (off < 512U) {
            u32 ino;
            u16 rl;

            memcpy(&rl, p + chunk + off + 4, 2);
            reclen = rl;
            if (reclen < 12 || reclen > 512U - off || (reclen & 3) != 0) {
                x->err = "bad directory entry length";
                return -1;
            }
            memcpy(&ino, p + chunk + off, 4);
            ino = sw32(ino);
            memcpy(p + chunk + off, &ino, 4);
            rl = sw16(rl);
            memcpy(p + chunk + off + 4, &rl, 2);
            off += reclen;
        }
    }
    return 0;
}

/* convert an indirect tree, children first */
static int
swap_tree(struct xp *x, u32 root, int level)
{
    u32 ni = (u32)x->fs.fs_nindir, i, c;
    u8 *p;

    if (!inimg(x, root, (u32)x->fs.fs_frag)) {
        x->err = "indirect block outside the image";
        return -1;
    }
    p = FADDR(x, root);
    if (level > 1) {
        for (i = 0; i < ni; i++) {
            memcpy(&c, p + 4U * i, 4);
            if (c != 0 && swap_tree(x, c, level - 1) != 0)
                return -1;
        }
    }
    swwords(p, (u32)x->fs.fs_bsize);
    return 0;
}

/* host-order block map of an inode, direct and indirect (read only) */
static u32
xmap(struct xp *x, const struct dinode *ip, u32 lbn)
{
    u32 ni = (u32)x->fs.fs_nindir, l, nb, idx[3], k, lv;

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
        u32 v;

        if (!inimg(x, nb, (u32)x->fs.fs_frag))
            return 0;
        memcpy(&v, FADDR(x, nb) + 4U * idx[k], 4);
        nb = v;
    }
    return nb;
}

static int
fastlink(const struct xp *x, const struct dinode *ip)
{
    return (ip->di_mode & IFMT) == IFLNK && ip->di_blocks == 0 &&
           ip->di_size_lo < (u32)x->fs.fs_maxsymlinklen;
}

static void
swap_inode(struct dinode *ip, int fast)
{
    int i;

    swp16(&ip->di_mode);
    swp16(&ip->di_nlink);
    swp16(&ip->di_oldids[0]);
    swp16(&ip->di_oldids[1]);
    swp32(&ip->di_size_hi);
    swp32(&ip->di_size_lo);
    swp32(&ip->di_atime);
    swp32(&ip->di_atimensec);
    swp32(&ip->di_mtime);
    swp32(&ip->di_mtimensec);
    swp32(&ip->di_ctime);
    swp32(&ip->di_ctimensec);
    if (!fast) {
        for (i = 0; i < NDADDR; i++)
            swp32(&ip->di_db[i]);
        for (i = 0; i < NIADDR; i++)
            swp32(&ip->di_ib[i]);
    }
    swp32(&ip->di_flags);
    swp32(&ip->di_blocks);
    swp32(&ip->di_gen);
    swp32(&ip->di_uid);
    swp32(&ip->di_gid);
    swp32(&ip->di_spare[0]);
    swp32(&ip->di_spare[1]);
}

static void
swap_cg(struct xp *x, u8 *p)
{
    struct cg *cgp = (struct cg *)p;
    u32 ncyl = (u32)x->fs.fs_cpg, i;
    u32 btot = (u32)cgp->cg_btotoff, boff = (u32)cgp->cg_boff;

    for (i = 0; i < ncyl; i++) {
        swp32(p + btot + 4U * i);
        swp16(p + boff + 2U * i);
    }
    /* header: words, except the two 16-bit fields after cg_cgx */
    swwords(p, 16);
    swp16(p + 16);
    swp16(p + 18);
    swwords(p + 20, CG_HDRSIZE - 20);
}

static void
swap_sb(u8 *p)
{
    u32 o;

    swwords(p, (u32)offsetof(struct fs, fs_fmod));
    swwords(p + offsetof(struct fs, fs_cgrotor),
            (u32)(offsetof(struct fs, fs_opostbl) -
                  offsetof(struct fs, fs_cgrotor)));
    for (o = 0; o < sizeof(((struct fs *)0)->fs_opostbl); o += 2)
        swp16(p + offsetof(struct fs, fs_opostbl) + o);
    swwords(p + offsetof(struct fs, fs_sparecon),
            (u32)(offsetof(struct fs, fs_space) -
                  offsetof(struct fs, fs_sparecon)));
}

int
ffs_export_be(u8 *img, u32 bytes, char *err, u32 errsz)
{
    struct xp x;
    u32 ino, nino, c, lbn, nb, size, off;
    struct dinode *tab;
    int rc = 0;

    memset(&x, 0, sizeof(x));
    x.img = img;
    x.bytes = bytes;
    memcpy(&x.fs, img + SBOFF, sizeof(x.fs));
    if (x.fs.fs_magic != (i32)FS_MAGIC) {
        snprintf(err, errsz, "no host-order superblock at 8192");
        return -1;
    }
    nino = (u32)x.fs.fs_ipg * (u32)x.fs.fs_ncg;

    /* pass 1: the data of every inode that is in use */
    for (ino = 0; ino < nino && rc == 0; ino++) {
        u32 fsba = ino_to_fsba(&x.fs, ino);
        struct dinode di;

        memcpy(&di, FADDR(&x, fsba) + (ino % (u32)x.fs.fs_inopb) * 128U, 128);
        if (di.di_mode == 0 || fastlink(&x, &di))
            continue;
        /* a directory's entries first: reading them needs the indirect
        ** blocks still in host order; the trees are converted after */
        if ((di.di_mode & IFMT) == IFDIR) {
            size = di.di_size_lo;
            for (lbn = 0; (lbn << x.fs.fs_bshift) < size && rc == 0; lbn++) {
                u32 run;

                nb = xmap(&x, &di, lbn);
                run = size - (lbn << x.fs.fs_bshift);
                if (run > (u32)x.fs.fs_bsize)
                    run = (u32)x.fs.fs_bsize;
                if (!inimg(&x, nb, howmany(run, (u32)x.fs.fs_fsize))) {
                    x.err = "directory block outside the image";
                    rc = -1;
                    break;
                }
                rc = swap_dirblock(&x, FADDR(&x, nb), run & ~511U);
            }
        }
        for (c = 0; c < NIADDR && rc == 0; c++)
            if (di.di_ib[c] != 0)
                rc = swap_tree(&x, (u32)di.di_ib[c], (int)c + 1);
    }
    /* pass 2: the inode tables */
    for (c = 0; c < (u32)x.fs.fs_ncg && rc == 0; c++) {
        tab = (struct dinode *)FADDR(&x, cgimin(&x.fs, c));
        for (off = 0; off < (u32)x.fs.fs_ipg; off++) {
            int fast = fastlink(&x, &tab[off]);

            if (tab[off].di_mode == 0 && tab[off].di_nlink == 0)
                fast = 1;       /* free inode: all zero, nothing to swap */
            swap_inode(&tab[off], fast);
        }
    }
    /* pass 3: groups, summary area, superblocks */
    for (c = 0; c < (u32)x.fs.fs_ncg && rc == 0; c++) {
        swap_cg(&x, FADDR(&x, cgtod(&x.fs, c)));
        swap_sb(FADDR(&x, cgsblock(&x.fs, c)));     /* also group 0's copy */
    }
    swwords(FADDR(&x, (u32)x.fs.fs_csaddr), (u32)x.fs.fs_cssize);
    swap_sb(img + SBOFF);
    if (rc != 0)
        snprintf(err, errsz, "%s", x.err ? x.err : "export failed");
    return rc;
}
