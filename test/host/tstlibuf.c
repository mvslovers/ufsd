/* TSTLIBUF.C - libufs client library, driven through a stubbed SVC transport
**
** Host-only: builds client/libufs.c unchanged and satisfies the one MVS
** step it makes, libufs_transport() (find UFSD, issue the SVC), with the
** function below.  Every request libufs issues lands in that stub, which
** records it and then answers from a script -- so a failure that needs a
** live server on a live MVS (no server, the routine refusing, the server
** answering short) is a line in a test instead.
**
** The stub can reproduce, per call:
**
**   transport failure   libufs_transport() returns -1, nothing else is touched
**                       (no SSCT, an anchor of another layout, not active)
**   routine refusal     R15 != 0 of the SVC routine, the UFSCALL left exactly
**                       as the client built it (what asm/ufsdsvc.asm does on its
**                       early returns)
**   server error        0, ufscall.rc != 0
**   short / no answer   0, rc = 0, data_len smaller than the caller
**                       needs -- or the response area not written at all
**
** The script and the request log are file statics: this is a test, not an
** AC(1) module.  libufs.c itself gains none.
**
** libufs turns a refusal with an unwritten response into the routine's
** code as the request's rc (test_error_propagation).
**
** Add a case: script the answers with the s_*() helpers, call the libufs
** entry point, then check the result, EXPECT_CALLS() and g_seen[].
*/

#include <mbtcheck.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include <mvs/subsys.h>

/* Any non-zero value scripts a transport failure: libufs_transport() returns
** -1 for all of them, and libufs cannot tell them apart. */
#define TR_DOWN  1

/* ============================================================
** The stub transport
** ============================================================ */

#define MAXSTEP 24

typedef struct step {
    int      r15;                       /* non-zero: no server, return -1   */
    int      retn;                      /* the routine's R15 (a refusal)    */
    int      answer;                    /* 0: leave the UFSCALL untouched   */
    int      rc;                        /* ufscall.rc                       */
    unsigned data_len;                  /* ufscall.data_len                 */
    char     data[UFSREQ_MAX_INLINE];   /* ufscall.data                     */
    unsigned buf_n;                     /* bytes the routine stores in buf_ptr */
    char     buf[LIBUFS_GETC_BUFSZ];
} STEP;

typedef struct seen {
    unsigned func;
    unsigned token;
    unsigned data_len;
    char     data[UFSREQ_MAX_INLINE];
    void    *buf_ptr;
    unsigned buf_len;
} SEEN;

static STEP     g_script[MAXSTEP];
static unsigned g_nstep;                /* scripted answers                 */
static SEEN     g_seen[MAXSTEP];
static unsigned g_ncall;                /* requests libufs issued           */
static unsigned g_overrun;              /* requests with no scripted answer */
static unsigned g_badcall;              /* malformed UFSCALL                */

int
libufs_transport(UFSCALL *u)
{
    const STEP *st;
    SEEN    *sn;
    unsigned n;

    if (!u) {
        g_badcall++;
        return -1;
    }
    /* what the SVC routine checks before it takes the request */
    if (memcmp(u->eye, UFSCALL_EYE, 4) != 0
        || u->data_len > UFSREQ_MAX_INLINE
        || u->buf_len > 4096U)
        g_badcall++;

    n = g_ncall++;
    if (n < MAXSTEP) {
        sn = &g_seen[n];
        sn->func     = u->func;
        sn->token    = u->token;
        sn->data_len = u->data_len;
        memcpy(sn->data, u->data, sizeof(sn->data));
        sn->buf_ptr  = u->buf_ptr;
        sn->buf_len  = u->buf_len;
    }
    if (n >= g_nstep || n >= MAXSTEP) {
        g_overrun++;
        return -1;
    }

    st = &g_script[n];
    if (st->r15 != 0) return -1;
    if (st->retn != 0) return st->retn;

    if (st->answer) {
        u->rc        = st->rc;
        u->errno_val = 0;
        u->data_len  = st->data_len;
        if (u->data_len > sizeof(u->data)) u->data_len = sizeof(u->data);
        memcpy(u->data, st->data, u->data_len);
    }
    if (st->buf_n > 0 && u->buf_ptr != NULL) {
        unsigned n = st->buf_n;

        if (n > sizeof(st->buf)) n = sizeof(st->buf);
        if (n > u->buf_len) n = u->buf_len;
        memcpy(u->buf_ptr, st->buf, n);
    }
    return 0;
}

/* ============================================================
** Script helpers
** ============================================================ */

static void
begin(void)
{
    memset(g_script, 0, sizeof(g_script));
    memset(g_seen, 0, sizeof(g_seen));
    g_nstep   = 0;
    g_ncall   = 0;
    g_overrun = 0;
}

static STEP *
next_step(void)
{
    STEP *s;

    if (g_nstep >= MAXSTEP) {
        printf("  harness: script longer than MAXSTEP\n");
        g_nstep = MAXSTEP - 1;
    }
    s = &g_script[g_nstep++];
    memset(s, 0, sizeof(*s));
    return s;
}

static void
put_u32(char *p, unsigned v)
{
    memcpy(p, &v, sizeof(v));
}

static unsigned
get_u32(const char *p)
{
    unsigned v;
    memcpy(&v, p, sizeof(v));
    return v;
}

/* No server to reach: libufs_transport() returns -1 */
static void
s_transport(int r15)
{
    STEP *s = next_step();
    s->r15 = r15;
}

/* The routine refuses (R15 != 0) and never fills in the response -- the
** UFSCALL stays as the client left it. */
static void
s_refused(int retn)
{
    STEP *s = next_step();
    s->retn = retn;
}

/* The request is accepted and the response area is never written. */
static void
s_silent(void)
{
    (void)next_step();
}

/* The server answers rc != 0 with an empty response. */
static void
s_rc(int rc)
{
    STEP *s = next_step();
    s->answer = 1;
    s->rc     = rc;
}

/* rc 0 with data_len bytes of response, all 0xEE. */
static STEP *
s_resp(unsigned len)
{
    STEP *s = next_step();
    s->answer   = 1;
    s->data_len = len;
    memset(s->data, 0xEE, len);
    return s;
}

/* rc 0, a single unsigned in data[0..3]. */
static void
s_ok_u32(unsigned v)
{
    STEP *s = s_resp(4U);
    put_u32(s->data, v);
}

/* rc 0, the FREAD answer: count in data[0..3], bytes after it. */
static void
s_read_inline(const char *bytes, unsigned n)
{
    STEP *s = s_resp(4U + n);
    put_u32(s->data, n);
    memcpy(s->data + 4, bytes, n);
}

/* rc 0, the FREAD answer on the 4K path: count in data[0..3], the bytes
** stored through buf_ptr as the routine does. */
static void
s_read_buf(const char *bytes, unsigned n)
{
    STEP *s = s_resp(4U);
    put_u32(s->data, n);
    s->buf_n = n;
    memcpy(s->buf, bytes, n);
}

/* One DIRREAD / STAT response (UFSD_DIRREAD_RLEN bytes). */
static void
s_dirent(unsigned ino, unsigned size, unsigned short mode, const char *name)
{
    STEP *s = s_resp(UFSD_DIRREAD_RLEN);
    unsigned short nlink = 2;

    memset(s->data, 0, UFSD_DIRREAD_RLEN);
    put_u32(s->data, ino);
    put_u32(s->data + 4, size);
    memcpy(s->data + 8, &mode, sizeof(mode));
    memcpy(s->data + 10, &nlink, sizeof(nlink));
    strcpy(s->data + 12, name);
    strcpy(s->data + 80, "IBMUSER");
    strcpy(s->data + 89, "SYS1");
}

#define EXPECT_CALLS(n, msg)                                              \
    do {                                                                  \
        CHECK_EQ(g_ncall, (n), msg ": requests issued");                  \
        CHECK_EQ(g_overrun, 0, msg ": no request without a scripted answer"); \
    } while (0)

/* ============================================================
** Handles to run cases against
** ============================================================ */

#define TOKEN 0x00C0FFEEU

static UFS *
new_session(void)
{
    UFS *ufs;

    begin();
    s_ok_u32(TOKEN);
    ufs = ufsnew();
    CHECK(ufs != NULL && ufs->token == TOKEN, "fixture: session opens");
    begin();
    return ufs;
}

static UFSFILE *
open_file(UFS *ufs, const char *mode)
{
    UFSFILE *fp;

    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", mode);
    CHECK(fp != NULL && fp->fd == 7, "fixture: file opens");
    begin();
    return fp;
}

static void
close_session(UFS **ufs)
{
    begin();
    s_ok_u32(0U);
    ufsfree(ufs);
    begin();
}

static void
close_file(UFSFILE **fp)
{
    begin();
    s_ok_u32(0U);
    ufs_fclose(fp);
    begin();
}

/* ============================================================
** The stub itself: each condition, asked for directly
** ============================================================ */

#define SENTINEL_RC   0x7777
#define SENTINEL_LEN  0x55U

static int
raw_call(UFSCALL *u)
{
    memset(u, 0, sizeof(*u));
    memcpy(u->eye, UFSCALL_EYE, 4);
    u->func     = UFSREQ_PING;
    u->rc       = SENTINEL_RC;
    u->data_len = SENTINEL_LEN;
    memset(u->data, 0x5A, sizeof(u->data));

    return libufs_transport(u);
}

static void
test_stub_conditions(void)
{
    UFSCALL u;
    int     r;

    printf("\n--- stub: the conditions ---\n");

    begin();
    s_transport(TR_DOWN);
    r = raw_call(&u);
    CHECK_EQ(r, -1, "transport failure: -1");
    CHECK(u.rc == SENTINEL_RC && u.data_len == SENTINEL_LEN
          && (unsigned char)u.data[0] == 0x5A,
          "transport failure: UFSCALL untouched");

    begin();
    s_refused(UFSD_RC_CORRUPT);
    r = raw_call(&u);
    CHECK_EQ(r, UFSD_RC_CORRUPT, "routine refusal: R15 is the code");
    CHECK(u.rc == SENTINEL_RC && u.data_len == SENTINEL_LEN,
          "routine refusal: UFSCALL untouched");

    begin();
    s_rc(UFSD_RC_NOFILE);
    r = raw_call(&u);
    CHECK_EQ(r, 0, "server error: R15 is 0");
    CHECK_EQ(u.rc, UFSD_RC_NOFILE, "server error: ufscall.rc set");
    CHECK_EQ(u.data_len, 0, "server error: empty response");

    begin();
    s_resp(2U);
    r = raw_call(&u);
    CHECK(r == 0 && u.rc == 0, "short response: rc 0");
    CHECK_EQ(u.data_len, 2, "short response: data_len is what was scripted");

    begin();
    s_silent();
    r = raw_call(&u);
    CHECK_EQ(r, 0, "no answer: R15 0");
    CHECK(u.rc == SENTINEL_RC && u.data_len == SENTINEL_LEN,
          "no answer: response area never written");

    begin();
    r = raw_call(&u);
    CHECK_EQ(r, -1, "unscripted request: a hard failure");
    CHECK_EQ(g_overrun, 1, "unscripted request: counted");
    begin();
}

/* ============================================================
** Requests as libufs puts them on the wire
** ============================================================ */

static void
test_wire(void)
{
    UFS     *ufs;
    UFSFILE *fp;
    char     buf[512];
    char     src[512];

    printf("\n--- wire: what libufs sends ---\n");

    begin();
    s_ok_u32(TOKEN);
    ufs = ufsnew();
    EXPECT_CALLS(1, "ufsnew");
    CHECK(ufs != NULL, "ufsnew: session returned");
    CHECK_EQ(g_seen[0].func, UFSREQ_SESS_OPEN, "ufsnew: SESS_OPEN");
    CHECK_EQ(g_seen[0].token, 0, "ufsnew: no token yet");
    CHECK_EQ(g_seen[0].data_len, 0, "ufsnew: no parameters");
    if (!ufs) return;
    CHECK_EQ(ufs->token, TOKEN, "ufsnew: token from the response");
    CHECK(memcmp(ufs->eye, "LIBUFSUFS", 8) == 0, "ufsnew: eye catcher");
    CHECK_EQ(ufs->last_rc, UFSD_RC_OK, "ufsnew: last_rc clear");
    CHECK(strcmp(ufs->cwd.path, "/") == 0, "ufsnew: cwd is /");

    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_mkdir(ufs, "/work/x"), UFSD_RC_OK, "mkdir: ok");
    EXPECT_CALLS(1, "mkdir");
    CHECK_EQ(g_seen[0].func, UFSREQ_MKDIR, "mkdir: MKDIR");
    CHECK_EQ(g_seen[0].token, TOKEN, "mkdir: session token");
    CHECK_EQ(g_seen[0].data_len, sizeof("/work/x"), "mkdir: path length + NUL");
    CHECK(strcmp(g_seen[0].data, "/work/x") == 0, "mkdir: path in data[]");

    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "rb");
    EXPECT_CALLS(1, "fopen r");
    CHECK_EQ(g_seen[0].func, UFSREQ_FOPEN, "fopen: FOPEN");
    CHECK_EQ(get_u32(g_seen[0].data), UFSD_OPEN_READ, "fopen rb: read mode");
    CHECK(strcmp(g_seen[0].data + 4, "/f") == 0, "fopen: path after the mode");
    CHECK_EQ(g_seen[0].data_len, 4 + 3, "fopen: mode + path + NUL");
    close_file(&fp);

    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "w");
    CHECK_EQ(get_u32(g_seen[0].data), UFSD_OPEN_WRITE, "fopen w: write mode");
    begin();
    if (!fp) return;

    memset(src, 'x', sizeof(src));
    begin();
    s_ok_u32(10U);
    CHECK_EQ(ufs_fwrite(src, 1, 10, fp), 10, "fwrite 10: all written");
    EXPECT_CALLS(1, "fwrite 10");
    CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "fwrite: FWRITE");
    CHECK_EQ(get_u32(g_seen[0].data), 7, "fwrite: fd");
    CHECK_EQ(get_u32(g_seen[0].data + 4), 10, "fwrite: count");
    CHECK_EQ(g_seen[0].data_len, 8 + 10, "fwrite inline: header + bytes");
    CHECK(g_seen[0].buf_ptr == NULL, "fwrite inline: no buffer pointer");
    CHECK(memcmp(g_seen[0].data + 8, src, 10) == 0, "fwrite inline: bytes");

    begin();
    s_ok_u32(300U);
    CHECK_EQ(ufs_fwrite(src, 1, 300, fp), 300, "fwrite 300: all written");
    EXPECT_CALLS(1, "fwrite 300");
    CHECK_EQ(g_seen[0].data_len, 8, "fwrite 4K path: header only");
    CHECK(g_seen[0].buf_ptr == (void *)src, "fwrite 4K path: caller's buffer");
    CHECK_EQ(g_seen[0].buf_len, 300, "fwrite 4K path: buffer length");
    close_file(&fp);

    fp = open_file(ufs, "r");
    if (!fp) return;
    begin();
    s_read_inline("0123456789", 10U);
    CHECK_EQ(ufs_fread(buf, 1, 10, fp), 10, "fread 10: ten bytes");
    EXPECT_CALLS(1, "fread 10");
    CHECK_EQ(g_seen[0].func, UFSREQ_FREAD, "fread: FREAD");
    CHECK_EQ(get_u32(g_seen[0].data), 7, "fread: fd");
    CHECK_EQ(get_u32(g_seen[0].data + 4), 10, "fread: count");
    CHECK(g_seen[0].buf_ptr == NULL, "fread inline: no buffer pointer");
    CHECK(memcmp(buf, "0123456789", 10) == 0, "fread inline: bytes copied");

    begin();
    memset(src, 'q', sizeof(src));
    s_read_buf(src, 300U);
    memset(buf, 0, sizeof(buf));
    CHECK_EQ(ufs_fread(buf, 1, 300, fp), 300, "fread 300: all bytes");
    EXPECT_CALLS(1, "fread 300");
    CHECK(g_seen[0].buf_ptr == (void *)buf, "fread 4K path: caller's buffer");
    CHECK_EQ(g_seen[0].buf_len, 300, "fread 4K path: buffer length");
    CHECK(memcmp(buf, src, 300) == 0, "fread 4K path: bytes stored by the routine");
    close_file(&fp);

    begin();
    s_ok_u32(0U);
    ufsfree(&ufs);
    EXPECT_CALLS(1, "ufsfree");
    CHECK_EQ(g_seen[0].func, UFSREQ_SESS_CLOSE, "ufsfree: SESS_CLOSE");
    CHECK_EQ(g_seen[0].token, TOKEN, "ufsfree: session token");
    CHECK(ufs == NULL, "ufsfree: handle cleared");
}

