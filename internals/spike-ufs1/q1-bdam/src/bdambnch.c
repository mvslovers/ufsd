/* BDAMBNCH.C - spike ufsd#209 question 1: BDAM records per fragment vs.
**              records per block
**
** Not product code.  Measures what one 4 KB logical block costs to read and
** write when the BDAM record is
**
**   B   one 4096-byte record                     BDAM (osdread/osdwrite),
**                                                the path of ufsd_blk_read
**                                                and ufsd_blk_write: this is
**                                                the format 1 control
**   BX  one 4096-byte record                     EXCP, one record per chain
**   A1  FPB fragment records, one BDAM request   each, CHECKed one by one
**   A2  FPB fragment records, FPB BDAM requests  issued, then CHECKed
**   AX  FPB fragment records in ONE EXCP         chain (SEARCH ID, TIC,
**                                                FPB x READ/WRITE DATA)
**
** FPB = 4096 / fragment size.  A fragment-sized update (the case that
** separates A from B) is one WRITE of one record on A and read-modify-write
** of the whole block on B and BX.
**
** SYSIN statements, one per line, keywords KEY=VALUE:
**
**   PROBE  DD=ddn RECSZ=n TRKS=n      records per track of a probe data set
**   FILL   DD=ddn RECSZ=n BLOCKS=n    write the pattern, BSAM, whole tracks
**   VERIFY DD=ddn RECSZ=n BLOCKS=n    read everything back, compare
**   RUN    BLOCKS=n M=n REPS=n SEED=n FRAG=n NB=n NA=n [VARS=..] [OPS=..]
**
** Layout of a logical block b on a track of n records: fragments per block
** k, blocks per track bpt = n / k (a block never crosses a track, so that one
** chain can read it); record index of fragment j is
**   (b / bpt) * n + (b % bpt) * k + j.
** With k = 1 that is b itself.  The n % k records left over on every track
** are written with a filler pattern and never addressed.
**
** Output lines start with "R " (one per measurement) or "I " (information);
** every number is a count or microseconds from the TOD clock.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <mvs/osio.h>
#include <mvs/recovery.h>

#define BLK        4096U
#define XWSIZE     2048U             /* EXCP work area, see struct xw */
#define POOLW      65536U            /* pattern pool, 256 KB */
#define MAXK       24U               /* records of one chain: a 3350 track holds 27 512-byte records, so 8 fragments x 3 blocks = 24 */

/* ------------------------------------------------------------------ */
/* clock                                                               */
/* ------------------------------------------------------------------ */

/* TOD clock in microseconds, modulo 2**32 (71 minutes): deltas only. */
static unsigned
us_now(void)
{
    unsigned t[2];

    __asm__("STCK 0(%0)" : : "r"(t) : "memory");
    return (t[0] << 20) | (t[1] >> 12);
}

/* ------------------------------------------------------------------ */
/* data set context                                                    */
/* ------------------------------------------------------------------ */

typedef struct ds DS;
struct ds {
    char     ddn[9];
    DCB     *bd;           /* BDAM DCB, osddcb/osdopen          */
    DCB     *xd;           /* EXCP DCB, osxdcb/osxopen          */
    unsigned recsz;        /* record size                       */
    unsigned k;            /* fragments per block (BLK/recsz)   */
    unsigned n;            /* records per track                 */
    unsigned bpt;          /* blocks per track = n / k          */
    unsigned nblk;         /* logical blocks in use             */
    char    *xwork;        /* EXCP work area (aligned)          */
    char    *xraw;
};

static unsigned *pool;                 /* random pattern, POOLW words   */
static unsigned  n_4096, n_2048, n_1024, n_512;   /* probed records per track */

static unsigned
set_n(unsigned recsz, unsigned n)
{
    switch (recsz) {
    case 4096: n_4096 = n; break;
    case 2048: n_2048 = n; break;
    case 1024: n_1024 = n; break;
    case  512: n_512  = n; break;
    }
    return n;
}

