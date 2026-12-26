/* UFSFSCK.C - UFSD consistency check and repair of a format 2 disk
**
** Batch utility, the format 2 counterpart of MODIFY REBUILD (plan-2.0, step B,
** #238).  A format 2 disk is a 4.4BSD UFS1 file system; written without soft
** updates, it needs a check after a crash, and until now the only one was
** fsck_ffs on a host.  This program does it on MVS, in a job step of its own,
** with the data set allocated DISP=OLD: it is never run against a disk UFSD
** has mounted.
**
**   //CHECK    EXEC PGM=UFSFSCK
**   //STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
**   //DISKFILE DD  DISP=OLD,DSN=your.ufs.dataset
**   //SYSPRINT DD  SYSOUT=*
**   //SYSTERM  DD  SYSOUT=*
**   //SYSIN    DD  *
**      REPAIR
**
** What it checks and repairs, and why it is not a command of the server, is
** in src/ufsfsckf.c and include/ufsfsck.h.  This file is the job step: the
** control statements, the BDAM end of the disk, the report.
**
** Interface is SYSIN only; PARM= is not supported (as UFSFMT).  Return codes:
**
**    0  the disk is consistent
**    4  inconsistencies were found and all of them repaired
**    8  inconsistencies remain: CHECK found some, or some are not for the
**       program to repair (the report says which)
**   12  nothing could be checked: bad statement, no format 2 file system,
**       a record that cannot be read
**
** Message numbers (UFSFSC...; 100 and up are the checker's, in ufsfsckf.c)
**   010I banner                     020E block size not 4096 or 8192
**   011E unknown keyword            021E cannot allocate the BDAM DCB
**   012E duplicate keyword          022E cannot open the DD for update
**   013E missing value              023E CHECK and REPAIR together
**   014  not used                  024E WORK value invalid
**   015E statement errors           025E DDNAME invalid
**   016I effective parameters       090I storage and I/O
**   017E SYSIN read error           099I ending with RC
**   009W PARM= ignored
**
** 014W ("no SYSIN, CHECK applies") was dropped: a job without a SYSIN DD gets
** end of file from stdin, and the help text says SYSIN may be omitted.
*/

#include "ufsfsck.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <mvs/osio.h>
#include <ibm/mvs/dcbd.h>
#include <ibm/mvs/iefjfcbn.h>
#include <mvs/dd.h>

#include <buildstamp.h>

#define UFSFSCK_CARD_COLS   72

static const char *help_text[] = {
"UFSFSCK -- UFSD consistency check and repair of a format 2 disk",
" ",
"Checks a BDAM data set that holds a format 2 (4.4BSD UFS1) file system, and",
"repairs what the inodes decide.  Run it after a crash or a stop that was",
"not clean, with the data set allocated DISP=OLD (never while UFSD has the",
"disk mounted).  It is the counterpart of MODIFY REBUILD, which is for",
"format 1.",
" ",
"Control statements are read from SYSIN.  PARM= is not supported.",
"Each keyword may appear at most once.  Comments are delimited by slash-star",
"and star-slash.  Columns 73-80 are ignored.",
" ",
"Keyword  Value               Default   Meaning",
"CHECK    --                  (default) Report what is wrong, change nothing",
"REPAIR   --                  off       Repair the bitmaps and counts of the",
"                                       groups, the summary and the totals,",
"                                       link counts and block counts, put",
"                                       lost files into /lost+found, free",
"                                       unlinked inodes; mark the file system",
"                                       clean when nothing is left",
"WORK     4-1024 (KB)         16        Work area: the used map of some groups",
"                                       or the reference counts of some inodes",
"                                       at a time.  A larger area means fewer",
"                                       passes over the disk, never more",
"                                       findings",
"DDNAME   DD name             DISKFILE  DD of the data set",
"QUIET    --                  off       No informational messages",
"VERBOSE  --                  off       A message for each pass",
"HELP     --                  --        Print this text",
" ",
"What it does not repair, and reports (return code 8): a fragment claimed by",
"two files, a block pointer outside the disk, a file type that does not",
"exist, a directory entry that names a free inode, a directory nobody names.",
"A disk with cluster maps, with shifted cylinder groups, with other",
"rotational tables than UFSD writes, or with superblock values that do",
"not agree with each other, is checked and not repaired.",
" ",
"DD statements",
"SYSIN     Control statements (may be omitted or DUMMY)",
"DISKFILE  The data set, DISP=OLD (name overridable via DDNAME)",
"SYSPRINT  Report",
"SYSTERM   Errors",
" ",
"Example",
"//CHECK    EXEC PGM=UFSFSCK",
"//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB",
"//DISKFILE DD  DISP=OLD,DSN=IBMUSER.UFSHOME",
"//SYSPRINT DD  SYSOUT=*",
"//SYSTERM  DD  SYSOUT=*",
"//SYSIN    DD  *",
"   REPAIR",
NULL
};

