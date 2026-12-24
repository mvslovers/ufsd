/* UFSMIGR.C - UFSD conversion of a format 1 disk to format 2
**
** Batch utility, for an installation that moves from UFSD 1.x to 2.0.0 and
** has disks of format 1: the server no longer mounts them (UFSD041E).  It runs
** without the server, from the load library of the release, in a job step of
** its own:
**
**   //CONVERT  EXEC PGM=UFSMIGR
**   //STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB
**   //SOURCE   DD  DISP=SHR,DSN=your.old.ufs.dataset
**   //TARGET   DD  DISP=OLD,DSN=your.new.ufs.dataset
**   //PASSWD   DD  DISP=SHR,DSN=your.passwd           optional
**   //GROUP    DD  DISP=SHR,DSN=your.group            optional
**   //SYSPRINT DD  SYSOUT=*
**   //SYSTERM  DD  SYSOUT=*
**   //SYSIN    DD  *
**      NOBODY
**
** SOURCE is read and never written: it is opened for input, and nothing in
** this program has a way to write it.  TARGET is a data set that UFSFMT
** formatted (format 2, block size 4096); it must be empty.  What the program
** does in what order, and what it keeps, is in src/ufsmgrc.c and
** include/ufsmigr.h.  This file is the job step: the control statements, the
** BDAM end of both disks, the data sets of names, the report.
**
** Interface is SYSIN only; PARM= is not supported (as UFSFMT).  Return codes:
**
**    0  converted
**    4  converted; objects were left out or times cut (the report says which),
**       or HELP
**    8  refused, nothing was written: bad statement, SOURCE is not format 1,
**       TARGET is not an empty format 2 disk, a name has no entry, the target
**       is too small
**   12  a read or a write failed, or no storage; when the target was already
**       written it is incomplete and is formatted again
**
** Message numbers (UFSMIGnnn; 100 and up are in ufsmgrc.c)
**   009W PARM= ignored              010I banner
**   011E unknown keyword            012E duplicate keyword
**   015E statement errors           017E SYSIN read error
**   020E cannot allocate DCB        021E cannot open the DD
**   022E source is not format 1     023E source cannot be used
**   024E block size                 025E target is not format 2
**   026E target cannot be mounted   027E a line of PASSWD or GROUP
**   028E a data set of names cannot be read
**   090I storage and I/O            099I ending with RC
**   140I CHECK ended                160I-162I what was converted
*/

#include "ufsmigr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <mvs/osio.h>
#include <ibm/mvs/dcbd.h>
#include <mvs/dd.h>

#include <buildstamp.h>

#define MIGR_CARD_COLS  72

/* The C stack of the step: libc370 takes 256 KB unless the program says how
** much it needs (@@STKLEN), and the default region is 512 KB.  The deepest
** path here is a message through printf and the lazy open of a stream; the
** walk keeps its state on the heap, so 64 KB is more than enough. */
const unsigned migr_stklen asm("@@STKLEN") = 65536U;