/* ============================================================
** The permission requests and the bits of what is created (#289)
** ============================================================ */

static void
test_permissions(void)
{
    UFS     *ufs;
    UFSFILE *fp;
    char     path[300];

    printf("\n--- wire: CHMOD, CHOWN and the permission bits of new objects ---\n");

    begin();
    s_ok_u32(TOKEN);
    ufs = ufsnew();
    if (!ufs) { CHECK(0, "perm: session"); return; }

    /* Until ufs_set_create_perm is called, nothing about the bits is sent. */
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "mkdir before the setter: ok");
    CHECK_EQ(g_seen[0].data_len, sizeof("/d"), "mkdir before the setter: the path only");
    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "w");
    CHECK_EQ(get_u32(g_seen[0].data), UFSD_OPEN_WRITE, "fopen before the setter: no bits in the mode");
    close_file(&fp);

    /* CHMOD: the bits, then the path */
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_chmod(ufs, "/f", 04755), UFSD_RC_OK, "chmod: ok");
    EXPECT_CALLS(1, "chmod");
    CHECK_EQ(g_seen[0].func, UFSREQ_CHMOD, "chmod: CHMOD");
    CHECK_EQ(g_seen[0].token, TOKEN, "chmod: session token");
    CHECK_EQ(get_u32(g_seen[0].data), 04755U, "chmod: the bits");
    CHECK(strcmp(g_seen[0].data + 4, "/f") == 0, "chmod: the path after the bits");
    CHECK_EQ(g_seen[0].data_len, 4 + 3, "chmod: bits + path + NUL");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_OK, "chmod: last_rc");
    begin();
    s_rc(UFSD_RC_PERM);
    CHECK_EQ(ufs_chmod(ufs, "/f", 0644), UFSD_RC_PERM, "chmod: the code UFSD answered");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_PERM, "chmod: stored for ufs_last_rc");
    begin();
    CHECK_EQ(ufs_chmod(ufs, "", 0644), UFSD_RC_INVALID, "chmod: empty path");
    CHECK_EQ(ufs_chmod(ufs, NULL, 0644), UFSD_RC_INVALID, "chmod: NULL path");
    memset(path, 'p', 252);
    path[252] = '\0';
    CHECK_EQ(ufs_chmod(ufs, path, 0644), UFSD_RC_INVALID, "chmod: a path the request cannot carry");
    CHECK_EQ(g_ncall, 0, "chmod: nothing was sent for those");
    path[251] = '\0';
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_chmod(ufs, path, 0644), UFSD_RC_OK, "chmod: the longest path");
    CHECK_EQ(g_seen[0].data_len, 256U, "chmod: it fills the request");

    /* CHOWN: uid, gid, then the path */
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_chown(ufs, "/f", 1000U, UFS_NOID), UFSD_RC_OK, "chown: ok");
    EXPECT_CALLS(1, "chown");
    CHECK_EQ(g_seen[0].func, UFSREQ_CHOWN, "chown: CHOWN");
    CHECK_EQ(get_u32(g_seen[0].data), 1000U, "chown: the uid");
    CHECK_EQ(get_u32(g_seen[0].data + 4), 0xFFFFFFFFU, "chown: UFS_NOID leaves the gid");
    CHECK(strcmp(g_seen[0].data + 8, "/f") == 0, "chown: the path after the two ids");
    CHECK_EQ(g_seen[0].data_len, 8 + 3, "chown: two ids + path + NUL");
    begin();
    s_rc(UFSD_RC_PERM);
    CHECK_EQ(ufs_chown(ufs, "/f", 0, 0), UFSD_RC_PERM, "chown: the code UFSD answered");
    begin();
    CHECK_EQ(ufs_chown(ufs, "", 0, 0), UFSD_RC_INVALID, "chown: empty path");
    path[248] = '\0';
    CHECK_EQ(ufs_chown(ufs, path, 0, 0), UFSD_RC_INVALID,
             "chown: 248 characters and the ids do not fit");
    CHECK_EQ(g_ncall, 0, "chown: nothing was sent for those");

    /* The setter makes the bits part of every create */
    CHECK_EQ(ufs_set_create_perm(ufs, 04750), 0755U, "setter: the old value is 0755");
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "mkdir after the setter: ok");
    CHECK_EQ(g_seen[0].data_len, sizeof("/d") + 4U, "mkdir after the setter: path, NUL and a word");
    CHECK(strcmp(g_seen[0].data, "/d") == 0, "mkdir after the setter: the path first");
    CHECK_EQ(get_u32(g_seen[0].data + 3), 04750U, "mkdir after the setter: the bits");
    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "w");
    CHECK_EQ(get_u32(g_seen[0].data) & 0xFFU, UFSD_OPEN_WRITE, "fopen after the setter: write mode");
    CHECK(get_u32(g_seen[0].data) & UFSD_OPEN_PERM, "fopen after the setter: the flag that says the bits follow");
    CHECK_EQ((get_u32(g_seen[0].data) >> UFSD_OPEN_PERM_SHIFT) & 07777U, 04750U, "fopen after the setter: the bits");
    CHECK(strcmp(g_seen[0].data + 4, "/f") == 0, "fopen after the setter: the path where it was");
    close_file(&fp);
    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "rb");
    CHECK_EQ(get_u32(g_seen[0].data) & 0xFFU, UFSD_OPEN_READ, "fopen rb after the setter: read mode");
    close_file(&fp);
    CHECK_EQ(ufs_set_create_perm(ufs, 0), 04750U, "setter: the old value again");
    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "w");
    CHECK_EQ((get_u32(g_seen[0].data) >> UFSD_OPEN_PERM_SHIFT) & 07777U, 0U, "fopen: bits 0 are asked for");
    CHECK(get_u32(g_seen[0].data) & UFSD_OPEN_PERM, "fopen: and that is said");
    close_file(&fp);

    /* Set and restore, as mvsMF does around one create: giving back the
    ** value the handle started with puts it back on its defaults, so the next
    ** create sends no bits (rw-r--r-- as in 1.x, not 0755). */
    CHECK_EQ(ufs_set_create_perm(ufs, 0755), 0U, "restore: the setter hands back the last value");
    CHECK_EQ(ufs_get_create_perm(ufs), 0755U, "restore: the getter says 0755");
    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "w");
    CHECK_EQ(get_u32(g_seen[0].data), UFSD_OPEN_WRITE, "restore: the next create carries no bits");
    close_file(&fp);
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "restore: mkdir");
    CHECK_EQ(g_seen[0].data_len, sizeof("/d"), "restore: the next mkdir carries no bits either");
    CHECK_EQ(ufs_set_create_perm(ufs, 0600), 0755U, "restore: set again");
    begin();
    s_ok_u32(7U);
    fp = ufs_fopen(ufs, "/f", "w");
    CHECK_EQ((get_u32(g_seen[0].data) >> UFSD_OPEN_PERM_SHIFT) & 07777U, 0600U, "restore: the second set is honoured");
    close_file(&fp);

    /* a path that leaves no room for the word */
    memset(path, 'p', 252);
    path[252] = '\0';
    begin();
    CHECK_EQ(ufs_mkdir(ufs, path), UFSD_RC_INVALID, "mkdir: a path with no room for the bits");
    CHECK_EQ(g_ncall, 0, "mkdir: and nothing sent");
}

/* ============================================================
** Transport failure: there is no server to reach
** ============================================================ */

static void
test_transport_failure(void)
{
    UFS       *ufs;
    UFSFILE   *fp;
    UFSDLIST   st;
    char       buf[64];

    printf("\n--- transport failure (no server) ---\n");

    begin();
    s_transport(TR_DOWN);
    CHECK(ufsnew() == NULL, "ufsnew: NULL when there is no server");
    EXPECT_CALLS(1, "ufsnew");

    ufs = new_session();
    if (!ufs) return;

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_mkdir(ufs, "/a"), -1, "mkdir: -1");
    CHECK_EQ(ufs_last_rc(ufs), -1, "mkdir: last_rc -1");
    EXPECT_CALLS(1, "mkdir");

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_rmdir(ufs, "/a"), -1, "rmdir: -1");
    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_remove(ufs, "/a"), -1, "remove: -1");

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_chgdir(ufs, "/a"), -1, "chgdir: -1");
    CHECK(strcmp(ufs->cwd.path, "/") == 0, "chgdir: cwd not moved");

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_setuser(ufs, "IBMUSER", "SYS1"), -1, "setuser: -1");

    begin();
    s_transport(TR_DOWN);
    CHECK(ufs_fopen(ufs, "/f", "r") == NULL, "fopen: NULL");
    CHECK_EQ(ufs_last_rc(ufs), -1, "fopen: last_rc -1");

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_stat(ufs, "/f", &st), -1, "stat: -1");
    CHECK_EQ(ufs_last_rc(ufs), -1, "stat: last_rc -1");

    begin();
    s_transport(TR_DOWN);
    CHECK(ufs_diropen(ufs, "/", "*") == NULL, "diropen: NULL");
    EXPECT_CALLS(1, "diropen");

    fp = open_file(ufs, "r");
    if (fp) {
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "fread: nothing read");
        EXPECT_CALLS(1, "fread");
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "fread: a failed handle reads nothing");
        CHECK_EQ(g_ncall, 1, "fread: the failed handle sends no further request");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_fwrite("abc", 1, 3, fp), 0, "fwrite: nothing written");
        EXPECT_CALLS(1, "fwrite");
        CHECK_EQ(ufs_fwrite("abc", 1, 3, fp), 0, "fwrite: a failed handle writes nothing");
        CHECK_EQ(g_ncall, 1, "fwrite: the failed handle sends no further request");
        CHECK_EQ(ufs_fputc('x', fp), UFS_EOF, "fputc: refused on a failed handle");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_fputs("abc", fp), 3, "fputs: buffered, no request yet");
        CHECK_EQ(g_ncall, 0, "fputs: nothing sent before the flush");
        ufs_fsync(fp);
        EXPECT_CALLS(1, "fsync");
        CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "fsync: flushes through FWRITE");
        CHECK_EQ(ufs_fputc('x', fp), UFS_EOF, "fputc after a failed flush: refused");
        close_file(&fp);
    }

    {
        UFSFILE *gone = open_file(ufs, "r");
        begin();
        s_transport(TR_DOWN);
        ufs_fclose(&gone);
        CHECK(gone == NULL, "fclose: handle freed although FCLOSE failed");
    }

    begin();
    s_transport(TR_DOWN);
    ufsfree(&ufs);
    CHECK(ufs == NULL, "ufsfree: handle freed although SESS_CLOSE failed");
}

/* ============================================================
** Routine refusal: R15 != 0, response never written
** ============================================================ */

static void
test_svc_refusal(void)
{
    UFS      *ufs;
    UFSDLIST  st;

    printf("\n--- routine refusal (R15 != 0) ---\n");

    begin();
    s_refused(UFSD_RC_CORRUPT);
    CHECK(ufsnew() == NULL, "ufsnew: NULL");
    EXPECT_CALLS(1, "ufsnew");

    ufs = new_session();
    if (!ufs) return;

    begin();
    s_refused(UFSD_RC_NOREQ);
    CHECK(ufs_diropen(ufs, "/", "*") == NULL, "diropen: NULL");
    EXPECT_CALLS(1, "diropen");

    begin();
    s_refused(UFSD_RC_CORRUPT);
    CHECK(ufs_stat(ufs, "/f", &st) != UFSD_RC_OK, "stat: not a success");

    close_session(&ufs);
}

/* ============================================================
** Server error: R15 = 0, ufscall.rc != 0
** ============================================================ */

