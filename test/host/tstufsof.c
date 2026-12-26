/* TSTUFSOF - an open that fails changes nothing and holds nothing (#509)
**
** An open for writing empties an existing file, or creates a new one.  When
** the file table (256 entries, all sessions) or the descriptors of the session
** (64) are used up, the open is refused, and it has to be refused before
** either happens.  The same holds when the library gets no storage for the
** handle.  An open that fails for any other reason leaves no table entry and
** no descriptor in use, and the library keeps no handle.
**
** Runs on the host only, over the RAM volume of ufsvol.h: libufs (through
** lballoc.c), ufsd#fil.c and the layers below it are the real ones.
*/

#include "ufsvol.h"

#define NREC     512U
#define SIZE     (20U * BSZ + 100U)     /* reaches the single indirect block */
#define SESSIONS (UFSD_MAX_GFILES / UFSD_MAX_FD)

static unsigned char *g_snap;           /* the volume with /w/a and /w/d     */
static unsigned char *g_before;         /* the volume before the open        */
static UFSD_SESSION   g_other[SESSIONS];    /* who else has files open       */

/* ---- libufs: its storage and its requests ------------------------------- */

void *lb_calloc(size_t n, size_t size);
void  lb_free(void *p);
int   lb_transport(UFSCALL *u);

static int      g_lb_fail;      /* the next calloc() of libufs fails         */
static int      g_lb_live;      /* what libufs holds                         */
static unsigned g_requests;     /* requests that left the library            */
static int      g_short;        /* cut the answer of an open                 */

void *
lb_calloc(size_t n, size_t size)
{
    void *p;

    if (g_lb_fail) return NULL;
    p = calloc(n, size);
    if (p) g_lb_live++;
    return p;
}

void
lb_free(void *p)
{
    if (p) g_lb_live--;
    free(p);
}

int
lb_transport(UFSCALL *u)
{
    int rc;

    g_requests++;
    rc = libufs_transport(u);
    if (g_short && u->func == UFSREQ_FOPEN) u->data_len = 0U;
    return rc;
}

/* ---- the server's work buffers and the disk can fail -------------------- */

enum { F_READ, F_WRITE, F_ALLOC, F_KINDS };

static const char *const g_kind_name[F_KINDS] = { "read", "write", "alloc" };

static int      g_kind;                 /* what fails                        */
static unsigned g_nth;                  /* which one, 1-based, 0 nothing     */
static unsigned g_seen;                 /* how many there were               */

static int
nth_is_it(int kind)
{
    if (g_nth == 0U || kind != g_kind) return 0;
    return ++g_seen == g_nth;
}

static int
on_read(unsigned sector)
{
    (void)sector;
    return nth_is_it(F_READ);
}

static int
on_write(unsigned sector, const void *buf)
{
    (void)sector;
    (void)buf;
    return nth_is_it(F_WRITE);
}

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

void *
cl_malloc(size_t n)
{
    return nth_is_it(F_ALLOC) ? NULL : malloc(n);
}

void *
cl_calloc(size_t n, size_t size)
{
    return nth_is_it(F_ALLOC) ? NULL : calloc(n, size);
}

/* ---- the volume and the two tables --------------------------------------- */

static void
make_volume(void)
{
    UFS *ufs = start_work(NREC);

    CHECK(ufs != NULL && put_file(ufs, "/w/a", SIZE, 1) == SIZE,
          "the file is written");
    CHECK(ufs != NULL && ufs_mkdir(ufs, "/w/d") == UFSD_RC_OK, "mkdir");
    ufsfree(&ufs);
    unmount_vol();
    g_snap   = (unsigned char *)malloc((size_t)NREC * BSZ);
    g_before = (unsigned char *)malloc((size_t)NREC * BSZ);
    memcpy(g_snap, g_img, (size_t)NREC * BSZ);
}

/* The volume as it was made, mounted: nothing is open, nothing is cached. */
static UFS *
fresh(void)
{
    memcpy(g_img, g_snap, (size_t)NREC * BSZ);
    CHECK(mount_vol(), "the volume is mounted");
    return ufsnew();
}

static void
done(UFS **ufs)
{
    ufsfree(ufs);
    unmount_vol();
}

