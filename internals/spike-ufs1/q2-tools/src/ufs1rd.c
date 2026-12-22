/*
** UFS1RD -- spike ufsd#209, question 2 (internals/spike-ufs1/q2-tools).
**
** Reads a big-endian 4.4BSD UFS1 image that sits unchanged in a BDAM data set
** (DD IMAGE, RECFM=U, BLKSIZE=4096, one BDAM record = one 4096-byte image
** block) and shows that the structure is readable on MVS: boot area, super
** block, inode 2 (the root directory), a directory listing and files, including
** one that needs a single indirect block.
**
** Read-only: the DCB is opened for INPUT, nothing is ever written.  No product
** code uses or links this.
**
** Statements (DD SYSIN, one per line, '*' starts a comment):
**
**   RAW n                      hex dump of the first 64 bytes of BDAM record n
**   IMGSUM n                   CRC-32 over the first n records (compare with the file)
**   SB                         boot area, super block fields, byte order
**   INO n                      the 128-byte inode n
**   LS path                    directory listing (names are shown as stored,
**                              ASCII bytes, in hex and translated to EBCDIC)
**   CAT path                   the file, translated to EBCDIC (text files)
**   SUM path                   length, CRC-32 and the data block map
**   PATTERN path m a p         checks that byte i of the file is (i*m+a)%p
**
** The image is UFS1 as NetBSD's makefs writes it, in S/370 byte order:
** the integers are read in place, no swapping.
**
** Output lines start with "U ".  Return code: 0 all statements passed,
** 4 a PATTERN or lookup failed, 8 the image is not UFS1 (magic) or a read failed.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/osio.h>

#define BLK        4096          /* BDAM record = image block        */
#define SBOFF      8192UL        /* byte offset of the super block   */
#define MAGIC_UFS1 0x00011954UL  /* fs_magic, at super block + 1372  */
#define MAGIC_SWAP 0x54190100UL  /* the same value read byte-swapped */

/* super block field offsets (struct fs of 4.4BSD / NetBSD, UFS1) */
#define SB_SBLKNO    8
#define SB_CBLKNO    12
#define SB_IBLKNO    16
#define SB_DBLKNO    20
#define SB_NCG       44
#define SB_BSIZE     48
#define SB_FSIZE     52
#define SB_FRAG      56
#define SB_SBSIZE    104
#define SB_NINDIR    116
#define SB_INOPB     120
#define SB_CGSIZE    160
#define SB_IPG       184
#define SB_FPG       188
#define SB_FMOD      208
#define SB_CLEAN     209
#define SB_TIME      1072        /* fs_time (int64)                  */
#define SB_SIZE      1080        /* fs_size, in fragments (int64)    */
#define SB_DSIZE     1088        /* fs_dsize, in fragments (int64)   */
#define SB_INODEFMT  1324        /* fs_old_inodefmt                  */
#define SB_MAGIC     1372

/* inode (struct ufs1_dinode, 128 bytes) */
#define DI_MODE   0
#define DI_NLINK  2
#define DI_OLDIDS 4
#define DI_SIZE   8
#define DI_MTIME  24
#define DI_DB     40
#define DI_IB     88
#define DI_BLOCKS 104
#define DI_UID    112
#define DI_GID    116
#define DI_WORDS  120            /* two words: di_modrev / di_spare  */
#define DINODE    128
#define NDADDR    12

static DCB           *dcb;
static unsigned char  cache[BLK];
static unsigned       cache_rec = 0xFFFFFFFFU;
static int            rc_all = 0;

/* super block, as read */
static unsigned char  sb[BLK];
static unsigned       bsize, fsize, iblkno, ipg, fpg, nindir;
static int            sb_ok;

/* ASCII <-> EBCDIC for the printable range, built from this file's own
** character literals (EBCDIC when cc370 compiles them) */
static unsigned char  a2e[256];
static unsigned char  e2a[256];