static const char *help_text[] = {
"UFSMIGR -- UFSD conversion of a disk of format 1 to format 2",
" ",
"Copies the files, directories, links and symbolic links of a BDAM data set",
"that holds a format 1 disk (UFSD 1.x) into a data set that UFSFMT made as",
"a format 2 disk (block size 4096), with their contents, permission bits,",
"times and links.  The data set of format 1 is read and never written.",
"UFSD does not have to run, and must not have either data set mounted.",
" ",
"Format 1 names the owner and the group of a file; format 2 numbers them.",
"A name is looked up in /etc/passwd and /etc/group of the TARGET (the files",
"UFSFMT wrote, with root, nobody and the OWNER and GROUP it was given), and",
"in the data sets PASSWD and GROUP if you give them (Unix text, the lines",
"of these come first).  Names without an entry are all listed before",
"anything is written, and the run ends.",
" ",
"Control statements are read from SYSIN.  PARM= is not supported.",
"Each keyword may appear at most once.  Comments are delimited by slash-star",
"and star-slash.  Columns 73-80 are ignored.",
" ",
"Keyword  Meaning",
"CHECK    Do everything but the copy: report what would be converted and",
"         which names have no entry, change nothing (TARGET may be DISP=SHR)",
"NOBODY   A name without an entry becomes uid and gid 65534",
"QUIET    No informational messages",
"VERBOSE  A message for each directory",
"HELP     Print this text",
" ",
"DD statements",
"SOURCE    The disk of format 1 (DISP=SHR is enough)",
"TARGET    The disk of format 2 UFSFMT made, empty (DISP=OLD, DISP=SHR with CHECK)",
"PASSWD    Lines name:x:uid:gid:comment:home:shell (optional)",
"GROUP     Lines name:x:gid:member,member (optional)",
"SYSIN     Control statements (may be omitted or DUMMY)",
"SYSPRINT  Report",
"SYSTERM   Errors",
" ",
"An empty target holds nothing but the /etc of UFSFMT.  A /etc of the source",
"joins it, except for a passwd or group of the same name, which stops the run.",
"After the conversion, run UFSFSCK on the target.",
" ",
"Example",
"//CONVERT  EXEC PGM=UFSMIGR",
"//STEPLIB  DD  DISP=SHR,DSN=UFSD.LINKLIB",
"//SOURCE   DD  DISP=SHR,DSN=IBMUSER.UFSHOME.OLD",
"//TARGET   DD  DISP=OLD,DSN=IBMUSER.UFSHOME",
"//SYSPRINT DD  SYSOUT=*",
"//SYSTERM  DD  SYSOUT=*",
"//SYSIN    DD  *",
"   CHECK",
NULL
};

typedef struct migr_parms MIGR_PARMS;
struct migr_parms {
    int check;
    int nobody;
    int quiet;
    int verbose;
    int help;
};

#define KW_NONE     0x00U
#define KW_CHECK    0x01U
#define KW_NOBODY   0x02U
#define KW_QUIET    0x04U
#define KW_VERBOSE  0x08U
#define KW_HELP     0x10U

static int s_quiet;

/* ============================================================
** The report: a line from the converter is a line of SYSPRINT; an error
** also goes to SYSTERM.  QUIET drops the informational lines.
** ============================================================ */
static void
say(void *arg, const char *line)
{
    char sev = strlen(line) > 9U ? line[9] : 'I';

    (void)arg;
    if (sev == 'E') {
        fprintf(stderr, "%s\n", line);
        fprintf(stdout, "%s\n", line);
    } else if (sev != 'I' || !s_quiet) {
        fprintf(stdout, "%s\n", line);
    }
}

/* An error of the job step: SYSTERM, and SYSPRINT, so that the listing holds
** the reason whoever reads it. */
static void
err(const char *fmt, ...)
{
    char    line[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fputs(line, stderr);
    fputs(line, stdout);
}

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
    if (strcmp(tok, "NOBODY")  == 0) return KW_NOBODY;
    if (strcmp(tok, "QUIET")   == 0) return KW_QUIET;
    if (strcmp(tok, "VERBOSE") == 0) return KW_VERBOSE;
    if (strcmp(tok, "HELP")    == 0) return KW_HELP;
    return KW_NONE;
}

/* One keyword of SYSIN, upper-cased, from *at; the next one starts behind it.
** NULL at the end of the line. */
static const char *
sysin_token(const char **at, char *up, unsigned size)
{
    const char *p = *at;
    unsigned    n = 0U;

    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') return NULL;
    while (*p != '\0' && *p != ' ' && *p != '\t') {
        if (n + 1U < size) up[n++] = (char)toupper((unsigned char)*p);
        p++;
    }
    up[n] = '\0';
    *at = p;
    return up;
}