/* ============================================================
** Parameters
** ============================================================ */
typedef struct fsck_parms FSCK_PARMS;
struct fsck_parms {
    char     ddname[9];
    unsigned workkb;
    int      repair;
    int      check;
    int      quiet;
    int      verbose;
    int      help;
};

#define KW_NONE     0x00U
#define KW_CHECK    0x01U
#define KW_REPAIR   0x02U
#define KW_WORK     0x04U
#define KW_DDNAME   0x08U
#define KW_QUIET    0x10U
#define KW_VERBOSE  0x20U
#define KW_HELP     0x40U
#define KW_FLAGS    (KW_CHECK | KW_REPAIR | KW_QUIET | KW_VERBOSE | KW_HELP)

/* ============================================================
** The report: one line from the checker is a line of SYSPRINT; an error
** also goes to SYSTERM.  QUIET drops the informational lines.
** ============================================================ */
typedef struct sink SINK;
struct sink {
    int quiet;
};

static void
say(void *arg, const char *line)
{
    const SINK *s = (const SINK *)arg;
    char        sev = strlen(line) > 9U ? line[9] : 'I';

    if (sev == 'E') {
        fprintf(stderr, "%s\n", line);
        fprintf(stdout, "%s\n", line);
    } else if (sev != 'I' || !s->quiet) {
        fprintf(stdout, "%s\n", line);
    }
}