static void
init_tables(void)
{
    static const char pr[] =
        " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_"
        "`abcdefghijklmnopqrstuvwxyz{|}~";
    unsigned i;

    for (i = 0; i < 256; i++) { a2e[i] = '.'; e2a[i] = '.'; }
    for (i = 0; i < sizeof(pr) - 1; i++) {
        a2e[0x20 + i] = (unsigned char)pr[i];
        e2a[(unsigned char)pr[i]] = (unsigned char)(0x20 + i);
    }
    a2e['\n'] = '\n';
}

static unsigned
be32(const unsigned char *p)
{
    return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) |
           ((unsigned)p[2] << 8) | (unsigned)p[3];
}

static unsigned
be16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

/* ------------------------------------------------------------------ */
/* BDAM                                                                */
/* ------------------------------------------------------------------ */

static int
rec_read(unsigned rec)
{
    DECB decb;
    int  rc;

    if (rec == cache_rec) return 0;
    memset(&decb, 0, sizeof(decb));
    osdread(&decb, dcb, cache, BLK, rec);
    rc = oscheck(&decb);
    if (rc) {
        printf("U READ ERROR record %u rc=%d\n", rec, rc);
        cache_rec = 0xFFFFFFFFU;
        return rc;
    }
    cache_rec = rec;
    return 0;
}

/* len bytes at byte offset off of the image; must not cross a record */
static int
img_read(unsigned long off, void *buf, unsigned len)
{
    unsigned rec = (unsigned)(off / BLK), in = (unsigned)(off % BLK);

    if (in + len > BLK) {
        printf("U internal: read of %u bytes at %lu crosses a record\n", len, off);
        return 8;
    }
    if (rec_read(rec)) return 8;
    memcpy(buf, cache + in, len);
    return 0;
}

static void
hexdump(const unsigned char *p, unsigned n, unsigned long base)
{
    unsigned i, j;

    for (i = 0; i < n; i += 16) {
        printf("U %08lX:", base + i);
        for (j = 0; j < 16 && i + j < n; j++) {
            if (j % 4 == 0) printf(" ");
            printf("%02X", p[i + j]);
        }
        printf("\n");
    }
}

/* ------------------------------------------------------------------ */
/* UFS1                                                                */
/* ------------------------------------------------------------------ */

static int
read_sb(void)
{
    unsigned long magic;

    /* the super block spans records 2 and 3; the fields used here lie in the
       first 1376 bytes, i.e. in record 2 */
    if (sb_ok) return 0;
    if (rec_read(2)) return 8;
    memcpy(sb, cache, BLK);
    magic = be32(sb + SB_MAGIC);
    if (magic != MAGIC_UFS1) {
        printf("U not a big-endian UFS1 super block: fs_magic=%08lX at byte %lu"
               " (UFS1 is %08lX, byte-swapped %08lX)\n",
               magic, SBOFF + SB_MAGIC, MAGIC_UFS1, MAGIC_SWAP);
        return 8;
    }
    bsize  = be32(sb + SB_BSIZE);
    fsize  = be32(sb + SB_FSIZE);
    iblkno = be32(sb + SB_IBLKNO);
    ipg    = be32(sb + SB_IPG);
    fpg    = be32(sb + SB_FPG);
    nindir = be32(sb + SB_NINDIR);
    if (bsize != BLK || fsize == 0 || bsize % fsize) {
        printf("U unsupported geometry bsize=%u fsize=%u (this reader needs bsize=%u)\n",
               bsize, fsize, BLK);
        return 8;
    }
    sb_ok = 1;
    return 0;
}

static int
get_inode(unsigned ino, unsigned char *dip)
{
    unsigned cg = ino / ipg, idx = ino % ipg;
    unsigned long off = ((unsigned long)cg * fpg + iblkno) * fsize +
                        (unsigned long)idx * DINODE;

    return img_read(off, dip, DINODE);
}