static void
test_server_error(void)
{
    UFS      *ufs;
    UFSFILE  *fp;
    UFSDLIST  st;
    char      buf[512];
    STEP     *s;

    printf("\n--- server error (rc != 0) ---\n");

    begin();
    s_rc(UFSD_RC_NOSPACE);
    CHECK(ufsnew() == NULL, "ufsnew: NULL");

    ufs = new_session();
    if (!ufs) return;

    begin();
    s_rc(UFSD_RC_EXIST);
    CHECK_EQ(ufs_mkdir(ufs, "/a"), UFSD_RC_EXIST, "mkdir: rc passed through");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EXIST, "mkdir: last_rc");

    begin();
    s_rc(UFSD_RC_NOTEMPTY);
    CHECK_EQ(ufs_rmdir(ufs, "/a"), UFSD_RC_NOTEMPTY, "rmdir: rc passed through");

    begin();
    s_rc(UFSD_RC_NOFILE);
    CHECK_EQ(ufs_remove(ufs, "/a"), UFSD_RC_NOFILE, "remove: rc passed through");

    begin();
    s_rc(UFSD_RC_NOFILE);
    CHECK_EQ(ufs_chgdir(ufs, "/nowhere"), UFSD_RC_NOFILE, "chgdir: rc passed through");
    CHECK(strcmp(ufs->cwd.path, "/") == 0, "chgdir: cwd not moved");

    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_chgdir(ufs, "/work"), UFSD_RC_OK, "chgdir: ok");
    CHECK(strcmp(ufs->cwd.path, "/work") == 0, "chgdir: cwd mirrored on success");

    begin();
    s_rc(UFSD_RC_EACCES);
    CHECK_EQ(ufs_setuser(ufs, "IBMUSER", NULL), UFSD_RC_EACCES, "setuser: rc passed through");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EACCES, "setuser: last_rc");

    begin();
    s_rc(UFSD_RC_NOFILE);
    CHECK(ufs_fopen(ufs, "/f", "r") == NULL, "fopen: NULL");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "fopen: last_rc");

    begin();
    s_rc(UFSD_RC_NOFILE);
    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_NOFILE, "stat: rc passed through");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "stat: last_rc");

    begin();
    s_rc(UFSD_RC_NOTDIR);
    CHECK(ufs_diropen(ufs, "/f", "*") == NULL, "diropen: NULL");

    fp = open_file(ufs, "r");
    if (fp) {
        begin();
        s_rc(UFSD_RC_IO);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "fread: nothing read");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_IO, "fread: ferror is the server's rc");
        EXPECT_CALLS(1, "fread");
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "fread: failed handle reads nothing");
        CHECK_EQ(g_ncall, 1, "fread: no request after the error");
        ufs_clearerr(fp);
        CHECK_EQ(ufs_ferror(fp), 0, "clearerr: error cleared");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s = s_resp(4U);
        put_u32(s->data, 100U);
        s->rc = UFSD_RC_NOSPACE;
        memset(buf, 'z', sizeof(buf));
        CHECK_EQ(ufs_fwrite(buf, 1, 300, fp), 100,
                 "fwrite: bytes the server did write are reported");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_NOSPACE, "fwrite: ferror is the server's rc");
        EXPECT_CALLS(1, "fwrite");
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** Short response: rc 0, but less than the caller needs
** ============================================================ */

static void
test_short_response(void)
{
    UFS      *ufs;
    UFSDLIST  st;
    const UFSDDESC *dd;

    printf("\n--- short or missing response ---\n");

    begin();
    s_resp(2U);
    CHECK(ufsnew() == NULL, "ufsnew: 2 bytes is no token");
    begin();
    s_silent();
    CHECK(ufsnew() == NULL, "ufsnew: unwritten response is no token");

    ufs = new_session();
    if (!ufs) return;

    begin();
    s_resp(3U);
    CHECK(ufs_fopen(ufs, "/f", "r") == NULL, "fopen: 3 bytes is no fd");

    begin();
    s_resp(UFSD_DIRREAD_RLEN - 1U);
    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_INVALID, "stat: one byte short");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "stat: last_rc INVALID");

    begin();
    s_silent();
    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_INVALID, "stat: unwritten response");

    begin();
    s_resp(3U);
    CHECK(ufs_diropen(ufs, "/", "*") == NULL, "diropen: 3 bytes is no fd");
    EXPECT_CALLS(1, "diropen short");

    /* DIROPEN fine, the first DIRREAD comes back too short to hold an inode:
    ** libufs gives the server's directory handle back and reports I/O. */
    begin();
    s_ok_u32(5U);
    s_resp(2U);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd == NULL, "diropen: short DIRREAD fails the open");
    EXPECT_CALLS(3, "diropen short DIRREAD");
    CHECK_EQ(g_seen[2].func, UFSREQ_DIRCLOSE, "diropen: DIRCLOSE sent on the way out");
    CHECK_EQ(get_u32(g_seen[2].data), 5, "diropen: DIRCLOSE names the directory fd");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_IO, "diropen: last_rc IO");

    begin();
    s_ok_u32(5U);
    s_transport(TR_DOWN);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd == NULL, "diropen: transport failure on DIRREAD fails the open");
    CHECK_EQ(g_seen[2].func, UFSREQ_DIRCLOSE, "diropen: DIRCLOSE sent on the way out");

    begin();
    s_ok_u32(5U);
    s_rc(UFSD_RC_IO);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd == NULL, "diropen: server error on DIRREAD fails the open");
    CHECK_EQ(g_seen[2].func, UFSREQ_DIRCLOSE, "diropen: DIRCLOSE sent on the way out");

    close_session(&ufs);
}

/* ============================================================
** Answers that are fine
** ============================================================ */

static void
test_success(void)
{
    UFS      *ufs;
    UFSFILE  *fp;
    UFSDLIST  st;
    const UFSDLIST *e;
    UFSDDESC *dd;
    char      buf[64];

    printf("\n--- success paths ---\n");

    ufs = new_session();
    if (!ufs) return;

    begin();
    s_dirent(9U, 1234U, 0x41EDU, "sub");
    CHECK_EQ(ufs_stat(ufs, "/sub", &st), UFSD_RC_OK, "stat: ok");
    CHECK_EQ(g_seen[0].func, UFSREQ_STAT, "stat: STAT");
    CHECK_EQ(st.inode_number, 9, "stat: inode");
    CHECK_EQ(st.filesize, 1234, "stat: size");
    CHECK(strcmp(st.attr, "drwxr-xr-x") == 0, "stat: mode decoded");
    CHECK_EQ(st.nlink, 2, "stat: nlink");
    CHECK(strcmp(st.name, "sub") == 0, "stat: name");
    CHECK(strcmp(st.owner, "IBMUSER") == 0, "stat: owner");
    CHECK(strcmp(st.group, "SYS1") == 0, "stat: group");

    /* Entries arrive unsorted and are handed out sorted, dot entries first. */
    begin();
    s_ok_u32(5U);
    s_dirent(11U, 10U, 0x81A4U, "b");
    s_dirent(12U, 20U, 0x81A4U, "a");
    s_dirent(2U, 0U, 0x41EDU, ".");
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    EXPECT_CALLS(5, "diropen");
    CHECK(dd != NULL, "diropen: handle");
    if (dd) {
        CHECK_EQ(g_seen[1].func, UFSREQ_DIRREAD, "diropen: DIRREAD");
        CHECK_EQ(get_u32(g_seen[1].data), 5, "diropen: DIRREAD names the fd");
        e = ufs_dirread(dd);
        CHECK(e && strcmp(e->name, ".") == 0, "dirread: . first");
        e = ufs_dirread(dd);
        CHECK(e && strcmp(e->name, "a") == 0, "dirread: a");
        CHECK(e && strcmp(e->attr, "-rw-r--r--") == 0, "dirread: file mode decoded");
        e = ufs_dirread(dd);
        CHECK(e && strcmp(e->name, "b") == 0, "dirread: b");
        CHECK(ufs_dirread(dd) == NULL, "dirread: end of directory");
        begin();
        s_ok_u32(0U);
        ufs_dirclose(&dd);
        EXPECT_CALLS(1, "dirclose");
        CHECK_EQ(g_seen[0].func, UFSREQ_DIRCLOSE, "dirclose: DIRCLOSE");
        CHECK_EQ(get_u32(g_seen[0].data), 5, "dirclose: fd");
        CHECK(dd == NULL, "dirclose: handle cleared");
    }

    fp = open_file(ufs, "r");
    if (fp) {
        begin();
        s_read_inline("abcd", 4U);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 4, "fread: short read returns what came");
        CHECK(ufs_feof(fp), "fread: short read sets EOF");
        CHECK_EQ(ufs_ferror(fp), 0, "fread: short read is no error");
        ufs_clearerr(fp);

        begin();
        s_read_inline("", 0U);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "fread: zero bytes is EOF");
        CHECK(ufs_feof(fp), "fread: EOF flag");
        close_file(&fp);
    }

    /* One refill, one request: fgetc/fgets read ahead through the 4K path. */
    fp = open_file(ufs, "r");
    if (fp) {
        char line[16];

        begin();
        s_read_buf("hello\nwor", 9U);
        CHECK(ufs_fgets(line, sizeof(line), fp) != NULL
              && strcmp(line, "hello\n") == 0, "fgets: first line");
        CHECK(ufs_fgets(line, sizeof(line), fp) != NULL
              && strcmp(line, "wor") == 0, "fgets: tail without newline");
        CHECK(ufs_fgets(line, sizeof(line), fp) == NULL, "fgets: then end of file");
        EXPECT_CALLS(1, "fgets");
        CHECK_EQ(g_seen[0].buf_len, LIBUFS_GETC_BUFSZ, "fgets: refill is one 4K read");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_ok_u32(3U);
        s_ok_u32(0U);
        CHECK_EQ(ufs_fputs("abc", fp), 3, "fputs: length");
        CHECK_EQ(g_ncall, 0, "fputs: buffered");
        ufs_fclose(&fp);
        EXPECT_CALLS(2, "fclose with pending bytes");
        CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "fclose: flushes first");
        CHECK_EQ(g_seen[0].data_len, 8 + 3, "fclose: flush carries the 3 bytes");
        CHECK_EQ(g_seen[1].func, UFSREQ_FCLOSE, "fclose: then FCLOSE");
        CHECK_EQ(get_u32(g_seen[1].data), 7, "fclose: fd");
        CHECK(fp == NULL, "fclose: handle cleared");
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_ok_u32(4U);
        CHECK_EQ(ufs_fwrite("abcdefgh", 1, 8, fp), 4, "fwrite: short write returns what was written");
        CHECK_EQ(ufs_ferror(fp), 0, "fwrite: short write is no error");
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** A failed request is never reported as a success (#77, #78, #79)
** ============================================================ */

static void
test_error_propagation(void)
{
    UFS      *ufs;
    UFSFILE  *fp;
    UFSDLIST  st;
    char      buf[512];

    printf("\n--- error propagation ---\n");

    ufs = new_session();
    if (!ufs) return;

    /* ferror() is non-zero on every handle libufs has flagged as failed. */
    fp = open_file(ufs, "r");
    if (fp) {
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "transport/fread: nothing read");
        CHECK(ufs_ferror(fp) != 0, "transport/fread: ferror is non-zero");
        ufs_clearerr(fp);
        CHECK_EQ(ufs_ferror(fp), 0, "transport/fread: clearerr clears it");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_fwrite("abc", 1, 3, fp), 0, "transport/fwrite: nothing written");
        CHECK(ufs_ferror(fp) != 0, "transport/fwrite: ferror is non-zero");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_fputs("abc", fp), 3, "transport/fsync: buffered");
        ufs_fsync(fp);
        CHECK(ufs_ferror(fp) != 0, "transport/fsync: ferror is non-zero");
        close_file(&fp);
    }

    /* The routine refused: R15 is not 0, the response was never
    ** written.  The caller must see the routine's code, not a success. */
    begin();
    s_refused(UFSD_RC_CORRUPT);
    CHECK_EQ(ufs_mkdir(ufs, "/a"), UFSD_RC_CORRUPT, "refused/mkdir: routine's code");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_CORRUPT, "refused/mkdir: last_rc");

    begin();
    s_refused(UFSD_RC_NOREQ);
    CHECK_EQ(ufs_rmdir(ufs, "/a"), UFSD_RC_NOREQ, "refused/rmdir: routine's code");

    begin();
    s_refused(UFSD_RC_NOREQ);
    CHECK_EQ(ufs_remove(ufs, "/a"), UFSD_RC_NOREQ, "refused/remove: routine's code");

    begin();
    s_refused(UFSD_RC_CORRUPT);
    CHECK_EQ(ufs_chgdir(ufs, "/work"), UFSD_RC_CORRUPT, "refused/chgdir: routine's code");
    CHECK(strcmp(ufs->cwd.path, "/") == 0, "refused/chgdir: cwd not moved");

    begin();
    s_refused(UFSD_RC_CORRUPT);
    CHECK_EQ(ufs_setuser(ufs, "IBMUSER", "SYS1"), UFSD_RC_CORRUPT,
             "refused/setuser: routine's code");

    begin();
    s_refused(UFSD_RC_CORRUPT);
    CHECK(ufs_fopen(ufs, "/f", "r") == NULL, "refused/fopen: NULL");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_CORRUPT, "refused/fopen: last_rc");

    begin();
    s_refused(UFSD_RC_NOREQ);
    CHECK_EQ(ufs_stat(ufs, "/f", &st), UFSD_RC_NOREQ, "refused/stat: routine's code");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOREQ, "refused/stat: last_rc");

    fp = open_file(ufs, "r");
    if (fp) {
        begin();
        s_refused(UFSD_RC_CORRUPT);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "refused/fread: nothing read");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_CORRUPT, "refused/fread: ferror is the routine's code");
        CHECK(!ufs_feof(fp), "refused/fread: no EOF");
        close_file(&fp);
    }

    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_refused(UFSD_RC_CORRUPT);
        CHECK_EQ(ufs_fwrite("abcdefghij", 1, 10, fp), 0, "refused/fwrite inline: nothing written");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_CORRUPT, "refused/fwrite inline: ferror is the routine's code");
        ufs_clearerr(fp);

        begin();
        s_refused(UFSD_RC_NOREQ);
        memset(buf, 'z', sizeof(buf));
        CHECK_EQ(ufs_fwrite(buf, 1, 300, fp), 0, "refused/fwrite 4K: nothing written");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_NOREQ, "refused/fwrite 4K: ferror is the routine's code");
        close_file(&fp);
    }

    /* The server rejected the write before counting anything: the response
    ** carries an rc and no length, and the response area still holds what
    ** the client put there -- the fd, not a byte count. */
    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_rc(UFSD_RC_BADFD);
        CHECK_EQ(ufs_fwrite("abcdefghij", 1, 10, fp), 0, "rejected/fwrite inline: no bytes counted");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_BADFD, "rejected/fwrite inline: ferror is the server's rc");
        ufs_clearerr(fp);

        begin();
        s_rc(UFSD_RC_INVALID);
        s_rc(UFSD_RC_INVALID);      /* INVALID is retried once, inline (#80) */
        memset(buf, 'z', sizeof(buf));
        CHECK_EQ(ufs_fwrite(buf, 1, 300, fp), 0, "rejected/fwrite 4K: no bytes counted");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_INVALID, "rejected/fwrite 4K: ferror is the server's rc");
        ufs_clearerr(fp);

        /* rc 0 but no byte count: the response is not trusted either. */
        begin();
        (void)s_resp(0U);
        CHECK_EQ(ufs_fwrite("abcdefghij", 1, 10, fp), 0, "no count/fwrite: nothing counted");
        CHECK(ufs_ferror(fp) != 0, "no count/fwrite: flagged as an error");
        close_file(&fp);
    }

    fp = open_file(ufs, "r");
    if (fp) {
        begin();
        (void)s_resp(0U);
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "no count/fread: nothing read");
        CHECK(ufs_ferror(fp) != 0, "no count/fread: flagged as an error");
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** 4K write while the routine's CSA buffer pool is empty (#80)
**
** The routine has no buffer to copy the client's data into, so the request
** reaches do_fwrite with data_len 8 and no data: it answers
** UFSD_RC_INVALID before it writes anything and answers a byte count of 0
** (data_len 4).  That is back-pressure, not a bad request -- the same chunk
** must go again through the inline path.
** ============================================================ */

