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

static int
parse_sysin(MIGR_PARMS *p)
{
    char     line[256];
    char    *tok;
    unsigned seen = 0U, kw;
    int      in_comment = 0, rc = 0;

    /* No SYSIN DD: libc370 gives stdin a NULLFILE, so the loop below reads
    ** end of file and the defaults apply. */
    if (!stdin) return 0;
    while (fgets(line, (int)sizeof(line), stdin)) {
        char *nl = strchr(line, '\n');

        if (nl) *nl = '\0';
        if (strlen(line) > MIGR_CARD_COLS) line[MIGR_CARD_COLS] = '\0';
        strip_comments(line, &in_comment);

        for (tok = strtok(line, " \t"); tok; tok = strtok(NULL, " \t")) {
            char     up[32];
            unsigned i, len = (unsigned)strlen(tok);

            if (len >= sizeof(up)) len = sizeof(up) - 1U;
            for (i = 0; i < len; i++)
                up[i] = (char)toupper((unsigned char)tok[i]);
            up[len] = '\0';
            kw = kw_lookup(up);
            if (kw == KW_NONE) {
                err("UFSMIG011E UNKNOWN KEYWORD \"%s\"\n", tok);
                rc = 8;
                continue;
            }
            if (seen & kw) {
                err("UFSMIG012E KEYWORD \"%s\" SPECIFIED MORE THAN ONCE\n", tok);
                rc = 8;
                continue;
            }
            seen |= kw;
            switch (kw) {
            case KW_CHECK:   p->check   = 1; break;
            case KW_NOBODY:  p->nobody  = 1; break;
            case KW_QUIET:   p->quiet   = 1; break;
            case KW_VERBOSE: p->verbose = 1; break;
            default:         p->help    = 1; break;
            }
        }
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

/* 0 when read (or not there), else the return code of the step. */
static int
names_dd(MIG_IDS *ids, const char *dd, int kind)
{
    char     path[16];
    char     line[512];
    char    *text = NULL;
    unsigned len = 0U;
    unsigned cap = 0U;
    FILE    *fp;
    int      nbad;

    snprintf(path, sizeof path, "DD:%s", dd);
    fp = fopen(path, "r");
    if (!fp) return 0;
    while (fgets(line, (int)sizeof line, fp)) {
        unsigned n = (unsigned)strlen(line);

        if (len + n + 1U > cap) {
            char *q;

            cap = cap ? cap * 2U : 4096U;
            while (cap < len + n + 1U) cap *= 2U;
            q = (char *)realloc(text, cap);
            if (!q) {
                err("UFSMIG028E NO STORAGE FOR DD %s\n", dd);
                free(text);
                fclose(fp);
                return 12;
            }
            text = q;
        }
        memcpy(text + len, line, n);
        len += n;
    }
    if (ferror(fp)) {
        err("UFSMIG028E DD %s CANNOT BE READ\n", dd);
        free(text);
        fclose(fp);
        return 12;
    }
    fclose(fp);
    nbad = mig_ids_text(ids, kind, text ? text : "", len, bad_line, (void *)dd);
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
** ============================================================ */
int
main(int argc, char **argv)
{
    MIGR_PARMS  p;
    MIG_RES     res;
    MIG_IDS    *ids = NULL;
    MIG_SRC    *src = NULL;
    MIG_CTX    *ctx = NULL;
    BDAM        sd;
    DCB        *sdcb = NULL;
    DCB        *tdcb = NULL;
    UFSD_DISK  *td = NULL;
    UFSD_STC   *stc = NULL;
    unsigned    opt;
    int         rc;
    int         i;

    (void)argv;
    memset(&p, 0, sizeof(p));
    memset(&res, 0, sizeof(res));

    if (argc > 1)
        err("UFSMIG009W PARM= IS NOT SUPPORTED -- "
            "CONTROL STATEMENTS ARE READ FROM SYSIN\n");

    rc = parse_sysin(&p);
    s_quiet = p.quiet;
    if (!p.quiet)
        printf("UFSMIG010I UFSMIGR %s -- UFSD format 1 to format 2\n", MBT_VERSION);
    if (p.help) {
        for (i = 0; help_text[i]; i++)
            printf("%s\n", help_text[i]);
        return 4;
    }
    if (rc) {
        err("UFSMIG015E STATEMENT ERRORS -- NOTHING DONE\n");
        return 8;
    }

    /* The source: for input, a block size UFSD 1.x could have formatted. */
    sdcb = disk_open("SOURCE", 0);
    if (!sdcb) return 8;
    sd.dcb     = sdcb;
    sd.blksize = (unsigned)sdcb->dcbblksi;
    sd.reads   = 0U;
    rc = migs_open(&src, rec_read, &sd, sd.blksize);
    if (rc != MIGS_OK) {
        switch (rc) {
        case MIGS_NOTF1:
            err("UFSMIG022E SOURCE IS NOT A DISK OF FORMAT 1 (A FORMAT 2 DISK NEEDS NO CONVERSION)\n");
            break;
        case MIGS_BADSB:
            err("UFSMIG023E THE SUPERBLOCK OF SOURCE FAILS THE CHECKS OF A MOUNT, OR THE BLOCK SIZE %u IS NOT THE ONE IT WAS FORMATTED WITH\n",
                sd.blksize);
            break;
        case MIGS_NOMEM:
            err("UFSMIG023E NO STORAGE FOR THE READER OF SOURCE\n");
            break;
        default:
            err("UFSMIG023E A RECORD OF SOURCE CANNOT BE READ\n");
            break;
        }
        osdclose(sdcb, 1);
        return rc == MIGS_NOMEM || rc == MIGS_IO ? 12 : 8;
    }

    tdcb = disk_open("TARGET", 0);
    if (!tdcb) { rc = 8; goto done; }
    if ((unsigned)tdcb->dcbblksi != 4096U) {
        err("UFSMIG024E BLOCK SIZE OF DD TARGET IS %u, NOT 4096\n",
            (unsigned)tdcb->dcbblksi);
        rc = 8;
        goto done;
    }

    ids = mig_ids_new();
    stc = (UFSD_STC *)calloc(1U, sizeof *stc);
    td  = target_disk(tdcb, 0);
    if (!ids || !stc || !td) {
        err("UFSMIG028E NO STORAGE\n");
        rc = 12;
        goto done;
    }
    stc->bc_max = 8U;                   /* the server's defaults: 32 KB each  */
    stc->cg_max = 8U;

    rc = names_dd(ids, "PASSWD", MIG_PASSWD);
    if (rc == 0) rc = names_dd(ids, "GROUP", MIG_GROUP);
    if (rc) goto done;

    opt = (p.check ? MIG_CHECK : 0U) | (p.nobody ? MIG_NOBODY : 0U)
        | (p.verbose ? MIG_VERBOSE : 0U);
    ctx = mig_new(src, ids, opt, say, NULL, &res);
    if (!ctx) {
        err("UFSMIG028E NO STORAGE\n");
        rc = 12;
        goto done;
    }

    /* The look: the target is mounted for reading only, nothing is written. */
    rc = target_mount(td, stc, 0);
    if (rc) goto done;
    rc = mig_plan(ctx, td);
    target_unmount(td, stc, 0, 1);

    if (rc != MIG_RC_OK && rc != MIG_RC_WARN) goto done;
    if (p.check) {
        say(NULL, "UFSMIG140I CHECK ENDED, NOTHING WAS WRITTEN: THE CONVERSION WOULD GO THROUGH");
        goto done;
    }

    /* The copy: the same data set, now for update. */
    osdclose(tdcb, 1);
    free(td);
    td = NULL;
    tdcb = disk_open("TARGET", 1);
    if (!tdcb) { rc = 12; goto done; }
    td = target_disk(tdcb, 1);
    if (!td) { rc = 12; goto done; }
    {
        int plan_rc = rc;

        rc = target_mount(td, stc, 1);
        if (rc) { rc = 12; goto done; }
        rc = mig_copy(ctx, td);
        target_unmount(td, stc, 1, rc == MIG_RC_OK || rc == MIG_RC_WARN);
        if (rc == MIG_RC_OK && plan_rc == MIG_RC_WARN) rc = MIG_RC_WARN;
    }
    if (rc == MIG_RC_OK || rc == MIG_RC_WARN) {
        printf("UFSMIG160I CONVERTED %u DIRECTORIES, %u FILES (%u KB), %u SYMBOLIC LINKS, "
               "%u FURTHER NAMES OF FILES\n", res.dirs, res.files, res.kbytes,
               res.symlinks, res.hardlinks);
        printf("UFSMIG161I %u OWNER AND GROUP NAMES, %u OF THEM MAPPED TO %u\n",
               res.names, res.mapped, MIG_NOBODY_ID);
        printf("UFSMIG162I SOURCE WAS NOT CHANGED; RUN UFSFSCK ON TARGET\n");
    }

done:
    if (td) { free(td); }
    if (ctx) mig_free(ctx);
    mig_ids_free(ids);
    free(stc);
    if (src) migs_close(src);
    if (tdcb) osdclose(tdcb, 1);
    if (sdcb) osdclose(sdcb, 1);
    if (!p.quiet)
        printf("UFSMIG090I %u RECORDS OF SOURCE READ\n", sd.reads);
    if (p.verbose)
        printf("UFSMIG099I UFSMIGR ENDING WITH RC=%d\n", rc);
    return rc;
}
