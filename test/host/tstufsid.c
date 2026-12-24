/* TSTUFSID.C - /etc/passwd and /etc/group (plan-2.0 C.3, C.4, #288)
**
** Host-only.  src/ufsd#idn.c is included whole and fed from memory through
** a UFSD_IDSRC, so the real reader and mapper run.  What is checked:
**
**   a user id maps to its uid, gid and the groups it is a member of, in any
**   case; the primary group is not repeated as a supplementary one
**   a missing file is not an error: no table, one message each, nobody
**   a malformed line is named (file and line) and skipped, the ones around
**   it are kept: too few fields, a bad name, a bad or oversized number, a
**   line over 255 characters; a duplicate name is not an error, the first
**   one answers
**   the limits: 1,024 users, 256 groups, 4,094 memberships, a line each
**   the allocation is what the files hold (24 + 16 users + 4 groups + 4
**   memberships), and at the limit 33,808 bytes
**   CR LF and a last line without a line end
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ufsd.h"

#include "../../src/ufsd#idn.c"

#define TEXT_MAX  (64U * 1024U)
static char     g_text[2][TEXT_MAX];
static unsigned g_len[2];
static int      g_open[2];          /* what open() says: 0, NOFILE, IO */
static unsigned g_pos;
static int      g_cur;

static int
src_open(void *ctx, int which)
{
    (void)ctx;
    if (g_open[which] != 0) return g_open[which];
    g_cur = which;
    g_pos = 0U;
    return 0;
}

/* A small chunk, to test the line assembly across reads. */
static int
src_read(void *ctx, char *buf, unsigned max)
{
    unsigned n = g_len[g_cur] - g_pos;

    (void)ctx;
    if (n > max)  n = max;
    if (n > 37U)  n = 37U;
    memcpy(buf, g_text[g_cur] + g_pos, n);
    g_pos += n;
    return (int)n;
}

static void
src_close(void *ctx)
{
    (void)ctx;
}

static UFSD_IDSRC g_src = { NULL, src_open, src_read, src_close };

#define NMSG 2200
static char     g_msg[NMSG][110];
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

static int
said(const char *part)
{
    unsigned i;

    for (i = 0; i < g_nmsg; i++)
        if (strstr(g_msg[i], part) != NULL) return 1;
    return 0;
}

static void
files(const char *passwd, const char *group)
{
    g_len[0]  = (unsigned)strlen(passwd);
    g_len[1]  = (unsigned)strlen(group);
    memcpy(g_text[0], passwd, g_len[0]);
    memcpy(g_text[1], group, g_len[1]);
    g_open[0] = g_open[1] = 0;
    g_nmsg    = 0;
}

static UFSD_IDTAB *
load(UFSD_IDINFO *info)
{
    UFSD_IDTAB *t = NULL;

    CHECK_EQ(ufsd_idn_load(&g_src, &t, info), UFSD_RC_OK, "the load works");
    return t;
}