/* The empty-pool answer as do_fwrite gives it: rc INVALID, byte count 0. */
static void
s_pool_empty(void)
{
    STEP *s = s_resp(4U);

    put_u32(s->data, 0U);
    s->rc   = UFSD_RC_INVALID;
}

/* The same rejection with no response data at all. */
static void
s_pool_empty_nolen(void)
{
    s_rc(UFSD_RC_INVALID);
}

static void
test_write_pool_empty(void)
{
    UFS      *ufs;
    UFSFILE  *fp;
    char      src[4096 + 300];
    unsigned  i;

    for (i = 0; i < sizeof(src); i++)
        src[i] = (char)('A' + (i % 26));

    ufs = new_session();
    if (!ufs) return;

    /* 300 bytes: 4K path refused, the same bytes go inline in 248 + 52 */
    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_pool_empty();
        s_ok_u32(248U);
        s_ok_u32(52U);
        CHECK_EQ(ufs_fwrite(src, 1, 300, fp), 300, "pool empty: all 300 bytes written");
        CHECK_EQ(ufs_ferror(fp), 0, "pool empty: no error on the handle");
        EXPECT_CALLS(3, "pool empty, 300 bytes");
        CHECK(g_seen[0].buf_ptr == (void *)src, "pool empty: first try is the 4K path");
        CHECK_EQ(g_seen[1].func, UFSREQ_FWRITE, "pool empty: retry is FWRITE");
        CHECK(g_seen[1].buf_ptr == NULL, "pool empty: retry carries no buffer pointer");
        CHECK_EQ(get_u32(g_seen[1].data + 4), 248, "pool empty: retry count is the inline maximum");
        CHECK_EQ(g_seen[1].data_len, 8 + 248, "pool empty: retry carries header + data");
        CHECK(memcmp(g_seen[1].data + 8, src, 248) == 0, "pool empty: retry bytes, first piece");
        CHECK(g_seen[2].buf_ptr == NULL, "pool empty: second piece is inline too");
        CHECK_EQ(get_u32(g_seen[2].data + 4), 52, "pool empty: second piece count");
        CHECK(memcmp(g_seen[2].data + 8, src + 248, 52) == 0, "pool empty: retry bytes, second piece");
        close_file(&fp);
    }

    /* the same refusal without a returned length is recognised too */
    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_pool_empty_nolen();
        s_ok_u32(248U);
        s_ok_u32(52U);
        CHECK_EQ(ufs_fwrite(src, 1, 300, fp), 300, "pool empty, no length: all 300 bytes written");
        CHECK_EQ(ufs_ferror(fp), 0, "pool empty, no length: no error on the handle");
        EXPECT_CALLS(3, "pool empty, no length");
        close_file(&fp);
    }

    /* 4396 bytes: the pool is only skipped for the chunk it refused */
    fp = open_file(ufs, "w");
    if (fp) {
        unsigned n;

        begin();
        s_pool_empty();
        for (n = 0; n < 16; n++) s_ok_u32(248U);
        s_ok_u32(128U);             /* 16 * 248 + 128 = 4096 */
        s_ok_u32(300U);             /* the rest goes the 4K way again */
        CHECK_EQ(ufs_fwrite(src, 1, sizeof(src), fp), sizeof(src),
                 "pool empty: 4396 bytes all written");
        CHECK_EQ(ufs_ferror(fp), 0, "pool empty, 4396: no error on the handle");
        EXPECT_CALLS(1 + 17 + 1, "pool empty, 4396 bytes");
        CHECK(g_seen[0].buf_ptr == (void *)src, "pool empty, 4396: first try is the 4K path");
        CHECK_EQ(g_seen[0].buf_len, 4096, "pool empty, 4396: first try is a full chunk");
        CHECK(g_seen[1].buf_ptr == NULL, "pool empty, 4396: refused chunk goes inline");
        CHECK_EQ(g_seen[17].data_len, 8 + 128, "pool empty, 4396: last inline piece");
        CHECK(memcmp(g_seen[17].data + 8, src + 16 * 248, 128) == 0,
              "pool empty, 4396: last inline piece bytes");
        CHECK(g_seen[18].buf_ptr == (void *)(src + 4096),
              "pool empty, 4396: next chunk tries the 4K path again");
        close_file(&fp);
    }

    /* a write that is invalid for real fails on the retry too: reported */
    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_pool_empty();
        s_rc(UFSD_RC_INVALID);
        (void)ufs_fwrite(src, 1, 300, fp);
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_INVALID, "invalid write: ferror is INVALID");
        EXPECT_CALLS(2, "invalid write retried once");
        close_file(&fp);
    }

    /* inline-sized write answered INVALID: there is nothing to retry */
    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_rc(UFSD_RC_INVALID);
        (void)ufs_fwrite(src, 1, 100, fp);
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_INVALID, "inline invalid: ferror is INVALID");
        EXPECT_CALLS(1, "inline invalid, no retry");
        close_file(&fp);
    }

    /* INVALID after part of the data was written is no refusal: no retry */
    fp = open_file(ufs, "w");
    if (fp) {
        STEP *st;

        begin();
        st = s_resp(4U);
        put_u32(st->data, 100U);
        st->rc   = UFSD_RC_INVALID;
        CHECK_EQ(ufs_fwrite(src, 1, 300, fp), 100, "partial then INVALID: the 100 bytes counted");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_INVALID, "partial then INVALID: ferror is INVALID");
        EXPECT_CALLS(1, "partial then INVALID, no retry");
        close_file(&fp);
    }

    /* A later request of the same call fails and counts nothing (#376): what
    ** the earlier one wrote stays counted, in bytes and in whole items, and the
    ** call ends there. */
    fp = open_file(ufs, "w");
    if (fp) {
        STEP *st;

        begin();
        s_ok_u32(4096U);
        st = s_resp(4U);
        put_u32(st->data, 0U);
        st->rc = UFSD_RC_IO;
        CHECK_EQ(ufs_fwrite(src, 1, 4396, fp), 4096, "2nd request IO: the first 4096 bytes counted");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_IO, "2nd request IO: ferror is IO");
        EXPECT_CALLS(2, "2nd request IO, no retry");
        ufs_clearerr(fp);

        begin();
        s_ok_u32(4096U);
        st = s_resp(4U);
        put_u32(st->data, 0U);
        st->rc = UFSD_RC_IO;
        CHECK_EQ(ufs_fwrite(src, 1099, 4, fp), 3, "2nd request IO: 3 of 4 items are whole");
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_IO, "2nd request IO, items: ferror is IO");
        close_file(&fp);
    }

    /* any other error on the 4K path is not back-pressure: no retry */
    fp = open_file(ufs, "w");
    if (fp) {
        begin();
        s_rc(UFSD_RC_IO);
        (void)ufs_fwrite(src, 1, 300, fp);
        CHECK_EQ(ufs_ferror(fp), UFSD_RC_IO, "4K path IO error: ferror is IO");
        EXPECT_CALLS(1, "4K path IO error, no retry");
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** Path length: 255 characters fit the inline area with their NUL,
** 256 or more are refused before any request is built
** ============================================================ */

typedef int (*PATHFN)(UFS *ufs, const char *path);

static void
check_path_limit(const char *name, PATHFN fn, unsigned func, UFS *ufs)
{
    char     path[UFSREQ_MAX_INLINE + 8];
    char     msg[48];

    /* 255 characters: sent whole, NUL-terminated */
    memset(path, 'a', sizeof(path));
    path[0] = '/';
    path[255] = '\0';
    begin();
    s_rc(UFSD_RC_OK);
    snprintf(msg, sizeof(msg), "%s 255", name);
    CHECK_EQ(fn(ufs, path), UFSD_RC_OK, msg);
    CHECK_EQ(g_ncall, 1, "255: one request issued");
    CHECK_EQ(g_overrun, 0, "255: no request without a scripted answer");
    CHECK_EQ(g_seen[0].func, func, "255: function");
    CHECK_EQ(g_seen[0].data_len, 256U, "255: data_len counts the NUL");
    CHECK(memcmp(g_seen[0].data, path, 256U) == 0,
          "255: all 255 characters and the NUL arrive");
    CHECK_EQ(g_seen[0].data[255], '\0', "255: last byte is NUL");

    /* 256, 257 and a long one: INVALID, nothing sent, last_rc set */
    for (unsigned n = 256U; n <= 262U; n += (n == 257U) ? 5U : 1U) {
        memset(path, 'b', sizeof(path));
        path[0] = '/';
        path[n] = '\0';
        begin();
        ufs->last_rc = 0;
        snprintf(msg, sizeof(msg), "%s %u", name, n);
        CHECK_EQ(fn(ufs, path), UFSD_RC_INVALID, msg);
        CHECK_EQ(g_ncall, 0, "no request issued");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "last_rc INVALID");
    }
}

static void
test_path_limit(void)
{
    UFS *ufs;

    printf("\n--- path length limit (chgdir, mkdir, rmdir, remove) ---\n");

    ufs = new_session();
    if (!ufs) return;

    check_path_limit("chgdir", ufs_chgdir, UFSREQ_CHGDIR, ufs);
    check_path_limit("mkdir", ufs_mkdir, UFSREQ_MKDIR, ufs);
    check_path_limit("rmdir", ufs_rmdir, UFSREQ_RMDIR, ufs);
    check_path_limit("remove", ufs_remove, UFSREQ_REMOVE, ufs);

    close_session(&ufs);
}

/* ============================================================
** FREAD when the server cannot deliver 4K data (#135)
**
** A 4K request (want > 252) is answered inline when the server has no CSA
** pool buffer to spare or its staging malloc fails: count clamped to 252,
** data in data[4..], data_len = 4 + count, buf_ptr left alone by the routine.
** data_len > 4 is what tells ufs_fread, not buf_ptr.  The position on the
** server has advanced by exactly the bytes in the reply, so 252 is a full
** chunk and only a shorter reply is EOF.
** ============================================================ */