/* logical block lbn of the file -> fragment address, 0 = hole */
static int
bmap(const unsigned char *dip, unsigned lbn, unsigned *frag)
{
    unsigned char w[4];
    unsigned long off;
    unsigned ib;

    if (lbn < NDADDR) { *frag = be32(dip + DI_DB + 4 * lbn); return 0; }
    lbn -= NDADDR;
    if (lbn < nindir) {
        ib = be32(dip + DI_IB);
        if (!ib) { *frag = 0; return 0; }
        off = (unsigned long)ib * fsize + 4UL * lbn;
        if (img_read(off, w, 4)) return 8;
        *frag = be32(w);
        return 0;
    }
    lbn -= nindir;
    if (lbn < nindir * nindir) {
        ib = be32(dip + DI_IB + 4);
        if (!ib) { *frag = 0; return 0; }
        off = (unsigned long)ib * fsize + 4UL * (lbn / nindir);
        if (img_read(off, w, 4)) return 8;
        ib = be32(w);
        if (!ib) { *frag = 0; return 0; }
        off = (unsigned long)ib * fsize + 4UL * (lbn % nindir);
        if (img_read(off, w, 4)) return 8;
        *frag = be32(w);
        return 0;
    }
    printf("U file block %u needs a triple indirect block (not supported here)\n", lbn);
    return 8;
}

static unsigned long
di_size(const unsigned char *dip)
{
    return be32(dip + DI_SIZE + 4);       /* the high word is 0 for the test files */
}

/* read len bytes at byte pos of the file into buf; returns bytes read or -1 */
static long
file_read(const unsigned char *dip, unsigned long pos, void *buf, unsigned len)
{
    unsigned long size = di_size(dip), done = 0;
    unsigned char *out = (unsigned char *)buf;

    while (done < len && pos + done < size) {
        unsigned long p = pos + done;
        unsigned lbn = (unsigned)(p / bsize), in = (unsigned)(p % bsize), n, frag;

        n = bsize - in;
        if (n > len - done) n = (unsigned)(len - done);
        if (n > size - p) n = (unsigned)(size - p);
        if (bmap(dip, lbn, &frag)) return -1;
        if (frag == 0) memset(out + done, 0, n);
        else if (img_read((unsigned long)frag * fsize + in, out + done, n)) return -1;
        done += n;
    }
    return (long)done;
}

static void
print_ascii_name(const unsigned char *nm, unsigned n)
{
    unsigned i;

    for (i = 0; i < n; i++) putchar(a2e[nm[i]]);
}

/* find name (ASCII bytes) in directory inode; returns inode number or 0 */
static unsigned
dir_lookup(const unsigned char *dip, const unsigned char *name, unsigned namlen)
{
    unsigned char buf[1024];
    unsigned long size = di_size(dip), pos = 0;

    while (pos < size) {
        unsigned n = 512;                 /* UFS directories are built of 512-byte chunks */
        unsigned off = 0;

        if (file_read(dip, pos, buf, n) != (long)n) return 0;
        while (off < n) {
            unsigned ino = be32(buf + off), reclen = be16(buf + off + 4), nl = buf[off + 7];

            if (reclen == 0) break;
            if (ino && nl == namlen && memcmp(buf + off + 8, name, namlen) == 0) return ino;
            off += reclen;
        }
        pos += n;
    }
    return 0;
}

/* path (EBCDIC, as typed in SYSIN) -> inode number, 0 = not found */
static unsigned
namei(const char *path, unsigned char *dip)
{
    unsigned ino = 2;
    unsigned char comp[256];
    unsigned n;

    if (get_inode(ino, dip)) return 0;
    while (*path) {
        while (*path == '/') path++;
        if (!*path) break;
        for (n = 0; *path && *path != '/' && n < sizeof(comp); n++, path++)
            comp[n] = e2a[(unsigned char)*path];
        ino = dir_lookup(dip, comp, n);
        if (!ino || get_inode(ino, dip)) return 0;
    }
    return ino;
}

/* ------------------------------------------------------------------ */
/* statements                                                          */
/* ------------------------------------------------------------------ */