static unsigned
entries_used(void)
{
    unsigned n = 0U;

    for (unsigned i = 0; i < UFSD_MAX_GFILES; i++)
        if (g_gfiles[i].flags & UFSD_GF_USED) n++;
    return n;
}

static unsigned
descriptors_used(void)
{
    unsigned n = 0U;

    for (unsigned i = 0; i < UFSD_MAX_FD; i++)
        if (g_sess.fd_table[i].gfile_idx != UFSD_FD_UNUSED) n++;
    return n;
}

/* An open for reading on the wire, in the session g_rig_sess names. */
static int
open_read(const char *path)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func  = UFSREQ_FOPEN;
    u.token = TOKEN;
    *(unsigned *)u.data = UFSD_OPEN_READ;
    strcpy(u.data + 4, path);
    u.data_len = 4U + (unsigned)strlen(path) + 1U;
    serve(&u);
    return u.rc == UFSD_RC_OK ? *(int *)u.data : -1;
}

/* n descriptors of this session are taken. */
static void
fill_session(unsigned n)
{
    unsigned ok = 0U;

    for (unsigned i = 0; i < n; i++)
        if (open_read("/w/a") >= 0) ok++;
    CHECK_EQ(ok, n, "the session has its files open");
}

/* n entries of the file table are taken by other sessions, 64 each at most. */
static void
fill_table(unsigned n)
{
    unsigned ok = 0U;

    for (unsigned i = 0; i < n; i++) {
        unsigned s = i / UFSD_MAX_FD;

        if (i % UFSD_MAX_FD == 0U) {
            memcpy(&g_other[s], &g_sess, sizeof g_sess);
            for (unsigned fd = 0; fd < UFSD_MAX_FD; fd++)
                g_other[s].fd_table[fd].gfile_idx = UFSD_FD_UNUSED;
        }
        g_rig_sess = &g_other[s];
        if (open_read("/w/a") >= 0) ok++;
    }
    g_rig_sess = &g_sess;
    CHECK_EQ(ok, n, "the other sessions have their files open");
}

/* What the mount holds goes to the image; this is what the open must not
** change. */
static void
keep_image(void)
{
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
    memcpy(g_before, g_img, (size_t)NREC * BSZ);
}

static int
image_unchanged(void)
{
    CHECK(ufsd_fs_sync(&g_disk) == UFSD_RC_OK, "sync");
    return memcmp(g_before, g_img, (size_t)NREC * BSZ) == 0;
}

static unsigned
size_of(UFS *ufs, const char *path)
{
    UFSDLIST st;

    memset(&st, 0, sizeof st);
    CHECK(ufs_stat(ufs, path, &st) == UFSD_RC_OK, "stat");
    return st.filesize;
}

static int
absent(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st) == UFSD_RC_NOFILE;
}

/* ---- no entry, no descriptor --------------------------------------------- */

/* mine descriptors are taken in this session, others entries by other
** sessions: the open for writing is refused and nothing has changed. */
static void
refused(const char *label, unsigned mine, unsigned others)
{
    UFS     *ufs = fresh();
    const UFSFILE *fp;

    printf("  %s\n", label);
    fill_session(mine);
    fill_table(others);
    keep_image();

    fp = ufs_fopen(ufs, "/w/a", "w");
    CHECK(fp == NULL, "existing file: the open is refused");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOREQ, "existing file: NOREQ");
    CHECK_EQ(size_of(ufs, "/w/a"), SIZE, "existing file: the size is unchanged");
    CHECK(image_unchanged(), "existing file: the disk is unchanged");

    fp = ufs_fopen(ufs, "/w/new", "w");
    CHECK(fp == NULL, "new file: the open is refused");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOREQ, "new file: NOREQ");
    CHECK(absent(ufs, "/w/new"), "new file: it does not exist");
    CHECK(image_unchanged(), "new file: the disk is unchanged");

    CHECK_EQ(entries_used(), mine + others, "no table entry more");
    CHECK_EQ(descriptors_used(), mine, "no descriptor more");

    /* the content, with every handle given back */
    rig_session();
    CHECK_EQ(check_file_keep(ufs, "/w/a", SIZE, SIZE, 1), 0U,
             "existing file: the content is unchanged");
    done(&ufs);
}