static void
test_map(void)
{
    UFSD_IDINFO  info;
    UFSD_IDTAB  *t;
    unsigned     uid = 0, gid = 0, grp[UFSD_ID_MAXGRP], ng = 99;

    printf("=== a user id maps to uid, gid and groups\n");
    files("root:x:0:0:Super user:/root:/bin/sh\n"
          "# a comment\n"
          "\n"
          "ibmuser:x:1000:100:Ibm User:/u/ibmuser:/bin/sh\n"
          "Herc01:x:1001:100::/u/herc01\n"
          "nobody:x:65534:65534:Nobody:/:\n",
          "root:x:0:root\n"
          "users:x:100:ibmuser,HERC01\n"
          "staff:x:50:IBMUSER,herc01,ghost\n"
          "wheel:x:10:ibmuser\n");
    t = load(&info);
    CHECK(t != NULL, "there is a table");
    CHECK_EQ(info.users, 4U, "four users");
    CHECK_EQ(info.groups, 4U, "four groups");
    CHECK_EQ(info.members, 6U, "six memberships; ghost has no passwd line");
    CHECK_EQ(info.skipped, 0U, "nothing skipped");
    CHECK_EQ(info.bytes, 24U + 4U * 16U + 4U * 4U + 7U * 4U,
             "the allocation is the content; room is counted by member names, ghost included");
    CHECK_EQ(messages("UFSD176I"), 1U, "one message says what was read");
    CHECK_EQ(g_nmsg, 1U, "and nothing else");

    CHECK(ufsd_idn_user(t, "IBMUSER", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng), "IBMUSER is known");
    CHECK_EQ(uid, 1000U, "its uid");
    CHECK_EQ(gid, 100U, "its gid");
    CHECK_EQ(ng, 2U, "two supplementary groups: staff and wheel, not users (primary)");
    CHECK(ng == 2U && ((grp[0] == 50U && grp[1] == 10U) || (grp[0] == 10U && grp[1] == 50U)),
          "they are staff (50) and wheel (10)");

    CHECK(ufsd_idn_user(t, "ibmuser", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng) && uid == 1000U,
          "lower case matches");
    CHECK(ufsd_idn_user(t, "Herc01", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng) && uid == 1001U
          && ng == 1U && grp[0] == 50U, "mixed case matches: herc01 is in staff");
    CHECK(ufsd_idn_user(t, "ROOT", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng) && uid == 0U
          && gid == 0U && ng == 0U, "root: uid 0, no extra group");
    CHECK(!ufsd_idn_user(t, "STRANGER", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng), "an unknown user has no entry");
    CHECK(!ufsd_idn_user(t, "", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng), "an empty name has none");
    CHECK(!ufsd_idn_user(NULL, "IBMUSER", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng), "no table: nobody");

    CHECK(ufsd_idn_user(t, "IBMUSER", &uid, &gid, grp, 1U, &ng) && ng == 1U,
          "the caller's room for groups is respected");

    ufsd_idn_free(t);
}

static void
test_missing(void)
{
    UFSD_IDINFO  info;
    UFSD_IDTAB  *t;
    unsigned     uid, gid, grp[4], ng;

    printf("=== the files are missing\n");
    files("", "");
    g_open[0] = g_open[1] = UFSD_RC_NOFILE;
    t = load(&info);
    CHECK(t == NULL, "no table");
    CHECK_EQ(info.bytes, 0U, "no storage");
    CHECK_EQ(messages("UFSD177W"), 2U, "each missing file is said");
    CHECK(said("/ETC/PASSWD NOT FOUND") && said("/ETC/GROUP NOT FOUND"), "the messages name the files");
    CHECK(!ufsd_idn_user(t, "IBMUSER", &uid, &gid, grp, 4U, &ng), "so everyone is nobody");

    printf("=== only /etc/group is missing\n");
    files("a:x:5:6\n", "");
    g_open[1] = UFSD_RC_NOFILE;
    t = load(&info);
    CHECK(t != NULL && info.users == 1U && info.groups == 0U, "the users are kept");
    CHECK(ufsd_idn_user(t, "A", &uid, &gid, grp, 4U, &ng) && uid == 5U && gid == 6U && ng == 0U,
          "and map, without supplementary groups");
    CHECK_EQ(messages("UFSD177W"), 1U, "one message");
    ufsd_idn_free(t);

    printf("=== a file that cannot be read\n");
    files("a:x:5:6\n", "");
    g_open[0] = UFSD_RC_IO;
    g_open[1] = UFSD_RC_NOFILE;
    t = load(&info);
    CHECK(t == NULL, "no table");
    CHECK(said("CANNOT BE READ"), "it is said");

    printf("=== both files are empty\n");
    files("# nothing\n\n", "\n");
    t = load(&info);
    CHECK(t == NULL && info.users == 0U, "nothing to keep");
    CHECK_EQ(messages("UFSD177W"), 0U, "a file that is there and empty is not a missing file");
}

