/* TSTUFSCF.C - the parmlib reader with up to 63 MOUNT statements (#291)
**
** Host-only.  src/ufsd#cfg.c is included whole, with fopen() redirected to an
** in-memory parmlib, so that the real parser runs.  What is checked:
**
**   UFSD_CONFIG is small: the MOUNT statements are on the heap (188 bytes
**   each, 11,844 at the limit), not part of a stack local of UFSD
**   the table of statements grows 8, 16, 32, 63 entries as statements come
**   63 statements are kept in order, the ones after them are refused with
**   UFSD101W and do not disturb the ones before
**   a statement that is refused (no DSN, no PATH) takes no entry
**   ufsd_cfg_free() gives the table back, also after a failed read
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ufsd.h"

#define fopen(name, mode) cfg_fopen((name), (mode))
static FILE *cfg_fopen(const char *name, const char *mode);

#include "../../src/ufsd#cfg.c"

#undef fopen

#define TEXT_MAX  16384
static char     g_text[TEXT_MAX];
static unsigned g_len;

static FILE *
cfg_fopen(const char *name, const char *mode)
{
    (void)mode;
    if (strcmp(name, "DD:UFSDPRM") != 0) return NULL;
    return fmemopen(g_text, g_len, "r");
}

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

/* Append a line to the parmlib; the text starts again when g_len is 0. */
static void
text(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    g_len += (unsigned)vsnprintf(g_text + g_len, sizeof g_text - g_len, fmt, ap);
    va_end(ap);
}

/* A parmlib: the root and n MOUNT statements /mNN of data set TEST.DSNNN. */
static void
parmlib(unsigned n)
{
    unsigned i;

    g_len = 0;
    text("ROOT DSN(TEST.ROOT)\n");
    for (i = 0; i < n; i++)
        text("MOUNT DSN(TEST.DS%03u) PATH(/m%02u) MODE(RW) OWNER(U%u)\n",
             i + 1U, i + 1U, i + 1U);
    g_nmsg = 0;
}

static void
test_sizes(void)
{
    printf("=== the sizes\n");
    CHECK(sizeof(UFSD_CONFIG) <= 128U, "UFSD_CONFIG is not the table of statements");
    CHECK(UFSD_CFG_MAX_MOUNTS == 63, "63 MOUNT statements and the root are 64");
}

static void
test_growth(void)
{
    static const unsigned want[][2] = {
        { 0, 0 }, { 1, 8 }, { 8, 8 }, { 9, 16 }, { 16, 16 }, { 17, 32 },
        { 32, 32 }, { 33, 63 }, { 63, 63 }
    };
    UFSD_CONFIG cfg;
    unsigned    k;

    printf("=== the table grows with the statements\n");
    for (k = 0; k < sizeof want / sizeof want[0]; k++) {
        parmlib(want[k][0]);
        CHECK_EQ(ufsd_cfg_read(&cfg), 0, "the parmlib is read");
        CHECK_EQ(cfg.nmounts, want[k][0], "every statement is kept");
        CHECK_EQ(cfg.mcap, want[k][1], "the room the table has");
        CHECK_EQ(g_nmsg, 0U, "nothing is said about a parmlib that is in order");
        ufsd_cfg_free(&cfg);
        CHECK(cfg.mounts == NULL && cfg.nmounts == 0 && cfg.mcap == 0,
              "ufsd_cfg_free gives the table back");
    }
}

static void
test_limit(void)
{
    UFSD_CONFIG cfg;

    printf("=== more statements than the table has\n");
    parmlib(70);
    CHECK_EQ(ufsd_cfg_read(&cfg), 0, "the parmlib is read");
    CHECK_EQ(cfg.nmounts, 63U, "63 statements are kept");
    CHECK_EQ(messages("UFSD101W"), 7U, "each of the other 7 is refused");
    CHECK(strstr(g_msg[0], "(MAX 63)") != NULL, "the message names the limit");
    CHECK(cfg.mounts != NULL && strcmp(cfg.mounts[0].path, "/m01") == 0
          && strcmp(cfg.mounts[0].dsname, "TEST.DS001") == 0, "the first is the first");
    CHECK(cfg.mounts != NULL && strcmp(cfg.mounts[62].path, "/m63") == 0
          && strcmp(cfg.mounts[62].dsname, "TEST.DS063") == 0
          && cfg.mounts[62].mode == UFSD_MOUNT_RW
          && strcmp(cfg.mounts[62].owner, "U63") == 0, "the last is the 63rd");
    ufsd_cfg_free(&cfg);
}

static void
test_refused(void)
{
    UFSD_CONFIG cfg;

    printf("=== a statement that is refused takes no entry\n");
    g_len = 0;
    text("ROOT DSN(TEST.ROOT)\n"
         "MOUNT PATH(/a)\n"
         "MOUNT DSN(TEST.B)\n"
         "MOUNT DSN(TEST.C) PATH(/c)\n");
    g_nmsg = 0;
    CHECK_EQ(ufsd_cfg_read(&cfg), 0, "the parmlib is read");
    CHECK_EQ(cfg.nmounts, 1U, "one statement is good");
    CHECK(cfg.mounts != NULL && strcmp(cfg.mounts[0].path, "/c") == 0, "it is the last one");
    CHECK(messages("UFSD102W") == 1U && messages("UFSD103W") == 1U, "the others are said");
    ufsd_cfg_free(&cfg);

    printf("=== no root\n");
    g_len = 0;
    text("MOUNT DSN(TEST.C) PATH(/c)\n");
    g_nmsg = 0;
    CHECK_EQ(ufsd_cfg_read(&cfg), 8, "a parmlib without a ROOT is refused");
    CHECK(cfg.mounts == NULL && cfg.nmounts == 0, "and nothing is left to free");
    CHECK_EQ(messages("UFSD105W"), 1U, "the message says so");
}

int
main(void)
{
    test_sizes();
    test_growth();
    test_limit();
    test_refused();
    return mbt_test_summary("TSTUFSCF");
}