/* One entry and one descriptor are left: the open works. */
static void
last_slot(const char *label, unsigned mine, unsigned others,
          const char *path)
{
    UFS     *ufs = fresh();
    UFSFILE *fp;

    printf("  %s\n", label);
    fill_session(mine);
    fill_table(others);
    fp = ufs_fopen(ufs, path, "w");
    CHECK(fp != NULL, "the last slot is given out");
    CHECK_EQ(entries_used(), mine + others + 1U, "one table entry more");
    CHECK_EQ(descriptors_used(), mine + 1U, "one descriptor more");
    ufs_fclose(&fp);
    CHECK_EQ(size_of(ufs, path), 0U, "the file is empty");
    done(&ufs);
}

/* With both tables full the other refusals are what they were. */
static void
other_refusals_when_full(void)
{
    UFS *ufs = fresh();

    printf("  full tables, other refusals\n");
    fill_session(UFSD_MAX_FD);
    fill_table(UFSD_MAX_GFILES - UFSD_MAX_FD);
    keep_image();

    CHECK(ufs_fopen(ufs, "/w/d", "w") == NULL, "a directory");
    CHECK_EQ(ufs->last_rc, UFSD_RC_ISDIR, "a directory: ISDIR");
    CHECK(ufs_fopen(ufs, "/w/none", "r") == NULL, "no such file");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOFILE, "no such file: NOFILE");
    CHECK(ufs_fopen(ufs, "/none/a", "w") == NULL, "no such directory");
    CHECK_EQ(ufs->last_rc, UFSD_RC_NOFILE, "no such directory: NOFILE");

    g_sess.uid = 100U;
    g_sess.gid = 100U;
    CHECK(ufs_fopen(ufs, "/w/a", "w") == NULL, "no write permission");
    CHECK_EQ(ufs->last_rc, UFSD_RC_EACCES, "no write permission: EACCES");
    CHECK(ufs_fopen(ufs, "/w/new", "w") == NULL, "no permission to create");
    CHECK_EQ(ufs->last_rc, UFSD_RC_EACCES, "no permission to create: EACCES");
    g_sess.uid = 0U;
    g_sess.gid = 0U;

    g_disk.mount_mode = UFSD_MOUNT_RO;
    CHECK(ufs_fopen(ufs, "/w/a", "w") == NULL, "read only");
    CHECK_EQ(ufs->last_rc, UFSD_RC_ROFS, "read only: ROFS");
    g_disk.mount_mode = UFSD_MOUNT_RW;

    CHECK(image_unchanged(), "the disk is unchanged");
    done(&ufs);
}

/* ---- no storage for the handle ------------------------------------------- */

static void
no_handle(const char *path, const char *mode)
{
    UFS     *ufs = fresh();
    const UFSFILE *fp;
    unsigned sent;
    int      live;

    printf("  no storage for the handle: %s \"%s\"\n", path, mode);
    keep_image();
    sent      = g_requests;
    live      = g_lb_live;
    g_lb_fail = 1;
    fp = ufs_fopen(ufs, path, mode);
    g_lb_fail = 0;

    CHECK(fp == NULL, "the open fails");
    CHECK_EQ(ufs->last_rc, UFSD_RC_IO, "with UFSD_RC_IO");
    CHECK_EQ(g_requests - sent, 0U, "no request goes to the server");
    CHECK_EQ(g_lb_live, live, "the library holds nothing more");
    CHECK_EQ(entries_used(), 0U, "no table entry is in use");
    CHECK_EQ(descriptors_used(), 0U, "no descriptor is in use");
    CHECK(image_unchanged(), "the disk is unchanged");
    CHECK_EQ(size_of(ufs, "/w/a"), SIZE, "the file has its size");
    CHECK(absent(ufs, "/w/new"), "the new file does not exist");
    done(&ufs);
}

/* ---- any other failure of the open --------------------------------------- */