static void
test_malformed(void)
{
    UFSD_IDINFO  info;
    UFSD_IDTAB  *t;
    unsigned     uid, gid, grp[4], ng;
    char         longline[300];

    printf("=== malformed lines are named and skipped\n");
    memset(longline, 'x', sizeof longline - 1U);
    longline[sizeof longline - 1U] = '\0';
    {
        static char pw[2048];

        snprintf(pw, sizeof pw,
                 "one:x:1:1\n"                       /* 1 good */
                 "two:x:2\n"                         /* 2 too few fields */
                 "three:x:abc:3\n"                   /* 3 bad uid */
                 "four:x:4:-4\n"                     /* 4 bad gid */
                 "ninechars:x:9:9\n"                 /* 5 name too long */
                 ":x:6:6\n"                          /* 6 no name */
                 "seven:x:4294967295:7\n"            /* 7 uid all ones */
                 "eight:x:4294967294:8\n"            /* 8 good, the largest */
                 "ONE:x:11:11\n"                     /* 9 duplicate of one */
                 "ten:x:99999999999:10\n"            /* 10 overflow */
                 "%s:x:12:12\n"                      /* 11 over 255 characters */
                 "twelve:x:12:12\r\n"                /* 12 good, CR LF */
                 "thirteen:x:13:13",                 /* 13 good, no line end */
                 longline);
        files(pw, "g:x:1:one\n"
                  "bad\n"                            /* 2 */
                  "g2:x:x:\n"                        /* 3 bad gid */
                  "toolonggroup:x:2:\n"              /* 4 */
                  "G:x:3:one\n"                      /* 5 duplicate of g */
                  "g3:x:3:twelve,thirteen");         /* 6 good, no line end */
    }
    t = load(&info);
    CHECK(t != NULL, "there is a table");
    CHECK_EQ(info.users, 5U, "one, eight, ONE, twelve and thirteen are kept");
    CHECK_EQ(info.groups, 4U, "g, G, g3 and the group with the long name are kept (a group name is not read)");
    CHECK_EQ(info.members, 4U, "one twice, twelve, thirteen");
    CHECK_EQ(info.skipped, 10U, "eight passwd lines and two group lines are skipped");
    CHECK_EQ(messages("UFSD178W"), info.skipped, "each skipped line is said");
    CHECK(said("/ETC/PASSWD LINE 2: TOO FEW FIELDS"), "line 2 of passwd");
    CHECK(said("/ETC/PASSWD LINE 3: BAD NUMBER"), "a bad uid");
    CHECK(said("/ETC/PASSWD LINE 4: BAD NUMBER"), "a bad gid");
    CHECK(said("/ETC/PASSWD LINE 5: BAD NAME"), "a name of nine characters");
    CHECK(said("/ETC/PASSWD LINE 6: BAD NAME"), "no name");
    CHECK(said("/ETC/PASSWD LINE 7: BAD NUMBER"), "a uid of all ones");
    CHECK(!said("LINE 9"), "a duplicate name is no error");
    CHECK(said("/ETC/PASSWD LINE 10: BAD NUMBER"), "a uid that overflows");
    CHECK(said("/ETC/PASSWD LINE 11: LINE TOO LONG"), "a line over 255 characters");
    CHECK(said("/ETC/GROUP LINE 2: TOO FEW FIELDS"), "a group line");
    CHECK(said("/ETC/GROUP LINE 3: BAD NUMBER"), "a group with a bad gid");
    CHECK(ufsd_idn_user(t, "EIGHT", &uid, &gid, grp, 4U, &ng) && uid == 4294967294U, "the largest uid");
    CHECK(ufsd_idn_user(t, "TWELVE", &uid, &gid, grp, 4U, &ng) && uid == 12U && ng == 1U
          && grp[0] == 3U, "a line with CR LF is read, and its membership");
    CHECK(ufsd_idn_user(t, "THIRTEEN", &uid, &gid, grp, 4U, &ng) && uid == 13U, "a last line without a line end");
    CHECK(!ufsd_idn_user(t, "TWO", &uid, &gid, grp, 4U, &ng), "a skipped line has no user");
    ufsd_idn_free(t);
}

