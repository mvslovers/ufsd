/* TSTUFSCI.C - the line source of the parmlib reader, BSAM played (#339)
**
** Host-only.  src/ufsd#cfi.c is included whole; the stand-in <mvs/osio.h>
** declares the BSAM calls, and this file plays a data set: a list of blocks
** with a record format, a block size and a record length.  src/ufsd#cfg.c is
** included too, so that a read error is followed to the parser's UFSD106E.
**
** The measure for the lines is what stdio gave before: fgets() over the
** records, each without its trailing X'00' and followed by a newline.
** host fgets() on such a text is the oracle.
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ufsd.h"

#include "../../src/ufsd#cfi.c"
#include "../../src/ufsd#cfg.c"

/* ------------------------------------------------------------------ */
/* the data set                                                        */

#define NBLK    16
#define BLKMAX  4096

static struct {
    unsigned char   data[BLKMAX];
    unsigned        len;
    int             rc;             /* what oscheck() answers */
} g_blk[NBLK];

static unsigned     g_nblk;         /* blocks of the data set */
static unsigned     g_next;         /* the block the next READ takes */
static unsigned char g_recfm;
static unsigned     g_blksize;
static unsigned     g_lrecl;
static int          g_openrc;
static unsigned     g_open;         /* DCBs not closed */
static unsigned     g_reads;

static DCB          g_dcb;
static IOB          g_iob;
static void        *g_buf;
static int          g_buflen;

DCB *
osbdcb(const char *ddname, EXITLIST *exitlist)
{
    (void)ddname;
    (void)exitlist;
    memset(&g_dcb, 0, sizeof g_dcb);
    g_open++;
    return &g_dcb;
}

int
osbopen(DCB *dcb, int typej, const char *mode)
{
    (void)typej;
    (void)mode;
    if (g_openrc) return g_openrc;
    dcb->dcbrecfm = g_recfm;
    dcb->dcbblksi = (unsigned short)g_blksize;
    dcb->dcblrecl = (unsigned short)g_lrecl;
    return 0;
}

void
osbclose(DCB *dcb, const char *option, int freedcb, int type_t)
{
    (void)dcb;
    (void)option;
    (void)freedcb;
    (void)type_t;
    g_open--;
}

void
osread(DECB *decb, DCB *dcb, void *buf, int length)
{
    (void)dcb;
    g_buf    = buf;
    g_buflen = length;
    decb->deciobpt = &g_iob;
}

int
oscheck(DECB *decb)
{
    unsigned    n, len, residual;
    int         undefined;

    (void)decb;
    g_reads++;
    if (g_next >= g_nblk) return OSIO_EOD;
    n = g_next++;
    if (g_blk[n].rc) return g_blk[n].rc;
    /* BSAM stores at most what was asked for.  A longer F or V block is an
    ** error; a longer U block is cut and CHECK says nothing. */
    len = g_blk[n].len;
    undefined = (g_recfm & 0xC0) == 0xC0 || (g_recfm & 0xC0) == 0;
    if (len > (unsigned)g_buflen) {
        if (!undefined) return OSIO_IOERR;
        len = (unsigned)g_buflen;
    }
    memcpy(g_buf, g_blk[n].data, len);
    residual = (unsigned)g_buflen - len;
    g_iob.iobcsw[5] = (char)(residual >> 8);
    g_iob.iobcsw[6] = (char)residual;
    return 0;
}

/* ------------------------------------------------------------------ */

#define NMSG 16
static char     g_msg[NMSG][96];
static unsigned g_nmsg;

void
wtof(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    if (g_nmsg < NMSG) vsnprintf(g_msg[g_nmsg++], sizeof g_msg[0], fmt, ap);
    va_end(ap);
}

static unsigned
messages(const char *id)
{
    unsigned i, n = 0;

    for (i = 0; i < g_nmsg; i++)
        if (strncmp(g_msg[i], id, strlen(id)) == 0) n++;
    return n;
}