/* One keyword: set what it means.  0, or 8 for one that is not known or comes
** twice. */
static int
apply_keyword(MIGR_PARMS *p, unsigned *seen, const char *tok)
{
    unsigned kw = kw_lookup(tok);

    if (kw == KW_NONE) {
        err("UFSMIG011E UNKNOWN KEYWORD \"%s\"\n", tok);
        return 8;
    }
    if (*seen & kw) {
        err("UFSMIG012E KEYWORD \"%s\" SPECIFIED MORE THAN ONCE\n", tok);
        return 8;
    }
    *seen |= kw;
    switch (kw) {
    case KW_CHECK:   p->check   = 1; break;
    case KW_NOBODY:  p->nobody  = 1; break;
    case KW_QUIET:   p->quiet   = 1; break;
    case KW_VERBOSE: p->verbose = 1; break;
    default:         p->help    = 1; break;
    }
    return 0;
}

static int
parse_sysin(MIGR_PARMS *p)
{
    char     line[256];
    unsigned seen = 0U;
    int      in_comment = 0;
    int      rc = 0;

    /* No SYSIN DD: libc370 gives stdin a NULLFILE, so the loop below reads
    ** end of file and the defaults apply. */
    if (!stdin) return 0;
    while (fgets(line, (int)sizeof(line), stdin)) {
        const char *at = line;
        char        up[32];
        char       *nl = strchr(line, '\n');

        if (nl) *nl = '\0';
        if (strlen(line) > MIGR_CARD_COLS) line[MIGR_CARD_COLS] = '\0';
        strip_comments(line, &in_comment);
        while (sysin_token(&at, up, sizeof up))
            if (apply_keyword(p, &seen, up)) rc = 8;
    }
    if (ferror(stdin)) {
        err("UFSMIG017E SYSIN READ ERROR -- CONTROL STATEMENTS ARE INCOMPLETE\n");
        return 8;
    }
    return rc;
}

/* ============================================================
** The BDAM end of the disks: one record, one block
** ============================================================ */
typedef struct bdam BDAM;
struct bdam {
    DCB      *dcb;
    unsigned  blksize;
    unsigned  reads;
};

static DCB *
disk_open(const char *ddname, int update)
{
    DCB *dcb = osddcb(ddname);

    if (!dcb) {
        err("UFSMIG020E CANNOT ALLOCATE BDAM DCB FOR DD %s\n", ddname);
        return NULL;
    }
    {
        void *synad;
        __asm__("B\tUFSMIGE\n\t"
            "DS\t0H\n"
            "UFSMIGD\tDS\t0H\n\t"
            "BR\t14\n"
            "UFSMIGE\tDS\t0H\n\t"
            "LA\t%0,UFSMIGD" : "=r"(synad));
        dcb->dcbsynad = synad;
    }
    if (osdopenm(dcb, 0, update ? "u" : "r")) {
        err("UFSMIG021E CANNOT OPEN DD %s FOR %s\n", ddname,
            update ? "UPDATE" : "INPUT");
        free(dcb);
        return NULL;
    }
    return dcb;
}

static int
rec_read(void *arg, unsigned rec, void *buf)
{
    BDAM *d = (BDAM *)arg;
    DECB  decb;

    d->reads++;
    memset(&decb, 0, sizeof(decb));
    osdread(&decb, d->dcb, (char *)buf, (int)d->blksize, rec);
    return oscheck(&decb) ? 8 : 0;
}

/* ============================================================
** The data sets of names: Unix text, one line a record
** ============================================================ */
static void
bad_line(void *arg, unsigned lineno)
{
    err("UFSMIG027E LINE %u OF DD %s IS NOT AN ENTRY\n", lineno, (const char *)arg);
}

/* The buffer *text of *cap bytes holds at least `need`: 0, or -1 for no
** storage (then *text is as it was). */
static int
text_room(char **text, unsigned *cap, unsigned need)
{
    unsigned ncap = *cap;
    char    *q;

    if (need <= ncap) return 0;
    while (ncap < need) ncap *= 2U;
    q = (char *)realloc(*text, ncap);
    if (!q) return -1;
    *text = q;
    *cap  = ncap;
    return 0;
}

