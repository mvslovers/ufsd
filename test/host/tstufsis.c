/* TSTUFSIS.C - the identity of a session (plan-2.0 C.3, #288)
**
** Host-only.  src/ufsd#ids.c and src/ufsd#idn.c are included whole, the
** table is read from memory, so the real mapping runs.  What is checked:
**
**   an unauthorized caller is the user id the routine stamped, mapped
**   through /etc/passwd and /etc/group; without a stamp, or with a user id
**   that has no entry, it is nobody (65534); the owner name is the user id
**   either way
**   an authorized caller is nobody until it calls SETUSER, whatever user id
**   is in the request
**   SETUSER from an unauthorized caller is refused with UFSD_RC_PERM and
**   changes nothing; from an authorized one it maps a user id (and a group
**   name) through the files, or takes the numbers it is given; every
**   malformed form is INVALID and changes nothing
**   GETUSER answers the layout libufs reads
**   a table read again is what the next open gets; a session that is open
**   keeps its own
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
#include "../../src/ufsd#ids.c"

static char     g_text[2][4096];
static unsigned g_len[2];
static int      g_open[2];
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

static int
src_read(void *ctx, char *buf, unsigned max)
{
    unsigned n = g_len[g_cur] - g_pos;

    (void)ctx;
    if (n > max) n = max;
    memcpy(buf, g_text[g_cur] + g_pos, n);
    g_pos += n;
    return (int)n;
}

static void
src_close(void *ctx)
{
    (void)ctx;
}

void
wtof(const char *fmt, ...)
{
    (void)fmt;
}

static UFSD_STC     g_stc;
static UFSD_SESSION g_sess[4];

static void
files(const char *passwd, const char *group)
{
    UFSD_IDSRC  src = { NULL, src_open, src_read, src_close };
    UFSD_IDINFO info;
    UFSD_IDTAB *t = NULL;

    g_len[0] = (unsigned)strlen(passwd);
    g_len[1] = (unsigned)strlen(group);
    memcpy(g_text[0], passwd, g_len[0]);
    memcpy(g_text[1], group, g_len[1]);
    g_open[0] = g_open[1] = 0;
    CHECK_EQ(ufsd_idn_load(&src, &t, &info), UFSD_RC_OK, "the files load");
    ufsd_idn_free(g_stc.idtab);
    g_stc.idtab = t;
}

static void
request(UFSREQ *req, const char *user, unsigned flags)
{
    memset(req, 0, sizeof *req);
    memcpy(req->eye, "UFSREQ__", 8);
    memset(req->client_user, 0, sizeof req->client_user);
    if (user != NULL) {
        memset(req->client_user, ' ', sizeof req->client_user);
        memcpy(req->client_user, user, strlen(user));
    }
    req->client_flags = flags;
}

static void
setuser_names(UFSREQ *req, const char *user, const char *group)
{
    req->func = UFSREQ_SETUSER;
    memset(req->data, 0, sizeof req->data);
    memcpy(req->data, user, strlen(user));
    if (group != NULL) memcpy(req->data + 9, group, strlen(group));
    req->data_len = 18U;
}

static void
setuser_ids(UFSREQ *req, const char *user, const char *group, unsigned uid,
            unsigned gid, unsigned n, const unsigned *groups)
{
    unsigned short ng = (unsigned short)n;

    setuser_names(req, user, group);
    memcpy(req->data + 18, &uid, 4);
    memcpy(req->data + 22, &gid, 4);
    memcpy(req->data + 26, &ng, 2);
    if (n) memcpy(req->data + 30, groups, n * 4U);
    req->data_len = 30U + 4U * n;
}

static int
has_group(const UFSD_SESSION *s, unsigned g)
{
    unsigned i;

    for (i = 0; i < s->ngroups; i++)
        if (s->groups[i] == g) return 1;
    return 0;
}

static void
test_open(void)
{
    UFSREQ req;

    printf("=== an unauthorized caller is the user id of its ACEE\n");
    files("root:x:0:0:::\nibmuser:x:1000:100:::\nherc01:x:1001:100:::\n"
          "nobody:x:65534:65534:::\n",
          "root:x:0:\nusers:x:100:ibmuser,herc01\nstaff:x:50:ibmuser\n"
          "wheel:x:10:ibmuser\n");

    request(&req, "IBMUSER", 0U);
    ufsd_ident_open(&g_stc, &g_sess[0], &req);
    CHECK_EQ(g_sess[0].uid, 1000U, "uid from /etc/passwd");
    CHECK_EQ(g_sess[0].gid, 100U, "gid");
    CHECK_EQ(g_sess[0].ngroups, 2U, "staff and wheel");
    CHECK(has_group(&g_sess[0], 50U) && has_group(&g_sess[0], 10U), "which they are");
    CHECK_EQ(g_sess[0].idsrc, (unsigned char)UFSD_ID_SRC_ACEE, "it came from the ACEE");
    CHECK(strcmp(g_sess[0].owner, "IBMUSER") == 0, "owner is the user id");
    CHECK(g_sess[0].group[0] == '\0', "no group name: the session has the user id and the ids");

    request(&req, "STRANGER", 0U);
    ufsd_ident_open(&g_stc, &g_sess[1], &req);
    CHECK(g_sess[1].uid == UFSD_ID_NOBODY && g_sess[1].gid == UFSD_ID_NOBODY
          && g_sess[1].ngroups == 0U, "a user id with no entry is nobody");
    CHECK_EQ(g_sess[1].idsrc, (unsigned char)UFSD_ID_SRC_NOBODY, "and says so");
    CHECK(strcmp(g_sess[1].owner, "STRANGER") == 0 && g_sess[1].group[0] == '\0',
          "its owner name is still the user id of the ACEE");

    request(&req, NULL, 0U);
    ufsd_ident_open(&g_stc, &g_sess[2], &req);
    CHECK(g_sess[2].uid == UFSD_ID_NOBODY && g_sess[2].owner[0] == '\0'
          && g_sess[2].group[0] == '\0', "no ACEE: nobody, no owner name");

    printf("=== an authorized caller is nobody until it sets the user\n");
    request(&req, "IBMUSER", UFSREQ_CF_AUTH);
    ufsd_ident_open(&g_stc, &g_sess[3], &req);
    CHECK(g_sess[3].uid == UFSD_ID_NOBODY && g_sess[3].owner[0] == '\0',
          "the user id in the request is not used");

    printf("=== no table at all\n");
    {
        UFSD_STC none;

        memset(&none, 0, sizeof none);
        request(&req, "IBMUSER", 0U);
        ufsd_ident_open(&none, &g_sess[3], &req);
        CHECK(g_sess[3].uid == UFSD_ID_NOBODY && strcmp(g_sess[3].owner, "IBMUSER") == 0,
              "nobody, and the owner name stays");
    }
    ufsd_ident_open(&g_stc, &g_sess[3], NULL);
    CHECK(g_sess[3].uid == UFSD_ID_NOBODY, "no request: nobody");
}

static void
test_setuser(void)
{
    UFSREQ req;
    unsigned groups[3] = { 7U, 8U, 9U };
    unsigned i;

    printf("=== SETUSER: only an authorized caller\n");
    request(&req, "IBMUSER", 0U);
    ufsd_ident_open(&g_stc, &g_sess[0], &req);
    setuser_names(&req, "ROOT", NULL);
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[0], &req), UFSD_RC_PERM,
             "an unauthorized caller: EPERM");
    CHECK(g_sess[0].uid == 1000U && strcmp(g_sess[0].owner, "IBMUSER") == 0
          && g_sess[0].idsrc == UFSD_ID_SRC_ACEE, "nothing changed");
    setuser_ids(&req, "ROOT", NULL, 0U, 0U, 0U, NULL);
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[0], &req), UFSD_RC_PERM,
             "also with numbers");
    CHECK_EQ(g_sess[0].uid, 1000U, "still IBMUSER");

    printf("=== SETUSER by name, by an authorized caller\n");
    request(&req, NULL, UFSREQ_CF_AUTH);
    setuser_names(&req, "HERC01", NULL);
    req.client_flags = UFSREQ_CF_AUTH;
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_OK, "the user is set");
    CHECK(g_sess[3].uid == 1001U && g_sess[3].gid == 100U && g_sess[3].ngroups == 0U
          && strcmp(g_sess[3].owner, "HERC01") == 0, "mapped through the files");
    CHECK(g_sess[3].group[0] == '\0', "no group name was given");
    CHECK_EQ(g_sess[3].idsrc, (unsigned char)UFSD_ID_SRC_SETUSER, "set by SETUSER");

    setuser_names(&req, "IBMUSER", "STAFF");
    req.client_flags = UFSREQ_CF_AUTH;
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_OK, "with a group");
    CHECK(g_sess[3].uid == 1000U && g_sess[3].gid == 100U && strcmp(g_sess[3].group, "STAFF") == 0,
          "the group name is kept as given, the gid is the one of /etc/passwd");
    CHECK(has_group(&g_sess[3], 10U) && has_group(&g_sess[3], 50U),
          "and the groups the user is a member of (wheel and staff)");

    setuser_names(&req, "STRANGER", "SYS1");
    req.client_flags = UFSREQ_CF_AUTH;
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_OK, "an unknown user");
    CHECK(g_sess[3].uid == UFSD_ID_NOBODY && strcmp(g_sess[3].owner, "STRANGER") == 0
          && strcmp(g_sess[3].group, "SYS1") == 0, "is nobody with the names it gave");

    printf("=== SETUSER with numbers\n");
    setuser_ids(&req, "FTPUSER", "FTP", 4242U, 4243U, 3U, groups);
    req.client_flags = UFSREQ_CF_AUTH;
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_OK, "numbers taken as given");
    CHECK(g_sess[3].uid == 4242U && g_sess[3].gid == 4243U && g_sess[3].ngroups == 3U
          && g_sess[3].groups[0] == 7U && g_sess[3].groups[2] == 9U, "all of them");
    CHECK(strcmp(g_sess[3].owner, "FTPUSER") == 0 && strcmp(g_sess[3].group, "FTP") == 0,
          "and the names");

    printf("=== a malformed SETUSER changes nothing\n");
    setuser_ids(&req, "X", NULL, 1U, 1U, 0U, NULL);
    req.client_flags = UFSREQ_CF_AUTH;
    req.data_len = 17U;
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_INVALID, "17 bytes");
    req.data_len = 20U;
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_INVALID, "20 bytes");
    req.data_len = 34U;     /* says 0 groups, has 4 more bytes */
    CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_INVALID, "length and count disagree");
    {
        unsigned many[17];

        for (i = 0; i < 17U; i++) many[i] = i;
        setuser_ids(&req, "X", NULL, 1U, 1U, 17U, many);
        req.client_flags = UFSREQ_CF_AUTH;
        CHECK_EQ(ufsd_ident_setuser(&g_stc, &g_sess[3], &req), UFSD_RC_INVALID, "17 groups");
    }
    CHECK(g_sess[3].uid == 4242U && strcmp(g_sess[3].owner, "FTPUSER") == 0, "nothing changed");
}