/* ------------------------------------------------------------------ */
/* building data sets                                                  */

static void
dataset(unsigned char recfm, unsigned blksize, unsigned lrecl)
{
    memset(g_blk, 0, sizeof g_blk);
    g_nblk    = 0;
    g_next    = 0;
    g_reads   = 0;
    g_recfm   = recfm;
    g_blksize = blksize;
    g_lrecl   = lrecl;
    g_openrc  = 0;
}

static void
block(const void *data, unsigned len)
{
    memcpy(g_blk[g_nblk].data, data, len);
    g_blk[g_nblk++].len = len;
}

static void
error_block(int rc)
{
    g_blk[g_nblk++].rc = rc;
}

/* An F block: each text padded with blanks to lrecl. */
static void
fblock(const char *const *rec, unsigned n)
{
    unsigned    i;
    unsigned char *p = g_blk[g_nblk].data;

    for (i = 0; i < n; i++, p += g_lrecl) {
        memset(p, ' ', g_lrecl);
        memcpy(p, rec[i], strlen(rec[i]));
    }
    g_blk[g_nblk++].len = n * g_lrecl;
}

/* A V block: block and record descriptor words. */
static void
vblock(const char *const *rec, unsigned n)
{
    unsigned    i, len, at = 4;
    unsigned char *b = g_blk[g_nblk].data;

    for (i = 0; i < n; i++) {
        len = (unsigned)strlen(rec[i]) + 4U;
        b[at]     = (unsigned char)(len >> 8);
        b[at + 1] = (unsigned char)len;
        memcpy(b + at + 4, rec[i], len - 4U);
        at += len;
    }
    b[0] = (unsigned char)(at >> 8);
    b[1] = (unsigned char)at;
    g_blk[g_nblk++].len = at;
}

/* ------------------------------------------------------------------ */
/* reading it                                                          */

#define OUTMAX  16384
static char     g_out[OUTMAX];      /* every line, each ended by '|' */

/* Read the data set to the end with a line buffer of size; returns what the
** last gets() answered, or -2 when the open failed. */
static int
read_all(unsigned size)
{
    UFSD_CFI   *c;
    char        line[512];
    unsigned    n = 0;
    int         rc, again;

    g_out[0] = '\0';
    c = ufsd_cfi_open("UFSDPRM");
    if (!c) return -2;
    while ((rc = ufsd_cfi_gets(c, line, size)) > 0)
        n += (unsigned)snprintf(g_out + n, sizeof g_out - n, "%s|", line);
    again = ufsd_cfi_gets(c, line, size);
    CHECK_EQ(again, rc, "after the end the same answer again");
    ufsd_cfi_close(c);
    CHECK_EQ(g_open, 0U, "the DCB is closed");
    return rc;
}

/* What fgets() makes of the same text: the oracle. */
static void
stdio_lines(const char *text, unsigned len, unsigned size, char *out)
{
    FILE       *fp = fmemopen((void *)text, len, "r");
    char        line[512];
    unsigned    n = 0;

    out[0] = '\0';
    while (fp && fgets(line, (int)size, fp))
        n += (unsigned)snprintf(out + n, OUTMAX - n, "%s|", line);
    if (fp) fclose(fp);
}

static void
test_fixed(void)
{
    static const char *const a[] = { "ROOT DSN(A.B)", "MOUNT DSN(C.D) PATH(/c)" };
    static const char *const b[] = { "# last" };

    printf("=== F and FB, a short last block\n");
    dataset(DCBRECF, 160, 80);
    fblock(a, 2);
    fblock(b, 1);                       /* one record in a block of two */
    CHECK_EQ(read_all(512), 0, "end of data");
    CHECK_EQ(g_reads, 3U, "two blocks and the end");
    CHECK(strlen(g_out) == 3U * 82U, "three records of 80 and a newline");
    CHECK(strncmp(g_out, "ROOT DSN(A.B)   ", 16) == 0, "the first");
    CHECK(strstr(g_out, "|MOUNT DSN(C.D) PATH(/c) ") != NULL, "the second");
    CHECK(strstr(g_out, "|# last ") != NULL, "the third");

    printf("=== unblocked F\n");
    dataset(DCBRECF, 80, 80);
    fblock(a, 1);
    fblock(b, 1);
    CHECK_EQ(read_all(512), 0, "end of data");
    CHECK(strlen(g_out) == 2U * 82U, "two records");

    printf("=== an FB block that is not a number of records\n");
    dataset(DCBRECF, 160, 80);
    block("ROOT DSN(A.B)", 13);
    CHECK_EQ(read_all(512), -1, "a read error");
    CHECK(g_out[0] == '\0', "nothing of it is given out");
}