static void
err(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

/* ============================================================
** SYSIN
** ============================================================ */
static void
strip_comments(char *line, int *in_comment)
{
    char *src = line;
    char *dst = line;

    while (*src) {
        if (*in_comment) {
            if (src[0] == '*' && src[1] == '/') {
                *in_comment = 0;
                src += 2;
            } else {
                src++;
            }
        } else if (src[0] == '/' && src[1] == '*') {
            *in_comment = 1;
            src += 2;
            *dst++ = ' ';
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static unsigned
kw_lookup(const char *tok)
{
    if (strcmp(tok, "CHECK")   == 0) return KW_CHECK;
    if (strcmp(tok, "REPAIR")  == 0) return KW_REPAIR;
    if (strcmp(tok, "WORK")    == 0) return KW_WORK;
    if (strcmp(tok, "DDNAME")  == 0) return KW_DDNAME;
    if (strcmp(tok, "QUIET")   == 0) return KW_QUIET;
    if (strcmp(tok, "VERBOSE") == 0) return KW_VERBOSE;
    if (strcmp(tok, "HELP")    == 0) return KW_HELP;
    return KW_NONE;
}

static int
valid_name(const char *tok, char *out)
{
    int len = (int)strlen(tok);
    int i;

    if (len < 1 || len > 8 || isdigit((unsigned char)tok[0])) return 0;
    for (i = 0; i < len; i++) {
        if (!isalnum((unsigned char)tok[i]) && !strchr("@#$", tok[i]))
            return 0;
        out[i] = (char)toupper((unsigned char)tok[i]);
    }
    out[len] = '\0';
    return 1;
}

/* digits only, UFSFSCK_WORK_MIN to _MAX in kilobytes (4 to 1024): the work area */
static int
valid_kb(const char *tok, unsigned *out)
{
    unsigned v = 0U;
    int      i;

    if (!tok[0]) return 0;
    for (i = 0; tok[i]; i++) {
        if (!isdigit((unsigned char)tok[i])) return 0;
        v = v * 10U + (unsigned)(tok[i] - '0');
        if (v > UFSFSCK_WORK_MAX / 1024U) return 0;
    }
    *out = v;
    return v >= UFSFSCK_WORK_MIN / 1024U;
}

static int
apply_value(FSCK_PARMS *p, unsigned kw, const char *tok)
{
    if (kw == KW_WORK) {
        if (!valid_kb(tok, &p->workkb)) {
            err("UFSFSC024E WORK VALUE \"%s\" MUST BE %u TO %u (KILOBYTES)\n",
                tok, UFSFSCK_WORK_MIN / 1024U, UFSFSCK_WORK_MAX / 1024U);
            return 8;
        }
    } else if (kw == KW_DDNAME) {
        if (!valid_name(tok, p->ddname)) {
            err("UFSFSC025E DDNAME \"%s\" IS NOT A DD NAME\n", tok);
            return 8;
        }
    }
    return 0;
}

static int
parse_sysin(FSCK_PARMS *p)
{
    char     line[256];
    char    *tok;
    unsigned seen = 0U, pending = KW_NONE, kw;
    int      discard = 0, in_comment = 0, rc = 0;

    /* No SYSIN DD: libc370 gives stdin a NULLFILE, so the loop below reads
    ** end of file and the defaults (CHECK) apply; there is nothing to warn of. */
    if (!stdin) return 0;
    while (fgets(line, (int)sizeof(line), stdin)) {
        char *nl = strchr(line, '\n');

        if (nl) *nl = '\0';
        if (strlen(line) > UFSFSCK_CARD_COLS) line[UFSFSCK_CARD_COLS] = '\0';
        strip_comments(line, &in_comment);

        for (tok = strtok(line, " \t"); tok; tok = strtok(NULL, " \t")) {
            if (pending != KW_NONE) {
                if (apply_value(p, pending, tok)) rc = 8;
                pending = KW_NONE;
                continue;
            }
            if (discard) {
                discard = 0;
                continue;
            }
            {
                char     up[32];
                unsigned i, len = (unsigned)strlen(tok);

                if (len >= sizeof(up)) len = sizeof(up) - 1U;
                for (i = 0; i < len; i++)
                    up[i] = (char)toupper((unsigned char)tok[i]);
                up[len] = '\0';
                kw = kw_lookup(up);
            }
            if (kw == KW_NONE) {
                err("UFSFSC011E UNKNOWN KEYWORD \"%s\"\n", tok);
                rc = 8;
                continue;
            }
            if (seen & kw) {
                err("UFSFSC012E KEYWORD \"%s\" SPECIFIED MORE THAN ONCE\n", tok);
                rc = 8;
                if (!(kw & KW_FLAGS)) discard = 1;
                continue;
            }
            seen |= kw;
            switch (kw) {
            case KW_CHECK:   p->check   = 1; break;
            case KW_REPAIR:  p->repair  = 1; break;
            case KW_QUIET:   p->quiet   = 1; break;
            case KW_VERBOSE: p->verbose = 1; break;
            case KW_HELP:    p->help    = 1; break;
            default:         pending    = kw; break;
            }
        }
    }
    if (ferror(stdin)) {
        err("UFSFSC017E SYSIN READ ERROR -- CONTROL STATEMENTS ARE INCOMPLETE\n");
        return 8;
    }
    if (pending != KW_NONE) {
        err("UFSFSC013E KEYWORD AT END OF SYSIN HAS NO VALUE\n");
        rc = 8;
    }
    if (p->check && p->repair) {
        err("UFSFSC023E CHECK AND REPAIR ARE EXCLUSIVE\n");
        rc = 8;
    }
    return rc;
}

/* ============================================================
** The BDAM end of the disk: one record, one block (as UFSFMT)
** ============================================================ */
typedef struct bdam BDAM;
struct bdam {
    DCB      *dcb;
    unsigned  blksize;
};

static DCB *
disk_open(const char *ddname)
{
    DCB *dcb = osddcb(ddname);

    if (!dcb) {
        err("UFSFSC021E CANNOT ALLOCATE BDAM DCB FOR DD %s\n", ddname);
        return NULL;
    }
    {
        void *synad;
        __asm__("B\tUFSCSYE\n\t"
            "DS\t0H\n"
            "UFSCSYD\tDS\t0H\n\t"
            "BR\t14\n"
            "UFSCSYE\tDS\t0H\n\t"
            "LA\t%0,UFSCSYD" : "=r"(synad));
        dcb->dcbsynad = synad;
    }
    if (osdopen(dcb, 0)) {
        err("UFSFSC022E CANNOT OPEN DD %s FOR UPDATE\n", ddname);
        free(dcb);
        return NULL;
    }
    return dcb;
}

static int
rec_read(void *arg, unsigned rec, void *buf)
{
    const BDAM *d = (const BDAM *)arg;
    DECB        decb;

    memset(&decb, 0, sizeof(decb));
    osdread(&decb, d->dcb, (char *)buf, (int)d->blksize, rec);
    return oscheck(&decb) ? 8 : 0;
}

static int
rec_write(void *arg, unsigned rec, void *buf)
{
    const BDAM *d = (const BDAM *)arg;
    DECB        decb;

    memset(&decb, 0, sizeof(decb));
    osdwrite(&decb, d->dcb, (char *)buf, (int)d->blksize, rec);
    return oscheck(&decb) ? 8 : 0;
}

/* ============================================================
** main
** ============================================================ */
int
main(int argc, char **argv)
{
    FSCK_PARMS   p;
    UFSFSCK_RES  res;
    UFSFSCK_IO   io;
    SINK         sink;
    BDAM         d;
    DCB         *dcb;
    unsigned     flags;
    int          rc, i;

    (void)argv;
    memset(&p, 0, sizeof(p));
    strcpy(p.ddname, "DISKFILE");

    if (argc > 1)
        err("UFSFSC009W PARM= IS NOT SUPPORTED -- "
            "CONTROL STATEMENTS ARE READ FROM SYSIN\n");

    rc = parse_sysin(&p);
    sink.quiet = p.quiet;
    if (!p.quiet)
        printf("UFSFSC010I UFSFSCK %s -- UFSD format 2 check and repair\n",
               MBT_VERSION);
    if (p.help) {
        for (i = 0; help_text[i]; i++)
            printf("%s\n", help_text[i]);
        return 4;
    }
    if (rc) {
        err("UFSFSC015E STATEMENT ERRORS -- DISK NOT CHECKED\n");
        return UFSFSCK_RC_FATAL;
    }
    if (p.verbose)
        printf("UFSFSC016I %s DDNAME=%s WORK=%uK\n",
               p.repair ? "REPAIR" : "CHECK", p.ddname,
               p.workkb ? p.workkb : UFSFSCK_WORK_DEF / 1024U);

    dcb = disk_open(p.ddname);
    if (!dcb) return UFSFSCK_RC_FATAL;
    d.dcb     = dcb;
    d.blksize = (unsigned)dcb->dcbblksi;
    if (d.blksize != 4096U && d.blksize != 8192U) {
        err("UFSFSC020E BLOCK SIZE OF DD %s IS %u, NOT 4096 OR 8192\n",
            p.ddname, d.blksize);
        osdclose(dcb, 1);
        return UFSFSCK_RC_FATAL;
    }
    io.read  = rec_read;
    io.write = rec_write;
    io.arg   = &d;
    flags = (p.repair ? UFSFSCK_REPAIR : 0U) | (p.verbose ? UFSFSCK_VERBOSE : 0U);

    rc = ufsfsck_run(&io, 0U, d.blksize, flags, p.workkb * 1024U, say, &sink,
                     &res);
    osdclose(dcb, 1);

    if (!p.quiet)
        printf("UFSFSC090I %u RECORDS READ, %u WRITTEN; STORAGE ASKED FOR %u "
               "BYTES, OF WHICH %u THE WORK AREA\n", res.reads, res.writes,
               res.heap, res.work);
    if (p.verbose)
        printf("UFSFSC099I UFSFSCK ENDING WITH RC=%d\n", rc);
    return rc;
}
