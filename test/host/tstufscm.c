/* TSTUFSCM.C - F UFSD,REBUILD skips a format 2 disk (#272)
**
** Host-only.  src/ufsd#cmd.c is included whole, so that the real command
** parser and the real cmd_rebuild() run; the rest of what it calls is a
** stand-in here.  wtof() keeps the messages.  Three mounts: a format 2 disk
** read/write (what REBUILD used to report a failure for), a format 2 disk
** read-only, and a format 1 disk read/write (the scan that is still done).
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ufsd.h"

/* The host shim leaves CIB opaque; the three fields the parser reads. */
struct cib {
    int   cibverb;
    int   cibdatln;
    char *cibdata;
};
#define CIBMODFY 1
#define CIBSTOP  2

#define NMSG 16
static char     g_msg[NMSG][96];
static unsigned g_nmsg;
static unsigned g_scans;                /* calls of the format 1 rebuild */

void
wtof(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    if (g_nmsg < NMSG) vsnprintf(g_msg[g_nmsg++], sizeof g_msg[0], fmt, ap);
    va_end(ap);
}

int
ufsd_sb_rebuild_free(UFSD_DISK *d)
{
    (void)d;
    g_scans++;
    return UFSD_RC_OK;
}

void ufsd_fs_stat(const UFSD_DISK *d, UFSD_FSSTAT *st) { (void)d; memset(st, 0, sizeof *st); }
int  ufsd_disk_mount_dyn(UFSD_STC *s, const char *a, const char *b, unsigned c, const char *o)
{ (void)s; (void)a; (void)b; (void)c; (void)o; return 0; }
int  ufsd_disk_umount(UFSD_STC *s, const char *p) { (void)s; (void)p; return 0; }
unsigned ufsd_sess_cleanup(UFSD_ANCHOR *a) { (void)a; return 0; }
void ufsd_sess_list(UFSD_ANCHOR *a) { (void)a; }
void ufsd_trace_dump(UFSD_ANCHOR *a) { (void)a; }
int __super(unsigned char k, unsigned char *s) { (void)k; (void)s; return 0; }
int __prob(unsigned char k, unsigned char *s) { (void)k; (void)s; return 0; }
void ufsd_shutdown(UFSD_STC *s, int mode) { (void)s; (void)mode; }

#include "../../src/ufsd#cmd.c"

static void
rebuild(UFSD_STC *stc)
{
    struct cib c;
    char       cmd[] = "REBUILD";

    memset(&c, 0, sizeof c);
    c.cibverb   = CIBMODFY;
    c.cibdatln  = (int)strlen(cmd);
    c.cibdata   = cmd;
    g_nmsg  = 0;
    g_scans = 0;
    (void)ufsd_process_cib(stc, &c);
}

static int
said(const char *text)
{
    unsigned i;

    for (i = 0; i < g_nmsg; i++)
        if (strcmp(g_msg[i], text) == 0) return 1;
    return 0;
}

static int
said_prefix(const char *text)
{
    unsigned i;

    for (i = 0; i < g_nmsg; i++)
        if (strncmp(g_msg[i], text, strlen(text)) == 0) return 1;
    return 0;
}

int
main(void)
{
    static UFSD_STC  stc;
    static UFSD_DISK f2rw, f2ro, f1rw;

    strcpy(f2rw.ddname, "UFD00001");
    f2rw.format = (unsigned char)UFSD_FMT_2;
    strcpy(f2ro.ddname, "UFD00002");
    f2ro.format = (unsigned char)UFSD_FMT_2;
    f2ro.flags  = UFSD_DISK_RDONLY;
    strcpy(f1rw.ddname, "UFD00003");
    f1rw.format = (unsigned char)UFSD_FMT_1;

    stc.disks[0] = &f2rw;
    stc.disks[1] = &f2ro;
    stc.disks[2] = &f1rw;
    stc.ndisks   = 3;
    rebuild(&stc);
    CHECK(said("UFSD072I REBUILD: SKIPPING UFD00001 (FORMAT 2)"),
          "a format 2 disk mounted read/write is skipped, with the reason");
    CHECK(!said_prefix("UFSD073I REBUILD: SCANNING UFD00001"),
          "and not scanned");
    CHECK(!said_prefix("UFSD075E"), "no disk is reported as failed");
    CHECK(said("UFSD072I REBUILD: SKIPPING UFD00002 (READ-ONLY)"),
          "a read-only disk is skipped as before");
    CHECK(said("UFSD073I REBUILD: SCANNING UFD00003 ..."),
          "a format 1 disk is scanned as before");
    CHECK(said_prefix("UFSD074I REBUILD: UFD00003 DONE"), "and says it is done");
    CHECK(g_scans == 1U, "the free list rebuild ran once: for the format 1 disk only");

    stc.ndisks = 1;
    rebuild(&stc);
    CHECK(g_nmsg == 1U && said("UFSD072I REBUILD: SKIPPING UFD00001 (FORMAT 2)"),
          "with only a format 2 disk mounted, that one message is all REBUILD says");
    return mbt_test_summary("TSTUFSCM");
}