static void
test_variable(void)
{
    static const char *const a[] = { "ROOT DSN(A.B)", "MOUNT DSN(C.D) PATH(/c)", "" };
    static const char *const b[] = { "# last" };

    printf("=== V and VB, several records in a block\n");
    dataset(DCBRECV, 255, 251);
    vblock(a, 3);
    vblock(b, 1);
    CHECK_EQ(read_all(512), 0, "end of data");
    CHECK(strcmp(g_out,
                 "ROOT DSN(A.B)\n|MOUNT DSN(C.D) PATH(/c)\n|\n|# last\n|") == 0,
          "the records, the empty one an empty line");
}

/* A damaged V block: the block built by vblock(), one byte changed. */
static void
damaged(const char *what, unsigned at, unsigned char value)
{
    static const char *const a[] = { "ROOT DSN(A.B)" };

    dataset(DCBRECV, 255, 251);
    vblock(a, 1);
    g_blk[0].data[at] = value;
    CHECK_EQ(read_all(512), -1, what);
    CHECK(g_out[0] == '\0', what);
}

static void
test_damaged(void)
{
    printf("=== a V block whose words lie\n");
    damaged("BDW longer than the block", 1, 200);
    damaged("BDW without data", 1, 4);
    damaged("BDW shorter than its record", 1, 12);
    damaged("BDW with bytes 2-3", 3, 1);
    damaged("RDW longer than the block", 5, 100);
    damaged("RDW below 4", 5, 3);
    damaged("RDW of a spanned segment", 6, 1);
    damaged("RDW with byte 3", 7, 1);

    printf("=== a record above LRECL\n");
    {
        static const char *const a[] = { "ROOT DSN(A.B)" };

        dataset(DCBRECV, 255, 10);
        vblock(a, 1);
        CHECK_EQ(read_all(512), -1, "a read error");
    }
}

static void
test_undefined(void)
{
    printf("=== U, and a DCB that names no record format\n");
    dataset(DCBRECF | DCBRECV, 4096, 0);
    block("ROOT DSN(A.B)", 13);
    block("MOUNT", 5);
    CHECK_EQ(read_all(512), 0, "end of data");
    CHECK(strcmp(g_out, "ROOT DSN(A.B)\n|MOUNT\n|") == 0, "one record a block");

    dataset(0, 4096, 0);
    block("ROOT DSN(A.B)", 13);
    CHECK_EQ(read_all(512), 0, "no RECFM: end of data");
    CHECK(strcmp(g_out, "ROOT DSN(A.B)\n|") == 0, "read as U");

    printf("=== trailing X'00' is not part of a record\n");
    dataset(DCBRECF | DCBRECV, 80, 0);
    block("AB\0C\0\0\0", 7);
    CHECK_EQ(read_all(512), 0, "end of data");
    CHECK(strcmp(g_out, "AB|") == 0,
          "the X'00' inside stays in the record, the text ends there");
}