static unsigned
get_n(unsigned recsz)
{
    switch (recsz) {
    case 4096: return n_4096;
    case 2048: return n_2048;
    case 1024: return n_1024;
    case  512: return n_512;
    }
    return 0;
}

static unsigned
xs_next(unsigned *s)
{
    unsigned x = *s;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static int
pool_init(void)
{
    unsigned i, s = 0x9E3779B9U;

    pool = (unsigned *)malloc(POOLW * sizeof(unsigned));
    if (!pool) return -1;
    for (i = 0; i < POOLW; i++) pool[i] = xs_next(&s);
    return 0;
}

/* The image of logical block b with fragment size frag, generation stamp g.
** Word 0 of every fragment is its id, word 1 the generation. */
static void
make_block(unsigned char *buf, unsigned b, unsigned frag, unsigned g)
{
    unsigned off = (b * 1237U) % (POOLW - BLK / 4U);
    unsigned k   = BLK / frag;
    unsigned j;
    unsigned *w;

    memcpy(buf, pool + off, BLK);
    for (j = 0; j < k; j++) {
        w = (unsigned *)(buf + j * frag);
        w[0] = b * k + j;
        w[1] = g;
    }
}

/* Compare a block with the pattern, ignoring the generation word.  0 = ok. */
static int
check_block(const unsigned char *buf, unsigned b, unsigned frag)
{
    unsigned off = (b * 1237U) % (POOLW - BLK / 4U);
    unsigned k   = BLK / frag;
    unsigned j, i, nw = frag / 4U;
    const unsigned *w, *p;

    for (j = 0; j < k; j++) {
        w = (const unsigned *)(buf + j * frag);
        p = pool + off + j * nw;
        if (w[0] != b * k + j) return 1;
        for (i = 2; i < nw; i++)
            if (w[i] != p[i]) return 2;
    }
    return 0;
}

/* Cheap check used inside timed loops: fragment ids only. */
static int
check_ids(const unsigned char *buf, unsigned b, unsigned frag)
{
    unsigned k = BLK / frag, j;

    for (j = 0; j < k; j++)
        if (((const unsigned *)(buf + j * frag))[0] != b * k + j) return 1;
    return 0;
}

static unsigned
rec_index(const DS *d, unsigned b, unsigned j)
{
    return (b / d->bpt) * d->n + (b % d->bpt) * d->k + j;
}

/* ------------------------------------------------------------------ */
/* open / close                                                        */
/* ------------------------------------------------------------------ */

static int
ds_open(DS *d, const char *ddn, unsigned recsz, unsigned n, unsigned nblk)
{
    memset(d, 0, sizeof(*d));
    strcpy(d->ddn, ddn);
    d->recsz = recsz;
    d->k     = BLK / recsz;
    d->n     = n;
    d->bpt   = n / d->k;
    d->nblk  = nblk;

    d->bd = osddcb(ddn);
    if (!d->bd) { printf("I OPEN %s: osddcb failed\n", ddn); return -1; }
    if (osdopen(d->bd, 0)) { printf("I OPEN %s: BDAM open failed\n", ddn); return -1; }
    d->xd = osxdcb(ddn, NULL);
    if (!d->xd) { printf("I OPEN %s: osxdcb failed\n", ddn); return -1; }
    if (osxopen(d->xd, 0)) { printf("I OPEN %s: EXCP open failed\n", ddn); return -1; }
    d->xraw = (char *)malloc(XWSIZE + 8);
    if (!d->xraw) return -1;
    d->xwork = (char *)(((unsigned)d->xraw + 7U) & ~7U);
    return 0;
}

static void
ds_close(DS *d)
{
    if (d->xd) osxclose(d->xd, 1);
    if (d->bd) osdclose(d->bd, 1);
    free(d->xraw);
    d->xd = d->bd = NULL;
}

/* ------------------------------------------------------------------ */
/* EXCP chain: nrec consecutive records of one track, one EXCP         */
/* ------------------------------------------------------------------ */

static unsigned x_errs;                /* first failure is described */

typedef struct xw XW;
struct xw {
    unsigned ccw[2 * 3 * MAXK];        /* up to MAXK x (SEARCH, TIC, data) */
    unsigned ecb;
    unsigned char sarg[MAXK][8];       /* CCHHR for each record's SEARCH   */
    IOB      iob;
};

typedef char xw_fits[(sizeof(XW) <= XWSIZE) ? 1 : -1];   /* compile-time check */

/* One EXCP for nrec consecutive records of one track.
**
** Read: SEARCH ID EQUAL, TIC, then nrec READ DATA, command-chained; every
** READ DATA after the first takes the next record on the track.
** Write: the same chain is rejected by the device (sense 80, command
** reject: a WRITE DATA may not follow a WRITE DATA), so every record gets
** its own SEARCH ID EQUAL, TIC, WRITE DATA. */
static int
x_chain(DS *d, unsigned rec, unsigned nrec, unsigned char *buf, int write)
{
    XW      *w = (XW *)(d->xwork);     /* 8-aligned, see ds_open        */
    unsigned i, c = 0;
    int      rc;

    memset(w, 0, sizeof(*w));
    if (osxcalc(d->xd, d->n, rec, w->iob.iobseek) < 0) return -1;

    /* SEARCH ID EQUAL on CCHHR, TIC back on not equal */
    w->sarg[0][0] = w->iob.iobseek[3];
    w->sarg[0][1] = w->iob.iobseek[4];
    w->sarg[0][2] = w->iob.iobseek[5];
    w->sarg[0][3] = w->iob.iobseek[6];
    w->sarg[0][4] = w->iob.iobseek[7];
    if (!write) {
        w->ccw[c++] = 0x31000000U | (unsigned)w->sarg[0];
        w->ccw[c++] = 0x40000005U;
        w->ccw[c++] = 0x08000000U | (unsigned)&w->ccw[0];
        w->ccw[c++] = 0x40000000U;
        for (i = 0; i < nrec; i++) {
            w->ccw[c++] = 0x06000000U | (unsigned)(buf + i * d->recsz);
            w->ccw[c++] = (i + 1 < nrec ? 0x40000000U : 0U) | d->recsz;
        }
    } else {
        for (i = 0; i < nrec; i++) {
            memcpy(w->sarg[i], w->sarg[0], 5);
            w->sarg[i][4] = (unsigned char)(w->sarg[0][4] + i);
            w->ccw[c]     = 0x31000000U | (unsigned)w->sarg[i];
            w->ccw[c + 1] = 0x40000005U;
            w->ccw[c + 2] = 0x08000000U | (unsigned)&w->ccw[c];
            w->ccw[c + 3] = 0x40000000U;
            w->ccw[c + 4] = 0x05000000U | (unsigned)(buf + i * d->recsz);
            w->ccw[c + 5] = (i + 1 < nrec ? 0x40000000U : 0U) | d->recsz;
            c += 6;
        }
    }

    w->iob.iobflag1 = IOBCMDCH | IOBUNREL | IOBRSTRT;
    w->iob.iobecbpt = &w->ecb;
    w->iob.iobstart = w->ccw;
    w->iob.iobdcbpt = d->xd;

    __asm__("EXCP (%0)" : : "r"(&w->iob.iobflag1)
            : "0", "1", "14", "15", "memory");
    __asm__("WAIT 1,ECB=(%0)" : : "r"(&w->ecb) : "0", "1", "14", "15", "memory");

    rc = (int)(w->ecb >> 24);
    if (rc != 0x7F && !x_errs++)
        printf("I XERR write=%d rec=%u nrec=%u ecb=%08X sense=%02X%02X\n",
               write, rec, nrec, w->ecb, (unsigned char)w->iob.iobsens0,
               (unsigned char)w->iob.iobsens1);
    return rc == 0x7F ? 0 : rc;
}

/* ------------------------------------------------------------------ */
/* BDAM helpers                                                        */
/* ------------------------------------------------------------------ */

static int
b_read(DS *d, unsigned rec, void *buf)
{
    DECB decb;

    memset(&decb, 0, sizeof(decb));
    osdread(&decb, d->bd, buf, (int)d->recsz, rec);
    return oscheck(&decb);
}

static int
b_write(DS *d, unsigned rec, void *buf)
{
    DECB decb;

    memset(&decb, 0, sizeof(decb));
    osdwrite(&decb, d->bd, buf, (int)d->recsz, rec);
    return oscheck(&decb);
}

/* ------------------------------------------------------------------ */
/* variants                                                            */
/* ------------------------------------------------------------------ */

enum { V_B, V_BX, V_A1, V_A2, V_AX, V_COUNT };
static const char *vname[V_COUNT] = { "B", "BX", "A1", "A2", "AX" };

enum { O_RSEQ, O_RRND, O_WSEQ, O_WRND, O_FRRND, O_FWRND, O_RHOT, O_RTRK, O_COUNT };
static const char *oname[O_COUNT] =
    { "R-seq", "R-rnd", "W-seq", "W-rnd", "FR-rnd", "FW-rnd", "R-hot", "R-trk" };

/* Does variant v use the per-block (B, BX) or per-fragment (A*) data set? */
static int
v_is_block(int v)
{
    return v == V_B || v == V_BX;
}

static int
rd_block(int v, DS *d, unsigned b, unsigned char *buf)
{
    unsigned j, r0 = rec_index(d, b, 0);
    DECB decb[MAXK];
    int rc = 0, c;

    switch (v) {
    case V_B:  return b_read(d, r0, buf);
    case V_BX: return x_chain(d, r0, 1, buf, 0);
    case V_A1:
        for (j = 0; j < d->k && !rc; j++)
            rc = b_read(d, r0 + j, buf + j * d->recsz);
        return rc;
    case V_A2:
        for (j = 0; j < d->k; j++) {
            memset(&decb[j], 0, sizeof(decb[j]));
            osdread(&decb[j], d->bd, buf + j * d->recsz, (int)d->recsz, r0 + j);
        }
        for (j = 0; j < d->k; j++) {
            c = oscheck(&decb[j]);
            if (c) rc = c;
        }
        return rc;
    case V_AX: return x_chain(d, r0, d->k, buf, 0);
    }
    return -1;
}

static int
wr_block(int v, DS *d, unsigned b, unsigned char *buf)
{
    unsigned j, r0 = rec_index(d, b, 0);
    DECB decb[MAXK];
    int rc = 0, c;

    switch (v) {
    case V_B:  return b_write(d, r0, buf);
    case V_BX: return x_chain(d, r0, 1, buf, 1);
    case V_A1:
        for (j = 0; j < d->k && !rc; j++)
            rc = b_write(d, r0 + j, buf + j * d->recsz);
        return rc;
    case V_A2:
        for (j = 0; j < d->k; j++) {
            memset(&decb[j], 0, sizeof(decb[j]));
            osdwrite(&decb[j], d->bd, buf + j * d->recsz, (int)d->recsz, r0 + j);
        }
        for (j = 0; j < d->k; j++) {
            c = oscheck(&decb[j]);
            if (c) rc = c;
        }
        return rc;
    case V_AX: return x_chain(d, r0, d->k, buf, 1);
    }
    return -1;
}

/* All blocks of the track that holds block b (b a multiple of bpt), one
** chain.  Only for the EXCP variants. */
static int
rd_track(DS *d, unsigned b, unsigned char *buf)
{
    return x_chain(d, rec_index(d, b, 0), d->bpt * d->k, buf, 0);
}

/* Read the fragment j of block b.  On B/BX the whole block comes in. */
static int
rd_frag(int v, DS *d, unsigned b, unsigned j, unsigned char *buf)
{
    if (v_is_block(v)) return rd_block(v, d, b, buf);
    if (v == V_AX) return x_chain(d, rec_index(d, b, j), 1, buf + j * d->recsz, 0);
    return b_read(d, rec_index(d, b, j), buf + j * d->recsz);
}

/* Replace the fragment j of block b (buf holds the new image).  On B/BX
** this is read-modify-write of the whole block: the block is read into
** rbuf first, the fragment copied over it, the block written. */
static int
wr_frag(int v, DS *d, unsigned b, unsigned j, unsigned char *buf,
        unsigned char *rbuf, unsigned fragsz)
{
    int rc;

    if (v_is_block(v)) {
        rc = rd_block(v, d, b, rbuf);
        if (rc) return rc;
        memcpy(rbuf + j * fragsz, buf + j * fragsz, fragsz);
        return wr_block(v, d, b, rbuf);
    }
    if (v == V_AX) return x_chain(d, rec_index(d, b, j), 1, buf + j * d->recsz, 1);
    return b_write(d, rec_index(d, b, j), buf + j * d->recsz);
}

/* ------------------------------------------------------------------ */
/* SYSIN                                                               */
/* ------------------------------------------------------------------ */

static const char *
kw(const char *line, const char *key)
{
    static char val[64];
    const char *p = line;
    size_t kl = strlen(key);
    size_t i;

    while ((p = strstr(p, key)) != NULL) {
        if ((p == line || p[-1] == ' ') && p[kl] == '=') {
            p += kl + 1;
            for (i = 0; i < sizeof(val) - 1 && p[i] && p[i] != ' '; i++)
                val[i] = p[i];
            val[i] = '\0';
            return val;
        }
        p += kl;
    }
    return NULL;
}

/* The value of KEY= copied into out; the pointer kw() returns is reused. */
static const char *
kws(const char *line, const char *key, char *out, size_t len)
{
    const char *v = kw(line, key);

    if (!v) return NULL;
    strncpy(out, v, len - 1);
    out[len - 1] = '\0';
    return out;
}

static unsigned
kwu(const char *line, const char *key, unsigned dflt)
{
    const char *v = kw(line, key);

    return v ? (unsigned)strtoul(v, NULL, 10) : dflt;
}

/* ------------------------------------------------------------------ */
/* PROBE and FILL: BSAM output                                         */
/* ------------------------------------------------------------------ */

static DCB *
bsam_out(const char *ddn, unsigned recsz)
{
    DCB *dcb = osbdcb(ddn, NULL);

    if (!dcb) { printf("I BSAM %s: osbdcb failed\n", ddn); return NULL; }
    if (osbopen(dcb, 0, "r")) { printf("I BSAM %s: open input failed\n", ddn); return NULL; }
    osbclose(dcb, NULL, 0, 0);
    dcb->dcbblksi = (unsigned short)recsz;
    dcb->dcblrecl = dcb->dcbblksi;
    if (osbopen(dcb, 0, "w")) { printf("I BSAM %s: open output failed\n", ddn); return NULL; }
    return dcb;
}

static int
x37(int crc)
{
    unsigned sys;

    if (crc <= 0) return 0;
    sys = ((unsigned)crc >> 12) & 0xFFFU;
    return sys == 0xB37U || sys == 0xD37U || sys == 0xE37U;
}

static int
do_probe(const char *line)
{
    char ddb[16];
    const char *ddn = kws(line, "DD", ddb, sizeof(ddb));
    unsigned recsz = kwu(line, "RECSZ", 0), trks = kwu(line, "TRKS", 0);
    unsigned count = 0;
    unsigned t0;
    DCB *dcb;
    DECB decb;
    char *buf;
    int crc;

    if (!ddn || !recsz || !trks) { printf("I PROBE: DD, RECSZ, TRKS needed\n"); return 8; }
    dcb = bsam_out(ddn, recsz);
    if (!dcb) return 8;
    buf = (char *)calloc(1, recsz);
    if (!buf) return 8;
    t0 = us_now();
    for (;;) {
        memset(&decb, 0, sizeof(decb));
        oswrite(&decb, dcb, buf, (int)recsz);
        crc = oscheck(&decb);
        if (crc) {
            if (x37(crc)) break;
            printf("I PROBE %s: write error %08X after %u\n", ddn, (unsigned)crc, count);
            return 8;
        }
        count++;
        if (count > 100000U) { printf("I PROBE %s: no end of extent\n", ddn); return 8; }
    }
    osbclose(dcb, NULL, 1, 0);
    free(buf);
    printf("I PROBE dd=%s recsz=%u tracks=%u records=%u per_track=%u rem=%u write_us=%u\n",
           ddn, recsz, trks, count, count / trks, count % trks, us_now() - t0);
    set_n(recsz, count / trks);
    return (count % trks) ? 8 : 0;
}

static int
do_fill(const char *line)
{
    char ddb[16];
    const char *ddn = kws(line, "DD", ddb, sizeof(ddb));
    unsigned recsz = kwu(line, "RECSZ", 0), nblk = kwu(line, "BLOCKS", 0);
    unsigned frag = kwu(line, "FRAG", recsz);
    unsigned n = kwu(line, "N", 0), k, bpt, ntrk, t, r, b, j, written = 0;
    unsigned t0;
    unsigned char *blk, *filler, *src;
    DCB *dcb;
    DECB decb;
    int crc;

    if (!ddn || !recsz || !nblk) { printf("I FILL: DD, RECSZ, BLOCKS needed\n"); return 8; }
    if (!n) n = get_n(recsz);
    if (!n) { printf("I FILL %s: records per track unknown, PROBE first or N=\n", ddn); return 8; }
    k = BLK / recsz;
    bpt = n / k;
    ntrk = (nblk + bpt - 1) / bpt;

    dcb = bsam_out(ddn, recsz);
    if (!dcb) return 8;
    blk    = (unsigned char *)malloc(BLK);
    filler = (unsigned char *)malloc(recsz);
    if (!blk || !filler) return 8;
    memset(filler, 0xEE, recsz);

    t0 = us_now();
    for (t = 0; t < ntrk; t++) {
        for (r = 0; r < n; r++) {
            b = t * bpt + r / k;
            j = r % k;
            if (r / k < bpt && b < nblk) {
                if (j == 0) make_block(blk, b, frag, 1);
                src = blk + j * recsz;
            } else {
                src = filler;
            }
            memset(&decb, 0, sizeof(decb));
            oswrite(&decb, dcb, src, (int)recsz);
            crc = oscheck(&decb);
            if (crc) {
                printf("I FILL %s: write error %08X at track %u record %u\n",
                       ddn, (unsigned)crc, t, r);
                return 8;
            }
            written++;
        }
    }
    osbclose(dcb, NULL, 1, 0);
    free(blk);
    free(filler);
    printf("I FILL dd=%s recsz=%u blocks=%u per_track=%u blocks_per_track=%u tracks=%u records=%u us=%u\n",
           ddn, recsz, nblk, n, bpt, ntrk, written, us_now() - t0);
    return 0;
}

/* ------------------------------------------------------------------ */
/* VERIFY and RUN                                                      */
/* ------------------------------------------------------------------ */

static int
do_verify(const char *line)
{
    char ddb[16];
    const char *ddn = kws(line, "DD", ddb, sizeof(ddb));
    unsigned recsz = kwu(line, "RECSZ", 0), nblk = kwu(line, "BLOCKS", 0);
    unsigned frag = kwu(line, "FRAG", recsz);
    unsigned n = kwu(line, "N", 0), b, bad, v, t0, total = 0;
    unsigned char *buf;
    DS d;

    if (!ddn || !recsz || !nblk) { printf("I VERIFY: DD, RECSZ, BLOCKS needed\n"); return 8; }
    if (!n) n = get_n(recsz);
    if (!n) { printf("I VERIFY %s: records per track unknown\n", ddn); return 8; }
    if (ds_open(&d, ddn, recsz, n, nblk)) return 8;
    buf = (unsigned char *)malloc(BLK);
    if (!buf) return 8;

    for (v = 0; v < V_COUNT; v++) {
        if ((recsz == BLK) != (v_is_block(v) != 0)) continue;
        bad = 0;
        t0 = us_now();
        for (b = 0; b < nblk; b++) {
            memset(buf, 0, BLK);
            if (rd_block(v, &d, b, buf) || check_block(buf, b, frag)) bad++;
        }
        printf("I VERIFY dd=%s via=%s blocks=%u bad=%u us=%u\n",
               ddn, vname[v], nblk, bad, us_now() - t0);
        total += bad;
    }
    free(buf);
    ds_close(&d);
    return total ? 8 : 0;
}

typedef struct runp RUNP;
struct runp {
    unsigned nblk, m, reps, seed, frag, nb, na;
    unsigned vmask, omask;
};

static unsigned
mask_of(const char *list, const char *const *names, unsigned cnt, unsigned dflt)
{
    char tok[16];
    unsigned m = 0, i, t;
    const char *p = list;

    if (!list) return dflt;
    while (*p) {
        t = 0;
        while (*p && *p != ',' && t < sizeof(tok) - 1) tok[t++] = *p++;
        tok[t] = '\0';
        if (*p == ',') p++;
        for (i = 0; i < cnt; i++)
            if (strcmp(tok, names[i]) == 0) m |= 1U << i;
    }
    return m;
}

static int
do_run(const char *line)
{
    RUNP p;
    DS db, da, *d;
    unsigned char *buf, *rbuf, *wbuf, *tbuf;
    unsigned rep, oi, vi, ord, i, s, b, j, t0, us, errs, gen, hot0;
    int rc;
    unsigned fragsz;

    p.nblk = kwu(line, "BLOCKS", 0);
    p.m    = kwu(line, "M", 1000);
    p.reps = kwu(line, "REPS", 3);
    p.seed = kwu(line, "SEED", 1);
    p.frag = kwu(line, "FRAG", 1024);
    p.nb   = kwu(line, "NB", get_n(BLK));
    p.na   = kwu(line, "NA", get_n(p.frag));
    p.vmask = mask_of(kw(line, "VARS"), vname, V_COUNT, (1U << V_COUNT) - 1U);
    p.omask = mask_of(kw(line, "OPS"), oname, O_COUNT, (1U << O_COUNT) - 1U);
    if (!p.nblk || !p.nb || !p.na) { printf("I RUN: BLOCKS, NB, NA needed\n"); return 8; }
    if (p.m + 64 > p.nblk) { printf("I RUN: M too large for BLOCKS\n"); return 8; }
    fragsz = p.frag;

    if (ds_open(&db, "DISKB", BLK, p.nb, p.nblk)) return 8;
    if (ds_open(&da, "DISKA", fragsz, p.na, p.nblk)) return 8;
    buf  = (unsigned char *)malloc(BLK);
    rbuf = (unsigned char *)malloc(BLK);
    wbuf = (unsigned char *)malloc(BLK);
    tbuf = (unsigned char *)malloc(MAXK * BLK);
    if (!buf || !rbuf || !wbuf || !tbuf) return 8;
    printf("I RUN blocks=%u m=%u reps=%u seed=%u frag=%u nb=%u na=%u bpt_b=%u bpt_a=%u vmask=%X omask=%X\n",
           p.nblk, p.m, p.reps, p.seed, p.frag, p.nb, p.na, db.bpt, da.bpt, p.vmask, p.omask);

    for (rep = 0; rep < p.reps; rep++) {
        for (oi = 0; oi < O_COUNT; oi++) {
            if (!(p.omask & (1U << oi))) continue;
            for (ord = 0; ord < V_COUNT; ord++) {
                unsigned rs;

                vi = (ord + rep) % V_COUNT;          /* rotate the order per rep */
                if (!(p.vmask & (1U << vi))) continue;
                d = v_is_block(vi) ? &db : &da;
                rs = p.seed * 2654435761U + rep * 40503U + oi * 9973U + 1U;
                s = ((rep * O_COUNT + oi) * p.m) % (p.nblk - p.m);   /* seq window */
                hot0 = (rep * 211U) % (p.nblk - 64U);
                gen = 0x100U * (rep + 1U) + oi;
                errs = 0;

                if (oi == O_RTRK) {          /* whole tracks, EXCP variants only */
                    unsigned ntrk, tt, nb2;

                    if (vi != V_BX && vi != V_AX) continue;
                    ntrk = p.m / d->bpt;
                    nb2  = ntrk * d->bpt;
                    t0 = us_now();
                    for (tt = 0; tt < ntrk; tt++) {
                        b = (s / d->bpt + tt) * d->bpt;
                        if (rd_track(d, b, tbuf)) { errs++; continue; }
                        for (i = 0; i < d->bpt; i++)
                            if (check_ids(tbuf + i * BLK, b + i, fragsz)) errs++;
                    }
                    us = us_now() - t0;
                    printf("R var=%s op=%s rep=%u n=%u us=%u errs=%u\n",
                           vname[vi], oname[oi], rep + 1, nb2, us, errs);
                    continue;
                }

                t0 = us_now();
                for (i = 0; i < p.m; i++) {
                    switch (oi) {
                    case O_RSEQ:
                        b = s + i;
                        rc = rd_block(vi, d, b, buf);
                        if (rc || check_ids(buf, b, fragsz)) errs++;
                        break;
                    case O_RRND:
                        b = xs_next(&rs) % p.nblk;
                        rc = rd_block(vi, d, b, buf);
                        if (rc || check_ids(buf, b, fragsz)) errs++;
                        break;
                    case O_RHOT:
                        b = hot0 + xs_next(&rs) % 32U;
                        rc = rd_block(vi, d, b, buf);
                        if (rc || check_ids(buf, b, fragsz)) errs++;
                        break;
                    case O_WSEQ:
                        b = s + i;
                        make_block(wbuf, b, fragsz, gen);
                        if (wr_block(vi, d, b, wbuf)) errs++;
                        break;
                    case O_WRND:
                        b = xs_next(&rs) % p.nblk;
                        make_block(wbuf, b, fragsz, gen);
                        if (wr_block(vi, d, b, wbuf)) errs++;
                        break;
                    case O_FRRND:
                        b = xs_next(&rs) % p.nblk;
                        j = xs_next(&rs) % (BLK / fragsz);
                        rc = rd_frag(vi, d, b, j, buf);
                        if (rc || ((unsigned *)(buf + j * fragsz))[0]
                                  != b * (BLK / fragsz) + j) errs++;
                        break;
                    case O_FWRND:
                        b = xs_next(&rs) % p.nblk;
                        j = xs_next(&rs) % (BLK / fragsz);
                        make_block(wbuf, b, fragsz, gen);
                        if (wr_frag(vi, d, b, j, wbuf, rbuf, fragsz)) errs++;
                        break;
                    }
                }
                us = us_now() - t0;
                printf("R var=%s op=%s rep=%u n=%u us=%u errs=%u\n",
                       vname[vi], oname[oi], rep + 1, p.m, us, errs);
            }
        }
    }
    ds_close(&db);
    ds_close(&da);
    return 0;
}

/* ------------------------------------------------------------------ */

int
main(void)
{
    char line[256];
    FILE *in;
    int rc = 0, r;
    size_t l;

    if (pool_init()) { printf("I no storage\n"); return 12; }
    in = fopen("DD:SYSIN", "r");
    if (!in) { printf("I no SYSIN\n"); return 12; }
    printf("I BDAMBNCH start tod_us=%u\n", us_now());
    while (fgets(line, sizeof(line), in)) {
        l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == ' ')) line[--l] = '\0';
        if (!l || line[0] == '*') continue;
        printf("I > %s\n", line);
        r = 0;
        if (strncmp(line, "PROBE ", 6) == 0)       r = do_probe(line);
        else if (strncmp(line, "FILL ", 5) == 0)   r = do_fill(line);
        else if (strncmp(line, "VERIFY ", 7) == 0) r = do_verify(line);
        else if (strncmp(line, "RUN ", 4) == 0)    r = do_run(line);
        else { printf("I unknown statement\n"); r = 8; }
        if (r > rc) rc = r;
        fflush(stdout);
    }
    fclose(in);
    printf("I BDAMBNCH end rc=%d tod_us=%u\n", rc, us_now());
    return rc;
}
