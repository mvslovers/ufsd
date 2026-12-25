/* TSTUFSCM.C - F UFSD,REBUILD skips a format 2 disk (#272), and F UFSD,REFRESH
** says REFRESHED only when the table was replaced (#421)
**
** Host-only.  src/ufsd#cmd.c is included whole, so that the real command
** parser and the real cmd_rebuild() run; the rest of what it calls is a
** stand-in here.  wtof() keeps the messages.  Two mounts: a format 2 disk
** read/write (what REBUILD used to report a failure for) and a format 2 disk
** read-only.  A format 2 disk has no free list, so REBUILD scans nothing.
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

void
wtof(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    if (g_nmsg < NMSG) vsnprintf(g_msg[g_nmsg++], sizeof g_msg[0], fmt, ap);
    va_end(ap);
}

void ufsd_f2_stat(const UFSD_DISK *d, UFSD_FSSTAT *st) { (void)d; memset(st, 0, sizeof *st); }
int  ufsd_disk_mount_dyn(UFSD_STC *s, const char *a, const char *b, unsigned c, const char *o)
{ (void)s; (void)a; (void)b; (void)c; (void)o; return 0; }
int  ufsd_disk_umount(UFSD_STC *s, const char *p) { (void)s; (void)p; return 0; }
unsigned ufsd_sess_cleanup(UFSD_ANCHOR *a) { (void)a; return 0; }
static int g_refresh_rc;            /* what ufsd_idr_refresh() answers */
int  ufsd_idr_refresh(UFSD_STC *s, UFSD_IDTAB **t, UFSD_IDINFO *i)
{ (void)s; (void)t; (void)i; return g_refresh_rc; }
void ufsd_sess_list(UFSD_ANCHOR *a) { (void)a; }
void ufsd_trace_dump(UFSD_ANCHOR *a) { (void)a; }
int __super(unsigned char k, unsigned char *s) { (void)k; (void)s; return 0; }
int __prob(unsigned char k, unsigned char *s) { (void)k; (void)s; return 0; }
void ufsd_shutdown(UFSD_STC *s, int mode) { (void)s; (void)mode; }

#include "../../src/ufsd#cmd.c"

static void
command(UFSD_STC *stc, char *cmd)
{
    struct cib c;

    memset(&c, 0, sizeof c);
    c.cibverb   = CIBMODFY;
    c.cibdatln  = (int)strlen(cmd);
    c.cibdata   = cmd;
    g_nmsg  = 0;
    (void)ufsd_process_cib(stc, &c);
}

static void
rebuild(UFSD_STC *stc)
{
    char cmd[] = "REBUILD";

    command(stc, cmd);
}

static void
refresh(UFSD_STC *stc, int rc)
{
    char cmd[] = "REFRESH";

    g_refresh_rc = rc;
    command(stc, cmd);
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
    static UFSD_DISK f2rw, f2ro;

    strcpy(f2rw.ddname, "UFD00001");
    f2rw.format = (unsigned char)UFSD_FMT_2;
    strcpy(f2ro.ddname, "UFD00002");
    f2ro.format = (unsigned char)UFSD_FMT_2;
    f2ro.flags  = UFSD_DISK_RDONLY;

    stc.disks[0] = &f2rw;
    stc.disks[1] = &f2ro;
    stc.ndisks   = 2;
    rebuild(&stc);
    CHECK(said("UFSD072I REBUILD: SKIPPING UFD00001 (FORMAT 2)"),
          "a format 2 disk mounted read/write is skipped, with the reason");
    CHECK(!said_prefix("UFSD073I REBUILD: SCANNING UFD00001"),
          "and not scanned");
    CHECK(!said_prefix("UFSD075E"), "no disk is reported as failed");
    CHECK(said("UFSD072I REBUILD: SKIPPING UFD00002 (READ-ONLY)"),
          "a read-only disk is skipped as before");
    CHECK(!said_prefix("UFSD073I") && !said_prefix("UFSD074I"),
          "no disk is scanned, and none is reported as rebuilt");
    CHECK(g_nmsg == 2U, "each of the two disks gets one message");

    stc.ndisks = 1;
    rebuild(&stc);
    CHECK(g_nmsg == 1U && said("UFSD072I REBUILD: SKIPPING UFD00001 (FORMAT 2)"),
          "with only a format 2 disk mounted, that one message is all REBUILD says");

    refresh(&stc, UFSD_RC_OK);
    CHECK(g_nmsg == 1U && said("UFSD176I IDENTITY REFRESHED"),
          "F UFSD,REFRESH says the identity is refreshed");
    refresh(&stc, UFSD_RC_IO);
    CHECK(!said_prefix("UFSD176I"),
          "and not when the files could not be read");
    return mbt_test_summary("TSTUFSCM");
}