/* The whole of a data set of text, in storage; NULL for no storage. */
static char *
read_text(FILE *fp, unsigned *len)
{
    char     line[512];
    unsigned cap = 4096U;
    unsigned used = 0U;
    char    *text = (char *)malloc(cap);

    while (text && fgets(line, (int)sizeof line, fp)) {
        unsigned n = (unsigned)strlen(line);

        if (text_room(&text, &cap, used + n) != 0) {
            free(text);
            text = NULL;
            break;
        }
        memcpy(text + used, line, n);
        used += n;
    }
    *len = used;
    return text;
}

/* 0 when read (or not there), else the return code of the step. */
static int
names_dd(MIG_IDS *ids, const char *dd, int kind)
{
    char     path[16];
    char    *text;
    unsigned len;
    FILE    *fp;
    int      nbad;

    snprintf(path, sizeof path, "DD:%s", dd);
    fp = fopen(path, "r");
    if (!fp) return 0;
    text = read_text(fp, &len);
    if (!text || ferror(fp)) {
        err("UFSMIG028E DD %s CANNOT BE READ, OR NO STORAGE FOR IT\n", dd);
        free(text);
        fclose(fp);
        return 12;
    }
    fclose(fp);
    nbad = mig_ids_text(ids, kind, text, len, bad_line, path + 3);   /* the DD name */
    free(text);
    if (nbad < 0) {
        err("UFSMIG028E NO STORAGE FOR DD %s\n", dd);
        return 12;
    }
    return nbad > 0 ? 8 : 0;
}

/* ============================================================
** The target
** ============================================================ */
static UFSD_DISK *
target_disk(DCB *dcb, int rw)
{
    UFSD_DISK *d = (UFSD_DISK *)calloc(1U, sizeof *d);

    if (!d) return NULL;
    strcpy(d->ddname, "TARGET");
    d->dcb        = dcb;
    d->blksize    = (unsigned short)dcb->dcbblksi;
    d->flags      = UFSD_DISK_OPEN | (rw ? 0U : UFSD_DISK_RDONLY);
    d->format     = (unsigned char)UFSD_FMT_2;
    d->mount_mode = rw ? UFSD_MOUNT_RW : UFSD_MOUNT_RO;
    strcpy(d->mountpath, "/");
    return d;
}

/* Mount the target; the return code of the step when it cannot be. */
static int
target_mount(UFSD_DISK *d, UFSD_STC *stc, int rw)
{
    UFSD_FMT_FOUND found;
    int            fmt;

    fmt = ufsd_fs_detect(d, &found);
    if (fmt == (int)UFSD_FMT_1) {
        err("UFSMIG025E TARGET IS A DISK OF FORMAT 1; FORMAT IT WITH UFSFMT (FORMAT 2)\n");
        return 8;
    }
    if (fmt != (int)UFSD_FMT_2) {
        err("UFSMIG025E TARGET IS NOT A DISK OF FORMAT 2 (FIRST HALFWORDS %04X%04X, "
            "BYTES 9564-9567 %08X)\n", found.boot_type, found.boot_check,
            found.magic_word);
        return 8;
    }
    if (ufsd_fs_mount(d) != UFSD_RC_OK) {
        err("UFSMIG026E THE SUPERBLOCK OF TARGET CANNOT BE READ OR IS NOT ONE UFSD CAN USE\n");
        return 8;
    }
    if (rw && ufsd_fs_attach(stc, d) != UFSD_RC_OK) {
        err("UFSMIG026E TARGET CANNOT BE MOUNTED FOR WRITING (CLUSTER MAPS, OR NOT ENOUGH STORAGE)\n");
        ufsd_f2_umount(d);
        return 8;
    }
    return 0;
}