static void
test_getuser(void)
{
    UFSD_SESSION s;
    unsigned     u, g;
    char         run[UFSD_GETUSER_RLEN];

    printf("=== GETUSER answers the run of the session from uid to group\n");
    memset(&s, 0, sizeof s);
    s.uid = 11U; s.gid = 12U; s.ngroups = 2U; s.idsrc = UFSD_ID_SRC_SETUSER;
    s.groups[0] = 21U; s.groups[1] = 22U;
    strcpy(s.owner, "OWNER");
    strcpy(s.group, "GROUP");
    {
        const char *w;

        w = (const char *)&s + offsetof(UFSD_SESSION, uid);  /* what que.c sends */

        CHECK_EQ(UFSD_GETUSER_RLEN, 92U, "92 bytes");
        memcpy(&u, w, 4); memcpy(&g, w + 4, 4);
        CHECK(u == 11U && g == 12U, "uid and gid at 0 and 4");
        memcpy(&u, w + 8, 4); memcpy(&g, w + 12, 4);
        CHECK(u == 21U && g == 22U, "the groups at 8");
        CHECK(w[72] == 2 && w[73] == UFSD_ID_SRC_SETUSER, "the count at 72, the source at 73");
        memcpy(run, w, UFSD_GETUSER_RLEN);
        CHECK(strcmp(run + 74, "OWNER") == 0 && strcmp(run + 83, "GROUP") == 0,
              "the names at 74 and 83");
    }
}