/* U: a block longer than the block size (a concatenation, the smaller block
** size first) is cut by BSAM without an error.  The reader has to see it. */
static void
test_undefined_long(void)
{
    static const unsigned char recfm[] = { DCBRECF | DCBRECV, 0 };
    static const unsigned lens[] = { 81, 82, 200 };
    static char     rec[200];
    unsigned        i, k;

    printf("=== U: a block of the block size, and longer ones\n");
    memset(rec, 'A', sizeof rec);
    for (i = 0; i < sizeof recfm; i++) {
        dataset(recfm[i], 80, 0);
        block(rec, 80);
        CHECK_EQ(read_all(512), 0, "a block of the block size is read");
        CHECK_EQ(strlen(g_out), 82U, "all of it");

        for (k = 0; k < sizeof lens / sizeof lens[0]; k++) {
            dataset(recfm[i], 80, 0);
            block("ROOT DSN(A.B)", 13);
            block(rec, lens[k]);
            block("MOUNT", 5);
            CHECK_EQ(read_all(512), -1, "a longer block is a read error");
            CHECK(strcmp(g_out, "ROOT DSN(A.B)\n|") == 0,
                  "nothing of it is given out");
        }
    }
}

static void
test_empty(void)
{
    printf("=== an empty data set, and DD DUMMY without a block size\n");
    dataset(DCBRECF, 80, 80);
    CHECK_EQ(read_all(512), 0, "end of data at once");
    CHECK(g_out[0] == '\0', "no line");

    dataset(0, 0, 0);
    CHECK_EQ(read_all(512), 0, "end of data");
    CHECK_EQ(g_buflen, 81, "there is a buffer, one byte more for U");
}

static void
test_errors(void)
{
    static const char *const a[] = { "ROOT DSN(A.B)" };

    printf("=== I/O errors\n");
    dataset(DCBRECF, 80, 80);
    fblock(a, 1);
    error_block(OSIO_IOERR);
    fblock(a, 1);
    CHECK_EQ(read_all(512), -1, "a read error");
    CHECK_EQ(g_reads, 2U, "nothing is read after it");
    CHECK(strlen(g_out) == 82U, "the lines before it were given");

    dataset(DCBRECF, 80, 80);
    error_block(0x001);                 /* CHECK ended by an abend */
    CHECK_EQ(read_all(512), -1, "an abend code is an error too");

    dataset(DCBRECF, 80, 80);
    block("", 0);
    CHECK_EQ(read_all(512), -1, "a block of no length");

    printf("=== the block size grows under the reader\n");
    {
        UFSD_CFI *c;
        char      line[512];

        dataset(DCBRECF, 80, 80);
        fblock(a, 1);
        c = ufsd_cfi_open("UFSDPRM");
        CHECK(c != NULL, "open");
        if (c) {
            g_dcb.dcbblksi = 160;
            CHECK_EQ(ufsd_cfi_gets(c, line, sizeof line), -1, "not read into");
            CHECK_EQ(g_reads, 0U, "no READ was issued");
            ufsd_cfi_close(c);
        }
    }

    printf("=== OPEN fails\n");
    dataset(DCBRECF, 80, 80);
    g_openrc = 8;
    CHECK_EQ(read_all(512), -2, "no line source");
    CHECK_EQ(g_open, 0U, "and no DCB left");
}