static unsigned long
crc_update(unsigned long crc, const unsigned char *p, unsigned n)
{
    static unsigned long tab[256];
    unsigned i, k;

    if (!tab[1]) {
        for (i = 0; i < 256; i++) {
            unsigned long c = i;
            for (k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
            tab[i] = c;
        }
    }
    for (i = 0; i < n; i++) crc = tab[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

static int
do_raw(const char *arg)
{
    unsigned rec = (unsigned)strtoul(arg, NULL, 10);

    if (rec_read(rec)) return 8;
    printf("U BDAM record %u (first 64 of %d bytes)\n", rec, BLK);
    hexdump(cache, 64, (unsigned long)rec * BLK);
    return 0;
}

/* CRC-32 over the first n records of the data set: the same bytes as the
** image file on the host? */
static int
do_imgsum(const char *arg)
{
    unsigned n = (unsigned)strtoul(arg, NULL, 10), r;
    unsigned long crc = 0xFFFFFFFFUL;

    for (r = 0; r < n; r++) {
        if (rec_read(r)) return 8;
        crc = crc_update(crc, cache, BLK);
    }
    printf("U IMGSUM %u records, %lu bytes, crc32=%08lX\n", n, (unsigned long)n * BLK, crc ^ 0xFFFFFFFFUL);
    return 0;
}

static int
do_sb(void)
{
    unsigned char boot[16];

    if (img_read(0, boot, 16)) return 8;
    printf("U boot area, bytes 0-15 (UFS1 leaves it unused; UFSD format 1 keeps its boot block here):\n");
    hexdump(boot, 16, 0);
    if (rec_read(2)) return 8;
    printf("U super block starts at byte %lu (record 2); first 64 bytes:\n", SBOFF);
    hexdump(cache, 64, SBOFF);
    printf("U fs_magic at super block + %d (byte %lu), 16 bytes:\n", SB_MAGIC, SBOFF + SB_MAGIC);
    hexdump(cache + SB_MAGIC - 4, 16, SBOFF + SB_MAGIC - 4);
    if (read_sb()) return 8;
    printf("U fs_magic     = 0x%08X   (UFS1 magic 0x00011954, read as a big-endian word)\n", be32(sb + SB_MAGIC));
    printf("U fs_bsize     = %u\n", bsize);
    printf("U fs_fsize     = %u\n", fsize);
    printf("U fs_frag      = %u\n", be32(sb + SB_FRAG));
    printf("U fs_sblkno    = %u (fragments)\n", be32(sb + SB_SBLKNO));
    printf("U fs_cblkno    = %u\n", be32(sb + SB_CBLKNO));
    printf("U fs_iblkno    = %u\n", iblkno);
    printf("U fs_dblkno    = %u\n", be32(sb + SB_DBLKNO));
    printf("U fs_ncg       = %u\n", be32(sb + SB_NCG));
    printf("U fs_ipg       = %u\n", ipg);
    printf("U fs_fpg       = %u\n", fpg);
    printf("U fs_nindir    = %u\n", nindir);
    printf("U fs_inopb     = %u\n", be32(sb + SB_INOPB));
    printf("U fs_sbsize    = %u\n", be32(sb + SB_SBSIZE));
    printf("U fs_cgsize    = %u\n", be32(sb + SB_CGSIZE));
    printf("U fs_size      = %u fragments\n", be32(sb + SB_SIZE + 4));
    printf("U fs_dsize     = %u fragments\n", be32(sb + SB_DSIZE + 4));
    printf("U fs_clean     = %u, fs_fmod = %u\n", sb[SB_CLEAN], sb[SB_FMOD]);
    printf("U fs_old_inodefmt = %d (2 = 4.4BSD inodes)\n", (int)be32(sb + SB_INODEFMT));
    return 0;
}

static int
do_ino(const char *arg)
{
    unsigned n = (unsigned)strtoul(arg, NULL, 10);
    unsigned char dip[DINODE];

    if (get_inode(n, dip)) return 8;
    printf("U inode %u at byte %lu:\n", n,
           ((unsigned long)(n / ipg) * fpg + iblkno) * fsize + (unsigned long)(n % ipg) * DINODE);
    hexdump(dip, DINODE, 0);
    printf("U   mode %06o nlink %u size %lu uid %u gid %u blocks %u\n",
           be16(dip + DI_MODE), be16(dip + DI_NLINK), di_size(dip),
           be32(dip + DI_UID), be32(dip + DI_GID), be32(dip + DI_BLOCKS));
    printf("U   di_oldids[4..7] = %08X   words[120..127] = %08X %08X\n",
           be32(dip + DI_OLDIDS), be32(dip + DI_WORDS), be32(dip + DI_WORDS + 4));
    return 0;
}

static int
do_ls(const char *path)
{
    unsigned char dip[DINODE], buf[512], idip[DINODE];
    unsigned long size, pos;
    unsigned ino = namei(path, dip);

    if (!ino) { printf("U LS %s: not found\n", path); return 4; }
    if ((be16(dip + DI_MODE) & 0170000) != 0040000) { printf("U LS %s: not a directory\n", path); return 4; }
    size = di_size(dip);
    printf("U directory %s = inode %u, %lu bytes\n", path, ino, size);
    for (pos = 0; pos < size; pos += 512) {
        unsigned off = 0, n = 512;

        if (file_read(dip, pos, buf, n) != (long)n) return 8;
        while (off < n) {
            unsigned eino = be32(buf + off), reclen = be16(buf + off + 4);
            unsigned type = buf[off + 6], nl = buf[off + 7], i;

            if (reclen == 0) break;
            if (eino) {
                printf("U   ino %2u reclen %3u type %u namlen %2u  ", eino, reclen, type, nl);
                for (i = 0; i < nl; i++) printf("%02X", buf[off + 8 + i]);
                printf("  as ASCII \"");
                print_ascii_name(buf + off + 8, nl);
                printf("\"  as EBCDIC \"");
                for (i = 0; i < nl; i++) putchar(buf[off + 8 + i] >= 0x40 ? buf[off + 8 + i] : '.');
                printf("\"");
                if (get_inode(eino, idip) == 0)
                    printf("  mode %06o size %lu", be16(idip + DI_MODE), di_size(idip));
                printf("\n");
            }
            off += reclen;
        }
    }
    return 0;
}

static int
do_cat(const char *path)
{
    unsigned char dip[DINODE], buf[256];
    unsigned long size, pos = 0;
    long n;
    unsigned i, ino = namei(path, dip);

    if (!ino) { printf("U CAT %s: not found\n", path); return 4; }
    size = di_size(dip);
    printf("U file %s = inode %u, %lu bytes, content translated to EBCDIC:\n", path, ino, size);
    while (pos < size) {
        n = file_read(dip, pos, buf, sizeof(buf));
        if (n <= 0) return 8;
        printf("U | ");
        for (i = 0; i < (unsigned)n; i++) {
            if (buf[i] == 0x0A) { printf("\nU | "); }
            else putchar(a2e[buf[i]]);
        }
        printf("\n");
        pos += (unsigned long)n;
    }
    return 0;
}

static int
do_sum(const char *path)
{
    unsigned char dip[DINODE], buf[BLK];
    unsigned long size, pos = 0, crc = 0xFFFFFFFFUL;
    long n;
    unsigned i, ino = namei(path, dip), frag;

    if (!ino) { printf("U SUM %s: not found\n", path); return 4; }
    size = di_size(dip);
    printf("U file %s = inode %u, %lu bytes, db[0..11]=", path, ino, size);
    for (i = 0; i < NDADDR; i++) printf("%u ", be32(dip + DI_DB + 4 * i));
    printf("ib[0..2]=%u %u %u\n", be32(dip + DI_IB), be32(dip + DI_IB + 4), be32(dip + DI_IB + 8));
    while (pos < size) {
        n = file_read(dip, pos, buf, sizeof(buf));
        if (n <= 0) return 8;
        crc = crc_update(crc, buf, (unsigned)n);
        pos += (unsigned long)n;
    }
    printf("U SUM %s size=%lu crc32=%08lX\n", path, size, crc ^ 0xFFFFFFFFUL);
    if (size > (unsigned long)NDADDR * bsize) {
        i = (unsigned)(NDADDR);
        if (bmap(dip, i, &frag) == 0)
            printf("U   logical block %u comes from the single indirect block at fragment %u: fragment %u\n",
                   i, be32(dip + DI_IB), frag);
    }
    return 0;
}

static int
do_pattern(const char *args)
{
    char path[200];
    unsigned long m, a, p, size, i, bad = 0, pos = 0;
    unsigned char dip[DINODE], buf[BLK];
    unsigned ino;
    long n;
    int k;

    if (sscanf(args, "%199s %lu %lu %lu", path, &m, &a, &p) != 4) {
        printf("U PATTERN: need path m a p\n");
        return 4;
    }
    ino = namei(path, dip);
    if (!ino) { printf("U PATTERN %s: not found\n", path); return 4; }
    size = di_size(dip);
    while (pos < size) {
        n = file_read(dip, pos, buf, sizeof(buf));
        if (n <= 0) return 8;
        for (k = 0; k < n; k++) {
            i = pos + (unsigned long)k;
            if (buf[k] != (unsigned char)((i * m + a) % p)) bad++;
        }
        pos += (unsigned long)n;
    }
    printf("U PATTERN %s size=%lu byte[i]=(i*%lu+%lu)%%%lu mismatches=%lu %s\n",
           path, size, m, a, p, bad, bad ? "FAILED" : "OK");
    return bad ? 4 : 0;
}

int
main(void)
{
    char line[256];
    FILE *in;
    size_t l;
    int r;

    init_tables();
    dcb = osddcb("IMAGE");
    if (!dcb) { printf("U cannot build a DCB for DD IMAGE\n"); return 12; }
    if (osdopenm(dcb, 0, "r")) { printf("U cannot open DD IMAGE for BDAM input\n"); return 12; }
    printf("U UFS1RD: DD IMAGE open, BLKSIZE=%d LRECL=%d RECFM=%02X\n",
           (int)dcb->dcbblksi, (int)dcb->dcblrecl, (unsigned)dcb->dcbrecfm);
    in = fopen("DD:SYSIN", "r");
    if (!in) { printf("U no SYSIN\n"); return 12; }
    while (fgets(line, sizeof(line), in)) {
        l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == ' ')) line[--l] = '\0';
        if (!l || line[0] == '*') continue;
        printf("U > %s\n", line);
        r = 0;
        if (strncmp(line, "RAW ", 4) == 0)          r = do_raw(line + 4);
        else if (strncmp(line, "IMGSUM ", 7) == 0)  r = do_imgsum(line + 7);
        else if (strcmp(line, "SB") == 0)           r = do_sb();
        else if (strncmp(line, "INO ", 4) == 0)     { if (read_sb()) r = 8; else r = do_ino(line + 4); }
        else if (strncmp(line, "LS ", 3) == 0)      { if (read_sb()) r = 8; else r = do_ls(line + 3); }
        else if (strncmp(line, "CAT ", 4) == 0)     { if (read_sb()) r = 8; else r = do_cat(line + 4); }
        else if (strncmp(line, "SUM ", 4) == 0)     { if (read_sb()) r = 8; else r = do_sum(line + 4); }
        else if (strncmp(line, "PATTERN ", 8) == 0) { if (read_sb()) r = 8; else r = do_pattern(line + 8); }
        else { printf("U unknown statement\n"); r = 4; }
        if (r > rc_all) rc_all = r;
        fflush(stdout);
    }
    fclose(in);
    osdclose(dcb, 1);
    printf("U UFS1RD end rc=%d\n", rc_all);
    return rc_all;
}