static void
test_refresh(void)
{
    UFSREQ req;

    printf("=== a new table: the next open gets it, an open session keeps its own\n");
    memset(g_sess, 0, sizeof g_sess);
    files("ibmuser:x:1000:100\nherc01:x:1001:100\n", "users:x:100:ibmuser\n");

    request(&req, "IBMUSER", 0U);
    ufsd_ident_open(&g_stc, &g_sess[0], &req);
    CHECK_EQ(g_sess[0].uid, 1000U, "before");

    files("ibmuser:x:2000:100\n", "users:x:100:\nops:x:300:ibmuser\n");
    CHECK_EQ(g_sess[0].uid, 1000U, "the open session keeps what it was given");
    ufsd_ident_open(&g_stc, &g_sess[1], &req);
    CHECK(g_sess[1].uid == 2000U && has_group(&g_sess[1], 300U), "the next open: the new uid and group");
    request(&req, "HERC01", 0U);
    ufsd_ident_open(&g_stc, &g_sess[2], &req);
    CHECK(g_sess[2].uid == UFSD_ID_NOBODY && strcmp(g_sess[2].owner, "HERC01") == 0,
          "a user taken out of the file is nobody at the next open");
}

int
main(void)
{
    test_open();
    test_setuser();
    test_getuser();
    test_refresh();
    ufsd_idn_free(g_stc.idtab);
    return mbt_test_summary("TSTUFSIS");
}
