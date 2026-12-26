/* UFSD#CFI.C - the line source of the parmlib reader: a DD read with BSAM
**
** ufsd_cfg_read() (ufsd#cfg.c) parses DD:UFSDPRM line by line.  The lines
** come from here and not from stdio, which would be about 42 KB of the load
** module for one reader (ufsd#339).
**
** A line is what fgets() gave for a text stream over the same data set: the
** record without its trailing X'00', followed by '\n', handed out in pieces
** of at most size-1 characters.  A record that is longer than the parser's
** line is therefore NOT cut, its rest is the next line.  Cutting it would
** change what a parmlib means: a comment whose end is past column 511 would
** never end, and every statement after it would be skipped without a word.
**
** Record formats: F/FB, V/VB and U; a DCB that names no record format is
** read as U.  Spanned records (VS, VBS) are not read.  A data set read in
** part is not a parmlib: an I/O error, a block or record descriptor that
** does not describe what was read, and a U block longer than the block size
** all end in -1.
**
** ufsd_cfi_open    open the DD
** ufsd_cfi_gets    the next line
** ufsd_cfi_close   close it
**
** No writable static: UFSD is AC(1) (CLAUDE.md, constraint 7).
*/

#include "ufsd.h"
#include <stdlib.h>
#include <mvs/osio.h>

/* The length of a DD that has no block size at all, DD DUMMY: the first
** READ meets end of data, so the number only has to be a buffer. */
#define CFI_NOBLKSI     80U

struct ufsd_cfi {
    DCB                 *dcb;
    DECB                 decb;
    unsigned char       *buf;       /* one block, and one byte more for U */
    unsigned             size;      /* its size, the block size at open */
    const unsigned char *next;      /* what of the block is not taken yet */
    unsigned             left;
    const unsigned char *rec;       /* what of the record is not given yet */
    unsigned             reclen;
    int                  eol;       /* the record still owes its '\n' */
    int                  end;       /* 0 reading, else what gets() answered */
    int                  atend;     /* end of data or error reached */
};

static unsigned
be16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

/* ============================================================
** read_block
**
** The next block into buf and its record area into next/left.
** Returns 1, 0 at end of data, -1 on an error.
** ============================================================ */
static int
read_block(UFSD_CFI *c)
{
    const IOB   *iob;
    unsigned     recfm;
    unsigned     ask;
    unsigned     residual;
    unsigned     len;
    unsigned     bdw;
    int          rc;

    /* For F and V records BSAM reads DCBBLKSI bytes whatever the length
    ** says: a block size that grew (a concatenation) has no room here. */
    if ((unsigned)c->dcb->dcbblksi > c->size) return -1;

    /* A U block is read with the length asked for here.  A longer one is cut
    ** and CHECK says nothing: the residual count is 0.  So ask for one byte
    ** more than the block size; a block that uses it does not fit. */
    recfm = c->dcb->dcbrecfm & (DCBRECU);
    ask = c->size;
    if (recfm != DCBRECF && recfm != DCBRECV) ask++;

    osread(&c->decb, c->dcb, c->buf, (int)ask);
    rc = oscheck(&c->decb);
    if (rc == OSIO_EOD) return 0;
    if (rc != 0) return -1;

    /* what was read is what was asked for less the residual count */
    iob      = (const IOB *)c->decb.deciobpt;
    residual = be16((const unsigned char *)iob->iobcsw + 5);
    if (residual >= ask) return -1;
    len = ask - residual;
    if (len > c->size) return -1;

    c->next = c->buf;
    c->left = len;

    if (recfm == DCBRECV) {
        /* block descriptor word: length of the block, two zero bytes */
        if (len < 4U) return -1;
        bdw = be16(c->buf);
        if (bdw <= 4U || bdw > len || c->buf[2] != 0 || c->buf[3] != 0)
            return -1;
        c->next = c->buf + 4;
        c->left = bdw - 4U;
    }
    return 1;
}

/* ============================================================
** next_record
**
** The next record into rec/reclen.  Returns 1, 0 at end of data, -1 on
** an error.
** ============================================================ */
static int
next_record(UFSD_CFI *c)
{
    unsigned    recfm;
    unsigned    lrecl;
    unsigned    len;
    int         rc;

    if (c->left == 0) {
        rc = read_block(c);
        if (rc <= 0) return rc;
    }

    recfm = c->dcb->dcbrecfm & (DCBRECU);
    lrecl = (unsigned)c->dcb->dcblrecl;

    if (recfm == DCBRECV) {
        /* record descriptor word: length with itself, two zero bytes
        ** (anything else is a segment of a spanned record) */
        if (c->left < 4U) return -1;
        len = be16(c->next);
        if (len < 4U || len > c->left || c->next[2] != 0 || c->next[3] != 0)
            return -1;
        if (lrecl != 0U && len > lrecl) return -1;
        c->rec    = c->next + 4;
        c->reclen = len - 4U;
    } else {
        /* F: the block is cut into records; U: the block is one */
        len = c->left;
        if (recfm == DCBRECF && lrecl != 0U) {
            if (len < lrecl) return -1;
            len = lrecl;
        }
        c->rec    = c->next;
        c->reclen = len;
    }
    c->next += len;
    c->left -= len;

    while (c->reclen > 0U && c->rec[c->reclen - 1U] == 0) c->reclen--;
    c->eol = 1;
    return 1;
}

/* ============================================================
** ufsd_cfi_open
**
** Returns NULL when the DD cannot be opened.
** ============================================================ */
UFSD_CFI *
ufsd_cfi_open(const char *ddname)
{
    UFSD_CFI   *c;

    c = (UFSD_CFI *)calloc(1U, sizeof *c);
    if (!c) return NULL;

    c->dcb = osbdcb(ddname, NULL);
    if (!c->dcb || osbopen(c->dcb, 0, "read") != 0) {
        ufsd_cfi_close(c);
        return NULL;
    }

    c->size = c->dcb->dcbblksi ? (unsigned)c->dcb->dcbblksi : CFI_NOBLKSI;
    c->buf  = (unsigned char *)malloc(c->size + 1U);
    if (!c->buf) {
        ufsd_cfi_close(c);
        return NULL;
    }
    return c;
}

/* ============================================================
** ufsd_cfi_gets
**
** The next line into line (size >= 2), NUL-terminated, at most size-1
** characters, the '\n' included.  Returns 1, 0 at end of data, -1 on a
** read error; after 0 or -1 every further call answers the same.
** ============================================================ */
int
ufsd_cfi_gets(UFSD_CFI *c, char *line, unsigned size)
{
    unsigned    n = 0;
    int         rc;
    char        ch;

    if (c->atend) return c->end;

    if (!c->eol) {
        rc = next_record(c);
        if (rc <= 0) {
            c->atend = 1;
            c->end   = rc;
            return rc;
        }
    }

    size--;
    while (n < size && c->reclen > 0U) {
        ch = (char)*c->rec++;
        c->reclen--;
        line[n++] = ch;
        if (ch == '\n') break;          /* a newline inside a record */
    }
    if (n < size && (n == 0U || line[n - 1U] != '\n')) {
        line[n++] = '\n';
        c->eol = 0;
    }
    line[n] = '\0';
    return 1;
}

void
ufsd_cfi_close(UFSD_CFI *c)
{
    if (!c) return;
    if (c->dcb) osbclose(c->dcb, NULL, 1, 0);
    free(c->buf);
    free(c);
}