static void
test_read_pool_empty(void)
{
    UFS     *ufs;
    UFSFILE *fp;
    char     buf[800];
    char     src[800];

    printf("\n--- FREAD without 4K data (#135) ---\n");

    ufs = new_session();
    if (!ufs) return;

    /* inline answer to a 300 byte request, the rest asked for next */
    fp = open_file(ufs, "r");
    if (fp) {
        memset(src, 'a', 252);
        memset(src + 252, 'b', 48);
        begin();
        s_read_inline(src, 252U);
        s_read_inline(src + 252, 48U);
        memset(buf, 0x5A, sizeof(buf));
        CHECK_EQ(ufs_fread(buf, 1, 300, fp), 300, "inline answer: all 300 bytes");
        CHECK(memcmp(buf, src, 300) == 0, "inline answer: the bytes of the reply");
        CHECK(!ufs_feof(fp), "inline answer: not EOF");
        CHECK_EQ(ufs_ferror(fp), 0, "inline answer: no error");
        CHECK_EQ(g_ncall, 2, "inline answer: the rest is asked for");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 300, "inline answer: first ask is 300");
        CHECK_EQ(get_u32(g_seen[1].data + 4), 48, "inline answer: then what is left");
        CHECK(g_seen[0].buf_ptr == (void *)buf, "inline answer: first ask offered the buffer");
        CHECK(g_seen[1].buf_ptr == NULL, "inline answer: the rest is an inline ask");
        close_file(&fp);
    }

    /* several full inline chunks in a row, then a short one */
    fp = open_file(ufs, "r");
    if (fp) {
        memset(src, 'c', sizeof(src));
        begin();
        s_read_inline(src, 252U);
        s_read_inline(src + 252, 252U);
        s_read_inline(src + 504, 196U);
        memset(buf, 0x5A, sizeof(buf));
        CHECK_EQ(ufs_fread(buf, 1, 700, fp), 700, "inline chunks: all 700 bytes");
        CHECK(memcmp(buf, src, 700) == 0, "inline chunks: the bytes of the replies");
        CHECK(!ufs_feof(fp), "inline chunks: not EOF");
        CHECK_EQ(g_ncall, 3, "inline chunks: three requests");
        close_file(&fp);
    }

    /* an inline answer shorter than 252 to a 4K request is EOF */
    fp = open_file(ufs, "r");
    if (fp) {
        memset(src, 'd', 100);
        begin();
        s_read_inline(src, 100U);
        memset(buf, 0x5A, sizeof(buf));
        CHECK_EQ(ufs_fread(buf, 1, 300, fp), 100, "short inline answer: 100 bytes");
        CHECK(memcmp(buf, src, 100) == 0, "short inline answer: the bytes");
        CHECK(buf[100] == 0x5A, "short inline answer: nothing past the reply");
        CHECK(ufs_feof(fp), "short inline answer: EOF");
        CHECK_EQ(g_ncall, 1, "short inline answer: no further request");
        close_file(&fp);
    }

    /* 4K answer: data through buf_ptr, data_len 4; short is EOF */
    fp = open_file(ufs, "r");
    if (fp) {
        memset(src, 'e', 100);
        begin();
        s_read_buf(src, 100U);
        memset(buf, 0x5A, sizeof(buf));
        CHECK_EQ(ufs_fread(buf, 1, 300, fp), 100, "4K answer, short: 100 bytes");
        CHECK(memcmp(buf, src, 100) == 0, "4K answer, short: stored by the routine");
        CHECK(ufs_feof(fp), "4K answer, short: EOF");
        close_file(&fp);
    }

    /* a count with no data to an inline ask cannot be an answer */
    fp = open_file(ufs, "r");
    if (fp) {
        STEP *st;

        begin();
        st = s_resp(4U);
        put_u32(st->data, 10U);
        memset(buf, 0x5A, sizeof(buf));
        CHECK_EQ(ufs_fread(buf, 1, 10, fp), 0, "count without data: nothing delivered");
        CHECK(ufs_ferror(fp) != 0, "count without data: error, not data");
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** Path length for ufs_stat, ufs_diropen and ufs_fopen: the
** boundary is 255 (251 for fopen); a longer path is refused
** before any request is built and leaves last_rc as it was
** ============================================================ */

static void
make_path(char *path, unsigned len)
{
    memset(path, 'c', len);
    path[0] = '/';
    path[len] = '\0';
}

static void
test_path_limit_others(void)
{
    UFS       *ufs;
    UFSDLIST   ent;
    char       path[UFSREQ_MAX_INLINE + 8];
    unsigned   n;

    printf("\n--- path length limit (stat, diropen, fopen) ---\n");

    ufs = new_session();
    if (!ufs) return;

    /* stat: 255 is sent whole, 256 and more is INVALID, nothing sent */
    make_path(path, 255U);
    begin();
    s_rc(UFSD_RC_NOFILE);
    CHECK_EQ(ufs_stat(ufs, path, &ent), UFSD_RC_NOFILE, "stat 255: sent");
    CHECK_EQ(g_ncall, 1, "stat 255: one request");
    CHECK_EQ(g_seen[0].func, UFSREQ_STAT, "stat 255: function");
    CHECK_EQ(g_seen[0].data_len, 256U, "stat 255: data_len counts the NUL");
    CHECK_EQ(g_seen[0].data[255], '\0', "stat 255: last byte is NUL");
    for (n = 256U; n <= 262U; n += 6U) {
        make_path(path, n);
        begin();
        ufs->last_rc = UFSD_RC_EXIST;
        CHECK_EQ(ufs_stat(ufs, path, &ent), UFSD_RC_INVALID, "stat long: INVALID");
        CHECK_EQ(g_ncall, 0, "stat long: no request");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EXIST, "stat long: last_rc unchanged");
    }

    /* diropen: 255 is sent, 256 and more is NULL, nothing sent */
    make_path(path, 255U);
    begin();
    ufs->last_rc = UFSD_RC_EXIST;
    s_rc(UFSD_RC_NOFILE);
    CHECK(ufs_diropen(ufs, path, "*") == NULL, "diropen 255: refused by UFSD");
    CHECK_EQ(g_ncall, 1, "diropen 255: one request");
    CHECK_EQ(g_seen[0].func, UFSREQ_DIROPEN, "diropen 255: function");
    CHECK_EQ(g_seen[0].data_len, 256U, "diropen 255: data_len counts the NUL");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "diropen 255: the code UFSD refused with is stored (#289: EACCES must reach the caller)");
    for (n = 256U; n <= 262U; n += 6U) {
        make_path(path, n);
        begin();
        ufs->last_rc = UFSD_RC_EXIST;
        CHECK(ufs_diropen(ufs, path, "*") == NULL, "diropen long: NULL");
        CHECK_EQ(g_ncall, 0, "diropen long: no request");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EXIST, "diropen long: last_rc unchanged");
    }

    /* fopen: 251 is sent as mode word, path and NUL (4 + 251 + 1 = 256); 252 to
    ** 255 as one byte of mode with the top bit set and the path without its
    ** NUL (a name of format 2 can be 255 long); 256 and more is NULL */
    make_path(path, 251U);
    begin();
    s_rc(UFSD_RC_NOFILE);
    CHECK(ufs_fopen(ufs, path, "r") == NULL, "fopen 251: refused by UFSD");
    CHECK_EQ(g_ncall, 1, "fopen 251: one request");
    CHECK_EQ(g_seen[0].func, UFSREQ_FOPEN, "fopen 251: function");
    CHECK_EQ(g_seen[0].data_len, 256U, "fopen 251: data_len is 4 + path + NUL");
    CHECK_EQ(g_seen[0].data[255], '\0', "fopen 251: last byte is NUL");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "fopen 251: UFSD's code stored");
    for (n = 252U; n <= 255U; n += 3U) {
        make_path(path, n);
        begin();
        s_rc(UFSD_RC_NOFILE);
        CHECK(ufs_fopen(ufs, path, "r") == NULL, "fopen short form: refused by UFSD");
        CHECK_EQ(g_ncall, 1, "fopen short form: one request");
        CHECK_EQ(g_seen[0].data_len, n + 1U, "fopen short form: data_len is 1 + path");
        CHECK_EQ((unsigned char)g_seen[0].data[0], 0x80U | UFSD_OPEN_READ,
                 "fopen short form: mode byte with the top bit");
        CHECK(memcmp(g_seen[0].data + 1, path, n) == 0, "fopen short form: the path follows");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "fopen short form: UFSD's code stored");
    }
    for (n = 256U; n <= 262U; n += 6U) {
        make_path(path, n);
        begin();
        ufs->last_rc = UFSD_RC_EXIST;
        CHECK(ufs_fopen(ufs, path, "r") == NULL, "fopen long: NULL");
        CHECK_EQ(g_ncall, 0, "fopen long: no request");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EXIST, "fopen long: last_rc unchanged");
    }

    close_session(&ufs);
}

/* ============================================================
** Directory order: "." and ".." first, the rest by strcmp
** ============================================================ */

static void
test_dirlist_order(void)
{
    static const char *const in[]   = { "a", ".x", "..", "b", ".", "..y" };
    static const char *const want[] = { ".", "..", "..y", ".x", "a", "b" };
    UFS            *ufs;
    UFSDDESC       *dd;
    const UFSDLIST *e;
    unsigned        i;

    printf("\n--- directory order ---\n");

    ufs = new_session();
    if (!ufs) return;

    begin();
    s_ok_u32(5U);
    for (i = 0; i < sizeof(in) / sizeof(in[0]); i++)
        s_dirent(10U + i, 0U, 0x41EDU, in[i]);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd != NULL, "dirlist order: handle");
    if (dd) {
        for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
            e = ufs_dirread(dd);
            CHECK(e && strcmp(e->name, want[i]) == 0, want[i]);
        }
        CHECK(ufs_dirread(dd) == NULL, "dirlist order: end of directory");
        begin();
        s_ok_u32(0U);
        ufs_dirclose(&dd);
    }

    close_session(&ufs);
}

/* ============================================================
** Symbolic links: ufs_symlink, ufs_readlink, ufs_lstat
** ============================================================ */

static void
test_symlinks(void)
{
    UFS      *ufs;
    UFSDLIST  st;
    char      buf[16];
    char      big[UFSREQ_MAX_INLINE + 8];
    STEP     *s;

    printf("\n--- symbolic links ---\n");

    ufs = new_session();
    if (!ufs) return;

    /* SYMLINK: target and path, each with its NUL, in that order */
    begin();
    s_resp(0U);
    CHECK_EQ(ufs_symlink(ufs, "/d/f", "/l"), UFSD_RC_OK, "symlink: ok");
    EXPECT_CALLS(1, "symlink");
    CHECK_EQ(g_seen[0].func, UFSREQ_SYMLINK, "symlink: function");
    CHECK_EQ(g_seen[0].token, TOKEN, "symlink: token");
    CHECK_EQ(g_seen[0].data_len, 8U, "symlink: both strings and their NULs");
    CHECK(memcmp(g_seen[0].data, "/d/f\0/l\0", 8) == 0, "symlink: target, then path");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_OK, "symlink: last_rc");

    begin();
    s_rc(UFSD_RC_EXIST);
    CHECK_EQ(ufs_symlink(ufs, "x", "/l"), UFSD_RC_EXIST, "symlink: rc passed through");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_EXIST, "symlink: last_rc after a refusal");

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_symlink(ufs, "x", "/l"), -1, "symlink: transport failure is -1");

    /* Refused before a request is built */
    begin();
    CHECK_EQ(ufs_symlink(ufs, "", "/l"), UFSD_RC_INVALID, "symlink: empty target");
    CHECK_EQ(ufs_symlink(ufs, "x", ""), UFSD_RC_INVALID, "symlink: empty path");
    CHECK_EQ(ufs_symlink(ufs, NULL, "/l"), UFSD_RC_INVALID, "symlink: no target");
    CHECK_EQ(ufs_symlink(ufs, "x", NULL), UFSD_RC_INVALID, "symlink: no path");
    CHECK_EQ(ufs_symlink(NULL, "x", "/l"), -1, "symlink: no handle");
    memset(big, 't', 253);
    big[253] = '\0';
    CHECK_EQ(ufs_symlink(ufs, big, "/l"), UFSD_RC_INVALID,
             "symlink: 253 + 2 + NULs does not fit 256 bytes");
    CHECK_EQ(g_ncall, 0, "symlink: none of them reached the server");
    memset(big, 't', 252);
    big[252] = '\0';
    begin();
    s_resp(0U);
    CHECK_EQ(ufs_symlink(ufs, big, "/l"), UFSD_RC_OK, "symlink: exactly 256 bytes is sent");
    CHECK_EQ(g_seen[0].data_len, 256U, "symlink: 256 bytes on the wire");

    /* READLINK: the target and its NUL come back */
    begin();
    s = s_resp(5U);
    memcpy(s->data, "/d/f", 5);
    memset(buf, 'Z', sizeof buf);
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, sizeof buf), UFSD_RC_OK, "readlink: ok");
    EXPECT_CALLS(1, "readlink");
    CHECK_EQ(g_seen[0].func, UFSREQ_READLINK, "readlink: function");
    CHECK_EQ(g_seen[0].data_len, 3U, "readlink: the path and its NUL");
    CHECK(memcmp(g_seen[0].data, "/l", 3) == 0, "readlink: path");
    CHECK(strcmp(buf, "/d/f") == 0, "readlink: target copied");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_OK, "readlink: last_rc");

    begin();
    s = s_resp(5U);
    memcpy(s->data, "/d/f", 5);
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, 5U), UFSD_RC_OK, "readlink: buffer of exactly the size");

    begin();
    s = s_resp(5U);
    memcpy(s->data, "/d/f", 5);
    memset(buf, 'Z', sizeof buf);
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, 4U), UFSD_RC_NAMETOOLONG,
             "readlink: a buffer one byte short");
    CHECK_EQ(buf[0], 'Z', "readlink: nothing written to a buffer that is too small");

    begin();
    s_rc(UFSD_RC_INVALID);
    CHECK_EQ(ufs_readlink(ufs, "/f", buf, sizeof buf), UFSD_RC_INVALID,
             "readlink: rc passed through (not a link)");

    begin();
    s = s_resp(4U);
    memcpy(s->data, "/d/f", 4);
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, sizeof buf), UFSD_RC_INVALID,
             "readlink: an answer without its NUL");
    begin();
    s_resp(0U);
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, sizeof buf), UFSD_RC_INVALID,
             "readlink: an empty answer");

    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, sizeof buf), -1, "readlink: transport failure");

    begin();
    CHECK_EQ(ufs_readlink(ufs, "/l", NULL, 8U), UFSD_RC_INVALID, "readlink: no buffer");
    CHECK_EQ(ufs_readlink(ufs, "/l", buf, 0U), UFSD_RC_INVALID, "readlink: size 0");
    CHECK_EQ(ufs_readlink(ufs, "", buf, sizeof buf), UFSD_RC_INVALID, "readlink: empty path");
    memset(big, 'c', 256);
    big[256] = '\0';
    CHECK_EQ(ufs_readlink(ufs, big, buf, sizeof buf), UFSD_RC_INVALID, "readlink: path of 256");
    CHECK_EQ(g_ncall, 0, "readlink: none of them reached the server");

    /* LSTAT: STAT's answer, asked with another function code */
    begin();
    s_dirent(77U, 4U, (unsigned short)(0xA000U | 0777U), "l");
    memset(&st, 0, sizeof st);
    CHECK_EQ(ufs_lstat(ufs, "/l", &st), UFSD_RC_OK, "lstat: ok");
    EXPECT_CALLS(1, "lstat");
    CHECK_EQ(g_seen[0].func, UFSREQ_LSTAT, "lstat: function");
    CHECK_EQ(st.inode_number, 77U, "lstat: inode");
    CHECK_EQ(st.filesize, 4U, "lstat: size");
    CHECK(strcmp(st.attr, "lrwxrwxrwx") == 0, "lstat: a link shows as l");

    begin();
    s_dirent(5U, 0U, (unsigned short)(0x4000U | 0755U), "d");
    CHECK_EQ(ufs_stat(ufs, "/d", &st), UFSD_RC_OK, "stat: ok");
    CHECK_EQ(g_seen[0].func, UFSREQ_STAT, "stat: still STAT");
    CHECK(strcmp(st.attr, "drwxr-xr-x") == 0, "stat: a directory shows as d");

    begin();
    s_rc(UFSD_RC_LOOP);
    CHECK_EQ(ufs_lstat(ufs, "/a/b", &st), UFSD_RC_LOOP, "lstat: ELOOP passed through");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_LOOP, "lstat: last_rc");
    CHECK_EQ(ufs_lstat(ufs, "", &st), UFSD_RC_INVALID, "lstat: empty path");
    CHECK_EQ(ufs_lstat(ufs, "/a", NULL), UFSD_RC_INVALID, "lstat: no output");

    close_session(&ufs);
}