static void
test_limits(void)
{
    static char  pw[TEXT_MAX];
    static char  gr[TEXT_MAX];
    UFSD_IDINFO  info;
    UFSD_IDTAB  *t;
    unsigned     i, n, m;
    unsigned     uid, gid, grp[UFSD_ID_MAXGRP], ng;
    char         member[16];

    printf("=== the limits\n");
    n = 0;
    for (i = 0; i < 1030U; i++)
        n += (unsigned)snprintf(pw + n, sizeof pw - n, "u%u:x:%u:%u\n", i, 1000U + i, 100U + (i % 7U));
    pw[n] = '\0';
    /* 256 groups of two members in the first 8 users: a membership each,
    ** and one group holding 20 users */
    m = 0;
    for (i = 0; i < 300U; i++) {
        m += (unsigned)snprintf(gr + m, sizeof gr - m, "g%u:x:%u:u%u,u%u\n", i, 200U + i, i % 8U, (i + 1U) % 8U);
    }
    gr[m] = '\0';
    files(pw, gr);
    t = load(&info);
    CHECK(t != NULL, "there is a table");
    CHECK_EQ(info.users, 1024U, "1,024 users");
    CHECK_EQ(info.groups, 256U, "256 groups");
    CHECK_EQ(info.members, 512U, "two memberships each");
    CHECK_EQ(messages("UFSD178W"), 6U + 44U, "6 users and 44 groups over the limit are said");
    CHECK(said("/ETC/PASSWD LINE 1025: TABLE FULL") && said("/ETC/GROUP LINE 257: TABLE FULL"),
          "the limits are named");
    CHECK(ufsd_idn_user(t, "U1023", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng) && uid == 2023U, "the 1,024th user");
    CHECK(!ufsd_idn_user(t, "U1024", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng), "the 1,025th is not there");
    CHECK(info.bytes <= 33808U, "the table is not larger than the plan allows");
    ufsd_idn_free(t);

    printf("=== 4,094 memberships, and 16 groups at most for a user\n");
    n = 0;
    for (i = 0; i < 40U; i++)
        n += (unsigned)snprintf(pw + n, sizeof pw - n, "m%u:x:%u:1\n", i, 5000U + i);
    pw[n] = '\0';
    m = 0;
    for (i = 0; i < 100U; i++) {
        unsigned k;

        m += (unsigned)snprintf(gr + m, sizeof gr - m, "h%u:x:%u:", i, 300U + i);
        for (k = 0; k < 41U; k++) {
            snprintf(member, sizeof member, "m%u", (k * 7U + i) % 40U);
            m += (unsigned)snprintf(gr + m, sizeof gr - m, "%s%s", k ? "," : "", member);
        }
        m += (unsigned)snprintf(gr + m, sizeof gr - m, "\n");
    }
    gr[m] = '\0';
    files(pw, gr);
    t = load(&info);
    CHECK(t != NULL, "there is a table");
    CHECK_EQ(info.members, UFSD_ID_MAXMEMB, "4,094 memberships are kept");
    CHECK(said("TOO MANY MEMBERSHIPS"), "the rest is said");
    CHECK(ufsd_idn_user(t, "M3", &uid, &gid, grp, UFSD_ID_MAXGRP, &ng) && ng == UFSD_ID_MAXGRP,
          "a user in more than 16 groups gets 16");
    ufsd_idn_free(t);
}

static void
test_refresh(void)
{
    UFSD_IDINFO  info;
    UFSD_IDTAB  *t, *t2;
    unsigned     uid, gid, grp[4], ng;

    printf("=== an edited file gives a new table\n");
    files("a:x:5:6\n", "");
    g_open[1] = UFSD_RC_NOFILE;
    t = load(&info);
    CHECK(ufsd_idn_user(t, "A", &uid, &gid, grp, 4U, &ng) && uid == 5U, "before");
    files("a:x:15:6\nb:x:7:7\n", "");
    g_open[1] = UFSD_RC_NOFILE;
    t2 = load(&info);
    CHECK(ufsd_idn_user(t2, "A", &uid, &gid, grp, 4U, &ng) && uid == 15U, "after: the new uid");
    CHECK(ufsd_idn_user(t2, "B", &uid, &gid, grp, 4U, &ng) && uid == 7U, "and the new user");
    CHECK(ufsd_idn_user(t, "A", &uid, &gid, grp, 4U, &ng) && uid == 5U, "the old table was not touched");
    ufsd_idn_free(t);
    ufsd_idn_free(t2);
}

int
main(void)
{
    test_map();
    test_missing();
    test_malformed();
    test_limits();
    test_refresh();
    return mbt_test_summary("TSTUFSID");
}