/* Records of many lengths, read as fgets() read them. */
static void
test_long(void)
{
    static const unsigned lens[] = { 0, 1, 9, 510, 511, 512, 600, 1021, 1022,
                                     1023, 2000 };
    static char     text[OUTMAX], want[OUTMAX];
    static char     rec[BLKMAX];
    unsigned        i, k, len, tlen;

    printf("=== a record longer than the parser's line, as fgets() gave it\n");
    for (i = 0; i < sizeof lens / sizeof lens[0]; i++) {
        len = lens[i];
        dataset(DCBRECF | DCBRECV, BLKMAX, 0);
        for (k = 0; k < len; k++) rec[k] = (char)('A' + k % 26);
        /* a U block cannot be empty; a V record can, tested above */
        if (len == 0) continue;
        block(rec, len);
        memcpy(rec, "NEXT", 4);
        block(rec, 4);
        for (k = 0; k < len; k++) text[k] = (char)('A' + k % 26);
        tlen = len;
        memcpy(text + tlen, "\nNEXT\n", 6);
        stdio_lines(text, tlen + 6U, 512, want);
        CHECK_EQ(read_all(512), 0, "end of data");
        CHECK(strcmp(g_out, want) == 0, "the same pieces as fgets()");
    }

    printf("=== a newline inside a record\n");
    dataset(DCBRECF | DCBRECV, BLKMAX, 0);
    block("A\nB\n", 4);
    CHECK_EQ(read_all(512), 0, "end of data");
    stdio_lines("A\nB\n\n", 5, 512, want);
    CHECK(strcmp(g_out, want) == 0, "the same pieces as fgets()");

    printf("=== a small line buffer\n");
    dataset(DCBRECF | DCBRECV, BLKMAX, 0);
    block("ABCDEFGH", 8);
    CHECK_EQ(read_all(5), 0, "end of data");
    stdio_lines("ABCDEFGH\n", 9, 5, want);
    CHECK(strcmp(g_out, want) == 0, "the same pieces as fgets()");
}

/* A comment whose end is beyond column 511 ends there, as before: the
** statement after it is read. */
static void
test_parser(void)
{
    UFSD_CONFIG cfg;
    static char rec[700];

    printf("=== the parser: a long comment line\n");
    memset(rec, ' ', sizeof rec);
    memcpy(rec, "/*", 2);
    memcpy(rec + 600, "*/", 2);
    dataset(DCBRECF | DCBRECV, BLKMAX, 0);
    block(rec, sizeof rec);
    block("ROOT DSN(TEST.ROOT)", 19);
    g_nmsg = 0;
    CHECK_EQ(ufsd_cfg_read(&cfg), 0, "the ROOT after it is read");
    CHECK(strcmp(cfg.root_dsname, "TEST.ROOT") == 0, "it is there");
    ufsd_cfg_free(&cfg);

    printf("=== the parser: a read error\n");
    dataset(DCBRECF | DCBRECV, BLKMAX, 0);
    block("ROOT DSN(TEST.ROOT)", 19);
    block("MOUNT DSN(TEST.C) PATH(/c)", 26);
    error_block(OSIO_IOERR);
    g_nmsg = 0;
    CHECK_EQ(ufsd_cfg_read(&cfg), 8, "the start is refused");
    CHECK_EQ(messages("UFSD106E"), 1U, "with UFSD106E");
    CHECK(cfg.mounts == NULL && cfg.nmounts == 0, "nothing is kept");
    CHECK_EQ(g_open, 0U, "the DCB is closed");

    printf("=== the parser: a U block longer than the block size\n");
    dataset(DCBRECF | DCBRECV, 80, 0);
    block("ROOT DSN(TEST.ROOT)", 19);
    memset(rec, ' ', sizeof rec);
    memcpy(rec, "MOUNT DSN(TEST.C) PATH(/c)", 26);
    memcpy(rec + 70, "MODE(RW) OWNER(X)", 17);
    block(rec, 87);
    g_nmsg = 0;
    CHECK_EQ(ufsd_cfg_read(&cfg), 8, "the start is refused");
    CHECK_EQ(messages("UFSD106E"), 1U, "with UFSD106E");
    CHECK(cfg.mounts == NULL && cfg.nmounts == 0,
          "no MOUNT without its OWNER");

    printf("=== the parser: OPEN fails\n");
    dataset(DCBRECF, 80, 80);
    g_openrc = 8;
    g_nmsg = 0;
    CHECK_EQ(ufsd_cfg_read(&cfg), 8, "the start is refused");
    CHECK_EQ(messages("UFSD100W"), 1U, "with UFSD100W");
}

int
main(void)
{
    test_fixed();
    test_variable();
    test_damaged();
    test_undefined();
    test_undefined_long();
    test_empty();
    test_errors();
    test_long();
    test_parser();
    return mbt_test_summary("TSTUFSCI");
}