/* ============================================================
** RENAME, LINK, UTIME, STATFS: what goes on the wire, what comes back (#213)
** ============================================================ */

static void
s_statfs(unsigned bsize, unsigned blocks, unsigned bfree, unsigned files,
         unsigned ffree, unsigned namemax, unsigned flags)
{
    STEP *s = s_resp(UFSD_STATFS_RLEN);

    put_u32(s->data, bsize);
    put_u32(s->data + 4, blocks);
    put_u32(s->data + 8, bfree);
    put_u32(s->data + 12, files);
    put_u32(s->data + 16, ffree);
    put_u32(s->data + 20, namemax);
    put_u32(s->data + 24, flags);
}

static void
check_two_path(const char *name, int (*fn)(UFS *, const char *, const char *),
               unsigned func, UFS *ufs)
{
    char     msg[80];
    char     a[160];
    char     b[160];
    unsigned rc_codes[] = { UFSD_RC_NOFILE, UFSD_RC_EXIST, UFSD_RC_XDEV,
                            UFSD_RC_PERM, UFSD_RC_NOTEMPTY };
    unsigned i;

    /* the two paths travel back to back, each with its NUL */
    begin();
    s_ok_u32(0U);
    snprintf(msg, sizeof msg, "%s: ok", name);
    CHECK_EQ(fn(ufs, "/old", "/new/x"), UFSD_RC_OK, msg);
    CHECK_EQ(g_ncall, 1, "one request issued");
    CHECK_EQ(g_overrun, 0, "no request without a scripted answer");
    CHECK_EQ(g_seen[0].func, func, "function code");
    CHECK_EQ(g_seen[0].token, TOKEN, "session token");
    CHECK_EQ(g_seen[0].data_len, 5U + 7U, "data_len counts both NULs");
    CHECK(memcmp(g_seen[0].data, "/old\0/new/x\0", 12U) == 0,
          "old path, NUL, new path, NUL");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_OK, "last_rc 0");

    /* every code the server answers comes back as it is, and in last_rc */
    for (i = 0; i < sizeof rc_codes / sizeof rc_codes[0]; i++) {
        begin();
        s_rc((int)rc_codes[i]);
        snprintf(msg, sizeof msg, "%s: server rc %u", name, rc_codes[i]);
        CHECK_EQ(fn(ufs, "/a", "/b"), (int)rc_codes[i], msg);
        CHECK_EQ(ufs_last_rc(ufs), (int)rc_codes[i], "last_rc is the server's rc");
    }

    /* transport failure */
    begin();
    s_transport(TR_DOWN);
    snprintf(msg, sizeof msg, "%s: transport failure", name);
    CHECK_EQ(fn(ufs, "/a", "/b"), -1, msg);
    CHECK_EQ(ufs_last_rc(ufs), -1, "last_rc -1");

    /* routine refusal: R15 != 0, the UFSCALL untouched */
    begin();
    s_refused(UFSD_RC_NOREQ);
    snprintf(msg, sizeof msg, "%s: routine refusal", name);
    CHECK_EQ(fn(ufs, "/a", "/b"), UFSD_RC_NOREQ, msg);

    /* refused before a request is built */
    begin();
    ufs->last_rc = 0;
    CHECK_EQ(fn(ufs, "", "/b"), UFSD_RC_INVALID, "empty old path");
    CHECK_EQ(fn(ufs, "/a", ""), UFSD_RC_INVALID, "empty new path");
    CHECK_EQ(fn(ufs, NULL, "/b"), UFSD_RC_INVALID, "no old path");
    CHECK_EQ(fn(ufs, "/a", NULL), UFSD_RC_INVALID, "no new path");
    CHECK_EQ(g_ncall, 0, "no request issued");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "last_rc INVALID");
    CHECK_EQ(fn(NULL, "/a", "/b"), -1, "no session");

    /* the limit: both paths and their two NULs fit 256 bytes */
    memset(a, 'a', sizeof a);
    memset(b, 'b', sizeof b);
    a[0] = '/';
    b[0] = '/';
    a[100] = '\0';
    b[154] = '\0';                          /* 100 + 154 + 2 = 256 */
    begin();
    s_ok_u32(0U);
    snprintf(msg, sizeof msg, "%s: 256 bytes", name);
    CHECK_EQ(fn(ufs, a, b), UFSD_RC_OK, msg);
    CHECK_EQ(g_seen[0].data_len, 256U, "both paths and their NULs fill the area");
    CHECK(memcmp(g_seen[0].data, a, 101U) == 0
          && memcmp(g_seen[0].data + 101, b, 155U) == 0, "256 bytes arrive whole");
    b[154] = 'b';
    b[155] = '\0';                          /* one more: 257 */
    begin();
    snprintf(msg, sizeof msg, "%s: 257 bytes", name);
    CHECK_EQ(fn(ufs, a, b), UFSD_RC_INVALID, msg);
    CHECK_EQ(g_ncall, 0, "257 bytes: nothing sent");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "257 bytes: last_rc INVALID");
}

static void
test_names_wire(void)
{
    UFS       *ufs;
    UFSSTATFS  sf;
    mtime64_t  at, mt;
    char       path[300];
    unsigned   flags;

    printf("\n--- RENAME, LINK, UTIME, STATFS on the wire (#213) ---\n");

    ufs = new_session();
    if (!ufs) return;

    check_two_path("rename", ufs_rename, UFSREQ_RENAME, ufs);
    check_two_path("link", ufs_link, UFSREQ_LINK, ufs);

    /* UTIME: flags, atime, mtime, path */
    memset(&at, 0, sizeof at);
    memset(&mt, 0, sizeof mt);
    memcpy(&at, "ACCESS01", 8);
    memcpy(&mt, "MODIFY02", 8);

    begin();
    s_ok_u32(0U);
    CHECK_EQ(ufs_utime(ufs, "/f", &at, &mt), UFSD_RC_OK, "utime: ok");
    EXPECT_CALLS(1, "utime");
    CHECK_EQ(g_seen[0].func, UFSREQ_UTIME, "utime: function code");
    CHECK_EQ(g_seen[0].token, TOKEN, "utime: session token");
    CHECK_EQ(g_seen[0].data_len, UFSD_UTIME_PATH + 3U, "utime: data_len");
    flags = get_u32(g_seen[0].data);
    CHECK_EQ(flags, UFSD_UTIME_ATIME | UFSD_UTIME_MTIME, "utime: both times given");
    CHECK(memcmp(g_seen[0].data + 4, "ACCESS01", 8) == 0, "utime: atime");
    CHECK(memcmp(g_seen[0].data + 12, "MODIFY02", 8) == 0, "utime: mtime");
    CHECK(strcmp(g_seen[0].data + UFSD_UTIME_PATH, "/f") == 0, "utime: path");

    begin();
    s_ok_u32(0U);
    CHECK_EQ(ufs_utime(ufs, "/f", NULL, &mt), UFSD_RC_OK, "utime: no atime");
    CHECK_EQ(get_u32(g_seen[0].data), UFSD_UTIME_MTIME, "utime: only mtime given");
    CHECK(memcmp(g_seen[0].data + 12, "MODIFY02", 8) == 0, "utime: mtime sent");
    begin();
    s_ok_u32(0U);
    CHECK_EQ(ufs_utime(ufs, "/f", &at, NULL), UFSD_RC_OK, "utime: no mtime");
    CHECK_EQ(get_u32(g_seen[0].data), UFSD_UTIME_ATIME, "utime: only atime given");
    begin();
    s_ok_u32(0U);
    CHECK_EQ(ufs_utime(ufs, "/f", NULL, NULL), UFSD_RC_OK, "utime: neither");
    CHECK_EQ(get_u32(g_seen[0].data), 0, "utime: no time given");

    begin();
    s_rc(UFSD_RC_ROFS);
    CHECK_EQ(ufs_utime(ufs, "/f", &at, &mt), UFSD_RC_ROFS, "utime: server rc");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_ROFS, "utime: last_rc");
    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_utime(ufs, "/f", &at, &mt), -1, "utime: transport failure");
    begin();
    CHECK_EQ(ufs_utime(ufs, "", &at, &mt), UFSD_RC_INVALID, "utime: empty path");
    CHECK_EQ(ufs_utime(ufs, NULL, &at, &mt), UFSD_RC_INVALID, "utime: no path");
    CHECK_EQ(g_ncall, 0, "utime: nothing sent");

    /* the path with its NUL after the 20 bytes must fit 256 */
    memset(path, 'p', sizeof path);
    path[0] = '/';
    path[235] = '\0';                       /* 20 + 235 + 1 = 256 */
    begin();
    s_ok_u32(0U);
    CHECK_EQ(ufs_utime(ufs, path, &at, &mt), UFSD_RC_OK, "utime: 235 characters");
    CHECK_EQ(g_seen[0].data_len, 256U, "utime: fills the area");
    path[236] = '\0';
    path[235] = 'p';
    begin();
    CHECK_EQ(ufs_utime(ufs, path, &at, &mt), UFSD_RC_INVALID, "utime: 236 characters");
    CHECK_EQ(g_ncall, 0, "utime: 236 characters: nothing sent");

    /* STATFS */
    begin();
    s_statfs(4096U, 1000U, 400U, 200U, 150U, 59U, UFS_STFS_RDONLY);
    CHECK_EQ(ufs_statfs(ufs, "/m", &sf), UFSD_RC_OK, "statfs: ok");
    EXPECT_CALLS(1, "statfs");
    CHECK_EQ(g_seen[0].func, UFSREQ_STATFS, "statfs: function code");
    CHECK_EQ(g_seen[0].data_len, 3U, "statfs: data_len");
    CHECK(strcmp(g_seen[0].data, "/m") == 0, "statfs: path");
    CHECK_EQ(sf.bsize, 4096U, "statfs: bsize");
    CHECK_EQ(sf.blocks, 1000U, "statfs: blocks");
    CHECK_EQ(sf.bfree, 400U, "statfs: bfree");
    CHECK_EQ(sf.files, 200U, "statfs: files");
    CHECK_EQ(sf.ffree, 150U, "statfs: ffree");
    CHECK_EQ(sf.namemax, 59U, "statfs: namemax");
    CHECK_EQ(sf.flags, UFS_STFS_RDONLY, "statfs: flags");

    begin();
    s_rc(UFSD_RC_NOFILE);
    memset(&sf, 0x5A, sizeof sf);
    CHECK_EQ(ufs_statfs(ufs, "/nofile", &sf), UFSD_RC_NOFILE, "statfs: server rc");
    CHECK_EQ(sf.bsize, 0x5A5A5A5AU, "statfs: the result area is left alone");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOFILE, "statfs: last_rc");
    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_statfs(ufs, "/m", &sf), -1, "statfs: transport failure");
    begin();
    s_resp(UFSD_STATFS_RLEN - 4U);
    CHECK_EQ(ufs_statfs(ufs, "/m", &sf), UFSD_RC_INVALID, "statfs: short answer");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "statfs: short answer, last_rc");
    begin();
    CHECK_EQ(ufs_statfs(ufs, "", &sf), UFSD_RC_INVALID, "statfs: empty path");
    CHECK_EQ(ufs_statfs(ufs, NULL, &sf), UFSD_RC_INVALID, "statfs: no path");
    CHECK_EQ(ufs_statfs(ufs, "/m", NULL), UFSD_RC_INVALID, "statfs: no result area");
    memset(path, 's', 256U);
    path[0] = '/';
    path[256] = '\0';
    CHECK_EQ(ufs_statfs(ufs, path, &sf), UFSD_RC_INVALID, "statfs: 256 characters");
    CHECK_EQ(g_ncall, 0, "statfs: nothing sent");

    close_session(&ufs);
}

/* ============================================================
** Names of up to 255 characters (a format 2 directory)
**
** DIRREAD cuts a name over 59 characters and answers 102 bytes, the last four
** the position of the entry; DIRNAME with that position gives the whole name.
** STAT answers 102 bytes with 0xFFFFFFFF there: the name is the last
** component of the path asked for.
** ============================================================ */

/* A DIRREAD / STAT response of UFSD_DIRREAD_RLEN_LONG bytes: the name cut to
** 59 characters and the token. */
static void
s_dirent_long(unsigned ino, const char *name, unsigned token)
{
    STEP *s = s_resp(UFSD_DIRREAD_RLEN_LONG);

    memset(s->data, 0, UFSD_DIRREAD_RLEN_LONG);
    put_u32(s->data, ino);
    put_u32(s->data + 4, 77U);
    s->data[8] = 0;
    s->data[9] = 0;
    {
        unsigned short mode = 0x81A4U;
        memcpy(s->data + 8, &mode, sizeof(mode));
    }
    memcpy(s->data + 12, name, 59);
    strcpy(s->data + 80, "1000");
    strcpy(s->data + 89, "100");
    put_u32(s->data + UFSD_DIRREAD_RLEN, token);
}