static void
target_unmount(UFSD_DISK *d, UFSD_STC *stc, int rw, int ok)
{
    if (rw) {
        if (ok) (void)ufsd_fs_close(d);
        else    (void)ufsd_fs_abort(d, 1);
        (void)ufsd_bc_detach(stc, d);
        (void)ufsd_cg_detach(stc, d);
    }
    ufsd_f2_umount(d);
}

/* ============================================================
** main
**
** Everything the step holds is in one MIGR_RUN, so that each stage is a
** function of its own and the cleanup is one.
** ============================================================ */
typedef struct migr_run MIGR_RUN;
struct migr_run {
    MIGR_PARMS p;
    MIG_RES    res;
    MIG_IDS   *ids;
    MIG_SRC   *src;
    MIG_CTX   *ctx;
    BDAM       sd;
    DCB       *sdcb;
    DCB       *tdcb;
    UFSD_DISK *td;
    UFSD_STC  *stc;
};

/* SOURCE: for input, with a block size UFSD 1.x could have formatted. */
static int
run_source(MIGR_RUN *r)
{
    int rc;

    r->sdcb = disk_open("SOURCE", 0);
    if (!r->sdcb) return 8;
    r->sd.dcb     = r->sdcb;
    r->sd.blksize = (unsigned)r->sdcb->dcbblksi;
    rc = migs_open(&r->src, rec_read, &r->sd, r->sd.blksize);
    switch (rc) {
    case MIGS_OK:
        return 0;
    case MIGS_NOTF1:
        err("UFSMIG022E SOURCE IS NOT A DISK OF FORMAT 1 (A FORMAT 2 DISK NEEDS NO CONVERSION)\n");
        return 8;
    case MIGS_BADSB:
        err("UFSMIG023E THE SUPERBLOCK OF SOURCE FAILS THE CHECKS OF A MOUNT, OR THE BLOCK SIZE %u IS NOT THE ONE IT WAS FORMATTED WITH\n",
            r->sd.blksize);
        return 8;
    case MIGS_NOMEM:
        err("UFSMIG023E NO STORAGE FOR THE READER OF SOURCE\n");
        return 12;
    default:
        err("UFSMIG023E A RECORD OF SOURCE CANNOT BE READ\n");
        return 12;
    }
}

/* TARGET, the names of PASSWD and GROUP, the context. */
static int
run_prepare(MIGR_RUN *r)
{
    unsigned opt;
    int      rc;

    r->tdcb = disk_open("TARGET", 0);
    if (!r->tdcb) return 8;
    if ((unsigned)r->tdcb->dcbblksi != 4096U) {
        err("UFSMIG024E BLOCK SIZE OF DD TARGET IS %u, NOT 4096\n",
            (unsigned)r->tdcb->dcbblksi);
        return 8;
    }
    r->ids = mig_ids_new();
    r->stc = (UFSD_STC *)calloc(1U, sizeof *r->stc);
    r->td  = target_disk(r->tdcb, 0);
    if (!r->ids || !r->stc || !r->td) {
        err("UFSMIG028E NO STORAGE\n");
        return 12;
    }
    r->stc->bc_max = 8U;                /* the server's defaults: 32 KB each */
    r->stc->cg_max = 8U;

    rc = names_dd(r->ids, "PASSWD", MIG_PASSWD);
    if (rc == 0) rc = names_dd(r->ids, "GROUP", MIG_GROUP);
    if (rc) return rc;

    opt = (r->p.check ? MIG_CHECK : 0U) | (r->p.nobody ? MIG_NOBODY : 0U)
        | (r->p.verbose ? MIG_VERBOSE : 0U);
    r->ctx = mig_new(r->src, r->ids, opt, say, NULL, &r->res);
    if (!r->ctx) {
        err("UFSMIG028E NO STORAGE\n");
        return 12;
    }
    return 0;
}