/* The open failed: nothing is held, here or in the server. */
static void
holds_nothing(UFS *ufs, const char *path, const char *mode, const char *label)
{
    int      live = g_lb_live;
    const UFSFILE *fp = ufs_fopen(ufs, path, mode);
    char     msg[160];

    snprintf(msg, sizeof msg, "%s: the open fails", label);
    CHECK(fp == NULL, msg);
    snprintf(msg, sizeof msg, "%s: no table entry is in use", label);
    CHECK_EQ(entries_used(), 0U, msg);
    snprintf(msg, sizeof msg, "%s: no descriptor is in use", label);
    CHECK_EQ(descriptors_used(), 0U, msg);
    snprintf(msg, sizeof msg, "%s: the library holds no handle", label);
    CHECK_EQ(g_lb_live, live, msg);
}

static void
refusals_hold_nothing(void)
{
    UFS *ufs = fresh();

    printf("  refused opens hold nothing\n");
    holds_nothing(ufs, "/w/d", "w", "a directory");
    holds_nothing(ufs, "/w/none", "r", "no such file");
    g_sess.uid = 100U;
    g_sess.gid = 100U;
    holds_nothing(ufs, "/w/a", "w", "no write permission");
    holds_nothing(ufs, "/w/new", "w", "no permission to create");
    g_sess.uid = 0U;
    g_sess.gid = 0U;

    /* an answer without a descriptor: the handle is given back */
    g_short = 1;
    {
        int live = g_lb_live;

        CHECK(ufs_fopen(ufs, "/w/a", "r") == NULL, "short answer");
        CHECK_EQ(g_lb_live, live, "short answer: the handle is freed");
    }
    g_short = 0;
    done(&ufs);
}

/* The n-th read, write or allocation of the server fails, for every n the open
** has. */
static void
failures_hold_nothing(const char *path)
{
    for (g_kind = 0; g_kind < F_KINDS; g_kind++) {
        unsigned failed = 0U;
        unsigned n;
        char     label[120];

        for (n = 1U; n < 500U; n++) {
            UFS     *ufs = fresh();
            UFSFILE *fp;
            int      live = g_lb_live;
            int      hit;

            g_seen  = 0U;
            g_nth   = n;
            g_rfail = on_read;
            g_wfail = on_write;
            fp = ufs_fopen(ufs, path, "w");
            hit     = g_seen >= n;
            g_nth   = 0U;
            g_rfail = NULL;
            g_wfail = NULL;

            if (fp == NULL) {
                failed++;
                CHECK_EQ(entries_used(), 0U, "failed open: no table entry");
                CHECK_EQ(descriptors_used(), 0U, "failed open: no descriptor");
                CHECK_EQ(g_lb_live, live, "failed open: no handle");
            } else {
                ufs_fclose(&fp);
            }
            ufsfree(&ufs);
            /* the disk may be in any state the failure left: give the
            ** storage back without a look at it */
            (void)ufsd_fs_close(&g_disk);
            (void)ufsd_bc_detach(&g_stc, &g_disk);
            (void)ufsd_cg_detach(&g_stc, &g_disk);
            ufsd_f2_umount(&g_disk);
            if (!hit) break;
        }
        snprintf(label, sizeof label, "%s: opens failed (%s)", path,
                 g_kind_name[g_kind]);
        printf("  %s: %u %ss, %u failed opens\n", path, n - 1U,
               g_kind_name[g_kind], failed);
        CHECK(failed > 0U, label);
    }
}

int
main(void)
{
    make_volume();

    refused("64 files open in the session", UFSD_MAX_FD, 0U);
    refused("256 files open in all sessions", 0U, UFSD_MAX_GFILES);
    refused("both tables full", UFSD_MAX_FD, UFSD_MAX_GFILES - UFSD_MAX_FD);
    last_slot("63 files open in the session", UFSD_MAX_FD - 1U, 0U, "/w/a");
    last_slot("255 files open in all sessions", 0U, UFSD_MAX_GFILES - 1U,
              "/w/a");
    last_slot("255 files open, a new file", 0U, UFSD_MAX_GFILES - 1U,
              "/w/new");
    other_refusals_when_full();

    no_handle("/w/a", "w");
    no_handle("/w/new", "w");
    no_handle("/w/none", "r");

    refusals_hold_nothing();
    failures_hold_nothing("/w/a");
    failures_hold_nothing("/w/new");

    free(g_snap);
    free(g_before);
    free(g_img);
    return mbt_test_summary("TSTUFSOF");
}