static void
test_long_names(void)
{
    UFS            *ufs;
    UFSDDESC       *dd;
    const UFSDLIST *e;
    UFSDLIST        st;
    char            full[UFS_FNAME_MAX + 1];
    char            path[300];
    STEP           *s;

    printf("\n--- names of up to 255 characters ---\n");

    ufs = new_session();
    if (!ufs) return;

    memset(full, 'n', UFS_FNAME_MAX);
    full[UFS_FNAME_MAX] = '\0';

    /* One short and one long entry: the long one costs one more request. */
    begin();
    s_ok_u32(5U);
    s_dirent(11U, 10U, 0x81A4U, "short");
    s_dirent_long(12U, full, 4096U);
    s = s_resp(UFS_FNAME_MAX + 1U);
    strcpy(s->data, full);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    EXPECT_CALLS(5, "diropen with a long name");
    CHECK(dd != NULL, "long: handle");
    if (dd) {
        CHECK_EQ(g_seen[3].func, UFSREQ_DIRNAME, "long: DIRNAME after the cut DIRREAD");
        CHECK_EQ(g_seen[3].data_len, 8U, "long: DIRNAME is fd and position");
        CHECK_EQ(get_u32(g_seen[3].data), 5, "long: DIRNAME names the fd");
        CHECK_EQ(get_u32(g_seen[3].data + 4), 4096, "long: DIRNAME carries the position DIRREAD gave");
        e = ufs_dirread(dd);
        CHECK(e && strcmp(e->name, full) == 0 && strlen(e->name) == 255U,
              "long: the entry has its whole name");
        CHECK(e && e->inode_number == 12U && e->filesize == 77U
              && strcmp(e->owner, "1000") == 0, "long: and the rest of its fields");
        e = ufs_dirread(dd);
        CHECK(e && strcmp(e->name, "short") == 0, "long: the short entry");
        CHECK(ufs_dirread(dd) == NULL, "long: end of directory");
        begin();
        s_ok_u32(0U);
        ufs_dirclose(&dd);
    }

    /* DIRNAME fails: the open fails, the handle is closed. */
    begin();
    s_ok_u32(5U);
    s_dirent_long(12U, full, 4096U);
    s_rc(UFSD_RC_NOFILE);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd == NULL, "long: a failed DIRNAME fails the open");
    CHECK_EQ(g_seen[3].func, UFSREQ_DIRCLOSE, "long: and the server handle is closed");

    /* A DIRNAME answer without its NUL, or longer than a name can be. */
    begin();
    s_ok_u32(5U);
    s_dirent_long(12U, full, 4096U);
    s = s_resp(10U);
    memset(s->data, 'x', 10);
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd == NULL, "long: a name without its NUL fails the open");
    begin();
    s_ok_u32(5U);
    s_dirent_long(12U, full, 4096U);
    s = s_resp(UFS_FNAME_MAX + 2U > UFSREQ_MAX_INLINE ? UFSREQ_MAX_INLINE : UFS_FNAME_MAX + 2U);
    memset(s->data, 'x', s->data_len - 1U);
    s->data[s->data_len - 1U] = '\0';
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    CHECK(dd == NULL || strlen(ufs_dirread(dd)->name) <= UFS_FNAME_MAX,
          "long: a name never exceeds 255 characters");
    if (dd) {
        begin();
        s_ok_u32(0U);
        ufs_dirclose(&dd);
    }

    /* A short answer of 98 bytes is what it always was. */
    begin();
    s_ok_u32(5U);
    s_dirent(11U, 10U, 0x81A4U, "plain");
    s_ok_u32(0U);
    dd = ufs_diropen(ufs, "/", "*");
    EXPECT_CALLS(3, "diropen, short names only");
    if (dd) {
        begin();
        s_ok_u32(0U);
        ufs_dirclose(&dd);
    }

    /* STAT: the name comes from the path. */
    memset(path, 'p', 100);
    memcpy(path, "/dir/", 5);
    path[100] = '\0';
    begin();
    s_dirent_long(9U, path + 5, UFSD_STAT_NOTOKEN);
    CHECK_EQ(ufs_stat(ufs, path, &st), UFSD_RC_OK, "stat of a long name: ok");
    CHECK(strcmp(st.name, path + 5) == 0 && strlen(st.name) == 95U,
          "stat of a long name: the last component of the path");
    memset(path, 'q', 255);
    path[255] = '\0';
    begin();
    s_dirent_long(9U, path, UFSD_STAT_NOTOKEN);
    CHECK_EQ(ufs_stat(ufs, path, &st), UFSD_RC_OK, "stat of a name of 255: ok");
    CHECK(strcmp(st.name, path) == 0, "stat of a name of 255: its name");
    begin();
    path[0] = '/';
    path[10] = '/';
    s_dirent_long(9U, path + 11, UFSD_STAT_NOTOKEN);
    CHECK_EQ(ufs_lstat(ufs, path, &st), UFSD_RC_OK, "lstat of a long name: ok");
    CHECK(strcmp(st.name, path + 11) == 0, "lstat: the name after the last slash");
    path[254] = '/';
    path[255] = '\0';
    begin();
    s_dirent_long(9U, path + 11, UFSD_STAT_NOTOKEN);
    CHECK_EQ(ufs_stat(ufs, path, &st), UFSD_RC_OK, "stat with a trailing slash: ok");
    CHECK(strlen(st.name) == 243U, "a trailing slash is not part of the name");

    close_session(&ufs);
}

/* ============================================================
** FLOCK on the wire (#290)
** ============================================================ */

static void
test_flock_wire(void)
{
    UFS     *ufs;
    UFSFILE *fp;
    UFSFILE  junk;

    printf("\n--- FLOCK on the wire (#290) ---\n");

    ufs = new_session();
    if (!ufs) return;

    fp = open_file(ufs, "w");
    if (fp) {
        /* fd and op, nothing else */
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_EX), UFSD_RC_OK, "flock: ok");
        EXPECT_CALLS(1, "flock");
        CHECK_EQ(g_seen[0].func, UFSREQ_FLOCK, "flock: function code");
        CHECK_EQ(UFSREQ_FLOCK, 0x0026U, "flock: the code is 0x0026");
        CHECK_EQ(g_seen[0].token, TOKEN, "flock: session token");
        CHECK_EQ(g_seen[0].data_len, 8U, "flock: data_len");
        CHECK_EQ(get_u32(g_seen[0].data), 7U, "flock: fd");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 2U, "flock: exclusive is 2");
        CHECK_EQ(ufs_ferror(fp), 0, "flock: no error on the handle");

        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_SH), UFSD_RC_OK, "flock: shared");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 1U, "flock: shared is 1");
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_OK,
                 "flock: exclusive, no wait");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 6U, "flock: EX|NB is 6");
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_UN), UFSD_RC_OK, "flock: unlock");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 8U, "flock: unlock is 8");

        /* the op goes to the server as it is: it judges it */
        begin();
        s_rc(UFSD_RC_INVALID);
        CHECK_EQ(ufs_flock(fp, 0U), UFSD_RC_INVALID, "flock: a bad op is the server's INVALID");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 0U, "flock: op 0 sent as it is");

        /* the answers come back as the code, and the handle stays usable */
        begin();
        s_rc(UFSD_RC_WOULDBLOCK);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_EX | UFS_LOCK_NB), UFSD_RC_WOULDBLOCK,
                 "flock: locked by another handle");
        CHECK_EQ(ufs_ferror(fp), 0, "flock: WOULDBLOCK is not a sticky error");
        begin();
        s_rc(UFSD_RC_NOREQ);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_EX), UFSD_RC_NOREQ, "flock: too many waiting");
        begin();
        s_rc(UFSD_RC_BUSY);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_EX), UFSD_RC_BUSY, "flock: another call waits");
        begin();
        s_rc(UFSD_RC_BADFD);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_EX), UFSD_RC_BADFD, "flock: closed while waiting");
        CHECK_EQ(ufs_ferror(fp), 0, "flock: BADFD from the server is not sticky either");

        /* the transport fails */
        begin();
        s_transport(SSRTDIST);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_SH), -1, "flock: transport failure");
        begin();
        s_refused(8);
        CHECK(ufs_flock(fp, UFS_LOCK_SH) != UFSD_RC_OK, "flock: refused by the SVC routine");

        /* write-behind goes first, in its own request, so that whoever gets
        ** the file next reads it */
        begin();
        ufs_fputc('a', fp);
        ufs_fputc('b', fp);
        CHECK_EQ(g_ncall, 0, "flock: fputc sends nothing yet");
        s_ok_u32(2U);
        s_ok_u32(0U);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_UN), UFSD_RC_OK, "flock: unlock with pending bytes");
        EXPECT_CALLS(2, "unlock after fputc");
        CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "flock: the pending bytes are written first");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 2U, "flock: both bytes");
        CHECK_EQ(g_seen[1].func, UFSREQ_FLOCK, "flock: then the unlock");
        CHECK_EQ(fp->wbuf_len, 0U, "flock: write-behind buffer empty");

        /* a failed flush stops the call */
        begin();
        ufs_fputc('c', fp);
        s_rc(UFSD_RC_NOSPACE);
        CHECK(ufs_flock(fp, UFS_LOCK_UN) != UFSD_RC_OK, "flock: the flush fails");
        EXPECT_CALLS(1, "flock after a failed flush");
        CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "flock: only the write was sent");

        close_file(&fp);
    }

    /* read-ahead is not touched: the bytes already read are the caller's */
    fp = open_file(ufs, "r");
    if (fp) {
        fp->rbuf_pos = 3U;
        fp->rbuf_len = 10U;
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_SH), UFSD_RC_OK, "flock: reading handle");
        CHECK_EQ(fp->rbuf_len, 10U, "flock: read-ahead kept");
        CHECK_EQ(fp->rbuf_pos, 3U, "flock: read position kept");
        close_file(&fp);
    }

    /* no handle, a handle that is not one */
    begin();
    CHECK_EQ(ufs_flock(NULL, UFS_LOCK_SH), UFSD_RC_BADFD, "flock: no handle");
    memset(&junk, 0, sizeof junk);
    junk.fd = 7;
    CHECK_EQ(ufs_flock(&junk, UFS_LOCK_SH), UFSD_RC_BADFD, "flock: no eye catcher");
    memcpy(junk.eye, "LIBUFSFP", 8);
    junk.fd = -1;
    CHECK_EQ(ufs_flock(&junk, UFS_LOCK_SH), UFSD_RC_BADFD, "flock: closed handle");
    CHECK_EQ(g_ncall, 0, "flock: nothing sent");

    /* a handle that failed earlier refuses, with that error */
    fp = open_file(ufs, "w");
    if (fp) {
        fp->flags |= LIBUFS_F_ERR;
        fp->error  = UFSD_RC_IO;
        begin();
        CHECK_EQ(ufs_flock(fp, UFS_LOCK_SH), UFSD_RC_IO, "flock: sticky error is returned");
        CHECK_EQ(g_ncall, 0, "flock: and nothing is sent");
        fp->flags &= ~LIBUFS_F_ERR;
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** FTRUNCATE on the wire (#214)
** ============================================================ */

static void
test_ftruncate_wire(void)
{
    UFS     *ufs;
    UFSFILE *fp;

    printf("\n--- FTRUNCATE on the wire (#214) ---\n");

    ufs = new_session();
    if (!ufs) return;

    fp = open_file(ufs, "w");
    if (fp) {
        /* fd and length, nothing else */
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_ftruncate(fp, 123456U), UFSD_RC_OK, "ftruncate: ok");
        EXPECT_CALLS(1, "ftruncate");
        CHECK_EQ(g_seen[0].func, UFSREQ_FTRUNCATE, "ftruncate: function code");
        CHECK_EQ(g_seen[0].token, TOKEN, "ftruncate: session token");
        CHECK_EQ(g_seen[0].data_len, 8U, "ftruncate: data_len");
        CHECK_EQ(get_u32(g_seen[0].data), 7U, "ftruncate: fd");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 123456U, "ftruncate: length");
        CHECK_EQ(ufs_ferror(fp), 0, "ftruncate: no error on the handle");

        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_ftruncate(fp, 0U), UFSD_RC_OK, "ftruncate: zero");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 0U, "ftruncate: length 0 sent");
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_ftruncate(fp, 0xFFFFFFFFU), UFSD_RC_OK, "ftruncate: 4 GB - 1");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 0xFFFFFFFFU, "ftruncate: length sent whole");

        /* a refusal comes back as the code, and the handle stays usable */
        begin();
        s_rc(UFSD_RC_ISDIR);
        CHECK_EQ(ufs_ftruncate(fp, 5U), UFSD_RC_ISDIR, "ftruncate: server rc");
        CHECK_EQ(ufs_ferror(fp), 0, "ftruncate: a refusal is not a sticky error");
        begin();
        s_rc(UFSD_RC_NOSPACE);
        CHECK_EQ(ufs_ftruncate(fp, 5U), UFSD_RC_NOSPACE, "ftruncate: server rc, NOSPACE");
        CHECK_EQ(ufs_ferror(fp), 0, "ftruncate: NOSPACE is not a sticky error");

        /* the transport fails */
        begin();
        s_transport(TR_DOWN);
        CHECK_EQ(ufs_ftruncate(fp, 5U), -1, "ftruncate: transport failure");
        begin();
        s_refused(8);
        CHECK(ufs_ftruncate(fp, 5U) != UFSD_RC_OK, "ftruncate: routine refusal");

        /* write-behind goes first, in its own request */
        begin();
        ufs_fputc('a', fp);
        ufs_fputc('b', fp);
        CHECK_EQ(g_ncall, 0, "ftruncate: fputc sends nothing yet");
        s_ok_u32(2U);
        s_ok_u32(0U);
        CHECK_EQ(ufs_ftruncate(fp, 1U), UFSD_RC_OK, "ftruncate: with pending bytes");
        EXPECT_CALLS(2, "ftruncate after fputc");
        CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "ftruncate: the pending bytes are written first");
        CHECK_EQ(get_u32(g_seen[0].data + 4), 2U, "ftruncate: both bytes");
        CHECK_EQ(g_seen[1].func, UFSREQ_FTRUNCATE, "ftruncate: then the cut");
        CHECK_EQ(fp->wbuf_len, 0U, "ftruncate: write-behind buffer empty");

        /* a failed flush stops the cut */
        begin();
        ufs_fputc('c', fp);
        s_rc(UFSD_RC_NOSPACE);
        CHECK(ufs_ftruncate(fp, 1U) != UFSD_RC_OK, "ftruncate: the flush fails");
        EXPECT_CALLS(1, "ftruncate after a failed flush");
        CHECK_EQ(g_seen[0].func, UFSREQ_FWRITE, "ftruncate: only the write was sent");

        close_file(&fp);
    }

    /* read-ahead is dropped, and an end of file seen before is forgotten */
    fp = open_file(ufs, "r");
    if (fp) {
        fp->rbuf_pos = 3U;
        fp->rbuf_len = 10U;
        fp->flags   |= LIBUFS_F_EOF;
        begin();
        s_ok_u32(0U);
        CHECK_EQ(ufs_ftruncate(fp, 5U), UFSD_RC_OK, "ftruncate: reading handle");
        CHECK_EQ(fp->rbuf_len, 0U, "ftruncate: read-ahead dropped");
        CHECK_EQ(fp->rbuf_pos, 0U, "ftruncate: read position reset");
        CHECK_EQ(ufs_feof(fp), 0, "ftruncate: end of file forgotten");
        close_file(&fp);
    }

    /* no handle, a handle that is not one */
    begin();
    CHECK_EQ(ufs_ftruncate(NULL, 5U), UFSD_RC_BADFD, "ftruncate: no handle");
    {
        UFSFILE junk;

        memset(&junk, 0, sizeof junk);
        junk.fd = 7;
        CHECK_EQ(ufs_ftruncate(&junk, 5U), UFSD_RC_BADFD, "ftruncate: no eye catcher");
        memcpy(junk.eye, "LIBUFSFP", 8);
        junk.fd = -1;
        CHECK_EQ(ufs_ftruncate(&junk, 5U), UFSD_RC_BADFD, "ftruncate: closed handle");
    }
    CHECK_EQ(g_ncall, 0, "ftruncate: nothing sent");

    /* a handle that failed earlier refuses, with that error */
    fp = open_file(ufs, "w");
    if (fp) {
        fp->flags |= LIBUFS_F_ERR;
        fp->error  = UFSD_RC_IO;
        begin();
        CHECK_EQ(ufs_ftruncate(fp, 5U), UFSD_RC_IO, "ftruncate: failed handle");
        CHECK_EQ(g_ncall, 0, "ftruncate: failed handle sends nothing");
        fp->flags &= ~LIBUFS_F_ERR;
        close_file(&fp);
    }

    close_session(&ufs);
}