/* The look: the target is mounted for reading only, nothing is written. */
static int
run_plan(MIGR_RUN *r)
{
    int rc = target_mount(r->td, r->stc, 0);

    if (rc) return rc;
    rc = mig_plan(r->ctx, r->td);
    target_unmount(r->td, r->stc, 0, 1);
    return rc;
}

/* The copy: the same data set, now for update. */
static int
run_copy(MIGR_RUN *r, int plan_rc)
{
    int rc;

    osdclose(r->tdcb, 1);
    free(r->td);
    r->td   = NULL;
    r->tdcb = disk_open("TARGET", 1);
    if (!r->tdcb) return 12;
    r->td = target_disk(r->tdcb, 1);
    if (!r->td) return 12;
    if (target_mount(r->td, r->stc, 1)) return 12;
    rc = mig_copy(r->ctx, r->td);
    target_unmount(r->td, r->stc, 1, rc == MIG_RC_OK || rc == MIG_RC_WARN);
    if (rc == MIG_RC_OK && plan_rc == MIG_RC_WARN) rc = MIG_RC_WARN;
    return rc;
}

static void
run_release(MIGR_RUN *r)
{
    free(r->td);
    mig_free(r->ctx);
    mig_ids_free(r->ids);
    free(r->stc);
    if (r->src) migs_close(r->src);
    if (r->tdcb) osdclose(r->tdcb, 1);
    if (r->sdcb) osdclose(r->sdcb, 1);
}

static void
run_report(const MIGR_RUN *r)
{
    printf("UFSMIG160I CONVERTED %u DIRECTORIES, %u FILES (%u KB), %u SYMBOLIC LINKS, "
           "%u FURTHER NAMES OF FILES\n", r->res.dirs, r->res.files, r->res.kbytes,
           r->res.symlinks, r->res.hardlinks);
    printf("UFSMIG161I %u OWNER AND GROUP NAMES, %u OF THEM MAPPED TO %u\n",
           r->res.names, r->res.mapped, MIG_NOBODY_ID);
    printf("UFSMIG162I SOURCE WAS NOT CHANGED; RUN UFSFSCK ON TARGET\n");
}

/* The stages, up to the return code of the step. */
static int
run_all(MIGR_RUN *r)
{
    int rc = run_source(r);

    if (rc == 0) rc = run_prepare(r);
    if (rc == 0) rc = run_plan(r);
    if (rc != MIG_RC_OK && rc != MIG_RC_WARN) return rc;
    if (r->p.check) {
        say(NULL, "UFSMIG140I CHECK ENDED, NOTHING WAS WRITTEN: THE CONVERSION WOULD GO THROUGH");
        return rc;
    }
    rc = run_copy(r, rc);
    if (rc == MIG_RC_OK || rc == MIG_RC_WARN) run_report(r);
    return rc;
}

int
main(int argc, char **argv)
{
    MIGR_RUN run;
    int      rc;
    int      i;

    (void)argv;
    memset(&run, 0, sizeof(run));

    if (argc > 1)
        err("UFSMIG009W PARM= IS NOT SUPPORTED -- "
            "CONTROL STATEMENTS ARE READ FROM SYSIN\n");

    rc = parse_sysin(&run.p);
    s_quiet = run.p.quiet;
    if (!run.p.quiet)
        printf("UFSMIG010I UFSMIGR %s -- UFSD format 1 to format 2\n", MBT_VERSION);
    if (run.p.help) {
        for (i = 0; help_text[i]; i++)
            printf("%s\n", help_text[i]);
        return 4;
    }
    if (rc) {
        err("UFSMIG015E STATEMENT ERRORS -- NOTHING DONE\n");
        return 8;
    }

    rc = run_all(&run);
    run_release(&run);
    if (!run.p.quiet)
        printf("UFSMIG090I %u RECORDS OF SOURCE READ\n", run.sd.reads);
    if (run.p.verbose)
        printf("UFSMIG099I UFSMIGR ENDING WITH RC=%d\n", rc);
    return rc;
}