/* ============================================================
** The identity calls (#288): ufs_setids, ufs_getuser
** ============================================================ */
static void
test_identity(void)
{
    UFS          *ufs;
    UFS_USER      u;
    STEP         *st;
    unsigned      groups[3] = { 10U, 20U, 30U };
    unsigned      many[UFS_MAXGROUPS + 1];
    unsigned short n;

    printf("\n--- identity: setuser, setids, getuser ---\n");

    ufs = new_session();
    if (!ufs) return;

    /* SETUSER: the old form is 18 bytes, and an authorized caller's only */
    begin();
    s_rc(UFSD_RC_PERM);
    CHECK_EQ(ufs_setuser(ufs, "IBMUSER", "SYS1"), UFSD_RC_PERM, "setuser: EPERM passed through");
    CHECK_EQ(g_seen[0].func, UFSREQ_SETUSER, "setuser: function");
    CHECK_EQ(g_seen[0].data_len, 18U, "setuser: 18 bytes, the names form");
    CHECK(strcmp(g_seen[0].data, "IBMUSER") == 0 && strcmp(g_seen[0].data + 9, "SYS1") == 0,
          "setuser: user id and group");

    /* the numeric form */
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_setids(ufs, "HERC01", "USERS", 1001U, 100U, groups, 3U), UFSD_RC_OK, "setids: ok");
    CHECK_EQ(g_seen[0].func, UFSREQ_SETUSER, "setids: function");
    CHECK_EQ(g_seen[0].data_len, 30U + 12U, "setids: 30 bytes and the three gids");
    CHECK(strcmp(g_seen[0].data, "HERC01") == 0 && strcmp(g_seen[0].data + 9, "USERS") == 0,
          "setids: the names");
    CHECK_EQ(get_u32(g_seen[0].data + 18), 1001U, "setids: uid");
    CHECK_EQ(get_u32(g_seen[0].data + 22), 100U, "setids: gid");
    memcpy(&n, g_seen[0].data + 26, 2);
    CHECK_EQ(n, 3U, "setids: count");
    CHECK(g_seen[0].data[28] == 0 && g_seen[0].data[29] == 0, "setids: the pad is zero");
    CHECK_EQ(get_u32(g_seen[0].data + 30), 10U, "setids: first gid");
    CHECK_EQ(get_u32(g_seen[0].data + 38), 30U, "setids: third gid");

    begin();
    CHECK_EQ(ufs_setids(ufs, "HERC01", NULL, 1U, 1U, many, UFS_MAXGROUPS + 1U), UFSD_RC_INVALID,
             "setids: 17 groups refused here");
    CHECK_EQ(ufs_setids(ufs, "HERC01", NULL, 1U, 1U, NULL, 2U), UFSD_RC_INVALID,
             "setids: a count with no list");
    CHECK_EQ(ufs_setids(ufs, NULL, NULL, 1U, 1U, NULL, 0U), UFSD_RC_INVALID, "setids: no user id");
    CHECK_EQ(g_ncall, 0, "setids: nothing sent");

    begin();
    s_rc(UFSD_RC_PERM);
    CHECK_EQ(ufs_setids(ufs, "HERC01", NULL, 1U, 1U, NULL, 0U), UFSD_RC_PERM, "setids: EPERM");
    CHECK_EQ(g_seen[0].data_len, 30U, "setids: no groups, 30 bytes");
    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_setids(ufs, "HERC01", NULL, 1U, 1U, NULL, 0U), -1, "setids: -1 when UFSD is not there");

    /* GETUSER */
    begin();
    st = s_resp(UFSD_GETUSER_RLEN);
    memset(st->data, 0, UFSD_GETUSER_RLEN);
    put_u32(st->data, 1000U);
    put_u32(st->data + 4, 100U);
    put_u32(st->data + 8, 50U);
    put_u32(st->data + 12, 10U);
    st->data[72] = 2;
    st->data[73] = 1;
    strcpy(st->data + 74, "IBMUSER");
    strcpy(st->data + 83, "USERS");
    memset(&u, 0xEE, sizeof u);
    CHECK_EQ(ufs_getuser(ufs, &u), UFSD_RC_OK, "getuser: ok");
    CHECK_EQ(g_seen[0].func, UFSREQ_GETUSER, "getuser: function");
    CHECK_EQ(g_seen[0].data_len, 0U, "getuser: no data");
    CHECK(u.uid == 1000U && u.gid == 100U && u.ngroups == 2U && u.source == 1U, "getuser: the numbers");
    CHECK(u.groups[0] == 50U && u.groups[1] == 10U, "getuser: the groups");
    CHECK(strcmp(u.owner, "IBMUSER") == 0 && strcmp(u.group, "USERS") == 0, "getuser: the names");

    begin();
    s_resp(UFSD_GETUSER_RLEN - 1U);
    CHECK_EQ(ufs_getuser(ufs, &u), UFSD_RC_INVALID, "getuser: a short answer is refused");
    begin();
    s_rc(UFSD_RC_BADSESS);
    CHECK_EQ(ufs_getuser(ufs, &u), UFSD_RC_BADSESS, "getuser: rc passed through");
    begin();
    s_transport(TR_DOWN);
    CHECK_EQ(ufs_getuser(ufs, &u), -1, "getuser: -1 when UFSD is not there");
    CHECK_EQ(ufs_getuser(NULL, &u), UFSD_RC_INVALID, "getuser: no handle");

    close_session(&ufs);
}

/* The directory-relative calls (ufsd#645): what goes on the wire, what is
** refused before any request is built, and the answer of a server that does
** not know the requests. */
static void
test_at_wire(void)
{
    static const char *const bad[] = { "", ".", "..", "a/b", "/a", "a/" };
    UFS      *ufs;
    UFSDDESC *dd, *at;
    UFSDDESC  other;
    char      name[UFS_FNAME_MAX + 2];

    printf("\n--- directory-relative calls ---\n");

    ufs = new_session();
    if (!ufs) return;

    /* LDIROPEN: the request of DIROPEN with another code */
    begin();
    s_ok_u32(5U);
    s_ok_u32(0U);
    dd = ufs_ldiropen(ufs, "/d");
    EXPECT_CALLS(2, "ldiropen");
    CHECK(dd != NULL, "ldiropen: handle");
    CHECK_EQ(g_seen[0].func, 0x0044, "ldiropen: LDIROPEN");
    CHECK_EQ(g_seen[0].data_len, 3, "ldiropen: path and NUL");
    CHECK(memcmp(g_seen[0].data, "/d", 3) == 0, "ldiropen: the path");
    if (!dd) {
        close_session(&ufs);
        return;
    }

    {
        char longpath[UFSREQ_MAX_INLINE + 1];

        memset(longpath, 'p', UFSREQ_MAX_INLINE);
        longpath[UFSREQ_MAX_INLINE] = '\0';
        begin();
        CHECK(ufs_ldiropen(ufs, longpath) == NULL, "ldiropen long: refused");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "ldiropen long: last_rc");
        EXPECT_CALLS(0, "ldiropen long");
    }

    /* DIROPENAT: the fd in one byte, the name without a NUL */
    begin();
    s_ok_u32(6U);
    s_dirent(11U, 10U, 0x81A4U, "x");
    s_ok_u32(0U);
    at = ufs_diropenat(ufs, dd, "sub");
    EXPECT_CALLS(3, "diropenat");
    CHECK(at != NULL, "diropenat: handle");
    CHECK_EQ(g_seen[0].func, 0x0045, "diropenat: DIROPENAT");
    CHECK_EQ(g_seen[0].data_len, 4, "diropenat: fd and three characters");
    CHECK(memcmp(g_seen[0].data, "\005sub", 4) == 0, "diropenat: fd and name");
    CHECK_EQ(get_u32(g_seen[1].data), 6, "diropenat: reads the new handle");
    if (at) {
        CHECK(ufs_dirread(at) != NULL, "diropenat: its entries");
        begin();
        s_ok_u32(0U);
        ufs_dirclose(&at);
    }

    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_removeat(ufs, dd, "x"), UFSD_RC_OK, "removeat: ok");
    CHECK_EQ(g_seen[0].func, 0x0037, "removeat: REMOVEAT");
    CHECK_EQ(g_seen[0].data_len, 2, "removeat: length");
    CHECK(memcmp(g_seen[0].data, "\005x", 2) == 0, "removeat: fd and name");

    begin();
    s_rc(UFSD_RC_NOTEMPTY);
    CHECK_EQ(ufs_rmdirat(ufs, dd, "s"), UFSD_RC_NOTEMPTY, "rmdirat: the server's rc");
    CHECK_EQ(g_seen[0].func, 0x0038, "rmdirat: RMDIRAT");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTEMPTY, "rmdirat: last_rc");

    /* 255 characters fill the inline area to the last byte; 256 are refused */
    memset(name, 'n', UFS_FNAME_MAX);
    name[UFS_FNAME_MAX] = '\0';
    begin();
    s_rc(UFSD_RC_OK);
    CHECK_EQ(ufs_removeat(ufs, dd, name), UFSD_RC_OK, "255: sent");
    CHECK_EQ(g_seen[0].data_len, UFSREQ_MAX_INLINE, "255: fd and 255 characters");
    CHECK(memcmp(g_seen[0].data + 1, name, UFS_FNAME_MAX) == 0, "255: whole name");
    memset(name, 'n', UFS_FNAME_MAX + 1);
    name[UFS_FNAME_MAX + 1] = '\0';
    begin();
    CHECK_EQ(ufs_removeat(ufs, dd, name), UFSD_RC_NAMETOOLONG, "256: refused");
    EXPECT_CALLS(0, "256: no request");

    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        begin();
        CHECK_EQ(ufs_removeat(ufs, dd, bad[i]), UFSD_RC_INVALID, "name: removeat");
        CHECK_EQ(ufs_rmdirat(ufs, dd, bad[i]), UFSD_RC_INVALID, "name: rmdirat");
        CHECK(ufs_diropenat(ufs, dd, bad[i]) == NULL, "name: diropenat");
        CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "name: diropenat, last_rc");
        EXPECT_CALLS(0, "name: no request");
    }

    /* a handle of another session names another directory here */
    other = *dd;
    other.token ^= 1U;
    begin();
    CHECK_EQ(ufs_removeat(ufs, &other, "x"), UFSD_RC_BADFD, "other session: refused");
    EXPECT_CALLS(0, "other session: no request");

    /* a server before 2.1.0 */
    begin();
    s_rc(UFSD_RC_NOTIMPL);
    s_rc(UFSD_RC_NOTIMPL);
    s_rc(UFSD_RC_NOTIMPL);
    s_rc(UFSD_RC_NOTIMPL);
    CHECK(ufs_ldiropen(ufs, "/d") == NULL, "old server: ldiropen");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_NOTIMPL, "old server: ldiropen rc");
    CHECK(ufs_diropenat(ufs, dd, "s") == NULL, "old server: diropenat");
    CHECK_EQ(ufs_removeat(ufs, dd, "x"), UFSD_RC_NOTIMPL, "old server: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, dd, "s"), UFSD_RC_NOTIMPL, "old server: rmdirat");
    EXPECT_CALLS(4, "old server");

    begin();
    s_ok_u32(0U);
    ufs_dirclose(&dd);

    /* a closed handle is NULL, not a bad fd */
    begin();
    CHECK_EQ(ufs_removeat(ufs, dd, "x"), UFSD_RC_INVALID, "closed: removeat");
    CHECK_EQ(ufs_rmdirat(ufs, dd, "s"), UFSD_RC_INVALID, "closed: rmdirat");
    CHECK(ufs_diropenat(ufs, dd, "s") == NULL, "closed: diropenat");
    CHECK_EQ(ufs_last_rc(ufs), UFSD_RC_INVALID, "closed: diropenat, last_rc");
    EXPECT_CALLS(0, "closed: no request");

    close_session(&ufs);
}

int
main(void)
{
    printf("=== TSTLIBUF: libufs through a stubbed transport ===\n");

    test_stub_conditions();
    test_wire();
    test_permissions();
    test_transport_failure();
    test_svc_refusal();
    test_server_error();
    test_short_response();
    test_success();
    test_error_propagation();
    test_write_pool_empty();
    test_path_limit();
    test_read_pool_empty();
    test_path_limit_others();
    test_dirlist_order();
    test_symlinks();
    test_names_wire();
    test_long_names();
    test_ftruncate_wire();
    test_flock_wire();
    test_identity();
    test_at_wire();

    CHECK_EQ(g_badcall, 0, "every UFSCALL libufs built was well formed");

    return mbt_test_summary("TSTLIBUF");
}
