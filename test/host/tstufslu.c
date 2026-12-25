/* TSTUFSLU - a name that cannot be looked up is not "not there" (#393)
**
** A lookup that cannot read the directory, for a failed read or for want of
** its work buffer, used to answer "no such entry".  A request that creates a
** name then added it although it was there, and the directory held the name
** twice.  Each case runs one request on names that exist and fails one read,
** or one allocation, per run: the request answers UFSD_RC_IO, adds no entry
** and leaves no name in a directory twice.  The same for the two walks of the
** mount, which no request runs: ufsd_mkdir_p() and ufsd_path_lookup().
**
** Runs on the host only, over the RAM volume of ufsvol.h; the format 2
** modules are compiled through clalloc.c.
*/

#include "ufsvol.h"

#define NREC      4096U

/* ---- which read, or which allocation, fails ---------------------------- */

static unsigned g_nth;                  /* counted from 1, 0 is never        */
static unsigned g_seen;
static unsigned g_hits;

static int
fail_read_nth(unsigned sector)
{
    (void)sector;
    if (++g_seen != g_nth) return 0;
    g_hits++;
    return 1;
}

static int      g_alloc_on;             /* count the allocations now         */

static int
no_storage(void)
{
    if (!g_alloc_on || ++g_seen != g_nth) return 0;
    g_hits++;
    return 1;
}

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

void *
cl_malloc(size_t n)
{
    return no_storage() ? NULL : malloc(n);
}

void *
cl_calloc(size_t n, size_t size)
{
    return no_storage() ? NULL : calloc(n, size);
}

/* ---- the tree ---------------------------------------------------------- */

/* The inode of `name` in the directory `dir`, *count the entries of that
** name, *total all entries.  The directory is read with nothing failing. */
static unsigned
entry(unsigned dir, const char *name, unsigned *count, unsigned *total)
{
    UFSD_DINODE  dino;
    UFSD_DIRITEM item;
    unsigned     pos = 0U;
    unsigned     ino = 0U;

    *count = 0U;
    if (total) *total = 0U;
    if (ufsd_fs_ino_read(&g_disk, dir, &dino) != UFSD_RC_OK) return 0U;
    while (ufsd_fs_dir_next(&g_disk, &dino, &pos, &item) == UFSD_RC_OK) {
        if (total) (*total)++;
        if (strcmp(item.name, name) != 0) continue;
        (*count)++;
        ino = item.ino;
    }
    return ino;
}

static unsigned g_ino_a;                /* /a, a file                        */
static unsigned g_ino_b;                /* /b, a file                        */
static unsigned g_ino_d;                /* /d, a directory                   */
static unsigned g_ino_f;                /* /d/f, a file                      */
static unsigned g_nroot;                /* entries of the root               */
static unsigned g_nsub;                 /* entries of /d                     */

/* A new volume with the tree, mounted again with empty caches of one record. */
static void
start(int buffered)
{
    unsigned count;
    UFS     *ufs;

    g_bc_max = 1U;
    g_cg_max = 1U;
    format(NREC);
    ufs = ufsnew();
    CHECK(ufs != NULL && put_file(ufs, "/a", 3000U, 1) == 3000U
          && put_file(ufs, "/b", 2000U, 2) == 2000U
          && ufs_mkdir(ufs, "/d") == UFSD_RC_OK
          && put_file(ufs, "/d/f", 1000U, 3) == 1000U,
          "the tree is written");
    ufsfree(&ufs);
    unmount_vol();
    CHECK(mount_vol(), "mounted with empty caches");

    g_ino_a = entry(UFSD_ROOT_INO, "a", &count, &g_nroot);
    g_ino_b = entry(UFSD_ROOT_INO, "b", &count, NULL);
    g_ino_d = entry(UFSD_ROOT_INO, "d", &count, NULL);
    g_ino_f = entry(g_ino_d, "f", &count, &g_nsub);

    unmount_vol();                      /* and the caches are empty again    */
    CHECK(mount_vol(), "mounted");
    if (!buffered)
        CHECK(ufsd_bc_detach(&g_stc, &g_disk) == UFSD_RC_OK && !g_disk.bc,
              "the mount runs without a block buffer");
}

static void
stop(void)
{
    (void)ufsd_fs_close(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
    g_bc_max = 0U;
    g_cg_max = 0U;
}

/* ---- the requests ------------------------------------------------------ */

/* Nothing fails from here on. */
static void
no_failure(void)
{
    g_alloc_on = 0;
    g_rfail    = NULL;
}

/* The answer is that of the open: the close has none to give, so nothing is
** failed in it. */
static int
open_write(UFS *ufs, const char *path)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");

    no_failure();
    if (!fp) return ufs_last_rc(ufs);
    ufs_fclose(&fp);
    return UFSD_RC_OK;
}

static int do_mkdir_d(UFS *u)     { return ufs_mkdir(u, "/d"); }
static int do_open_a(UFS *u)      { return open_write(u, "/a"); }
static int do_open_f(UFS *u)      { return open_write(u, "/d/f"); }
static int do_symlink_a(UFS *u)   { return ufs_symlink(u, "/b", "/a"); }
static int do_rename_a_b(UFS *u)  { return ufs_rename(u, "/a", "/b"); }

/* The mount makes the directory of a mount point (UFSD122W on an error)... */
static int do_mkdir_p_d(UFS *u)   { (void)u; return ufsd_fs_mkdir_p(&g_disk, "/d"); }
static int do_mkdir_p_new(UFS *u)
{ (void)u; return ufsd_fs_mkdir_p(&g_disk, "/d/new/sub"); }

/* ... and then looks it up (UFSD126W).  An answer of 0 after a failure would
** be "not there". */
static int
do_path(UFS *u)
{
    unsigned ino = 0U;
    int      rc;

    (void)u;
    rc = ufsd_fs_path_lookup(&g_disk, UFSD_ROOT_INO, "/d/f", NULL, NULL, &ino);
    if (rc != UFSD_RC_OK) return ino == 0U ? rc : UFSD_RC_INVALID;
    return ino == g_ino_f ? UFSD_RC_OK : UFSD_RC_NOFILE;
}

typedef struct request REQUEST;
struct request {
    const char *name;
    int       (*run)(UFS *ufs);
    int         rc;                     /* the answer when nothing fails     */
};

static const REQUEST g_requests[] = {
    { "mkdir /d",               do_mkdir_d,    UFSD_RC_EXIST },
    { "open /a for writing",    do_open_a,     UFSD_RC_OK    },
    { "open /d/f for writing",  do_open_f,     UFSD_RC_OK    },
    { "symlink /a",             do_symlink_a,  UFSD_RC_EXIST },
    { "rename /a over /b",      do_rename_a_b, UFSD_RC_OK    },
    { "mkdir_p /d",             do_mkdir_p_d,  UFSD_RC_OK    },
    { "path lookup of /d/f",    do_path,       UFSD_RC_OK    },
};

typedef struct tally TALLY;
struct tally {
    unsigned runs;
    unsigned answered;                  /* not UFSD_RC_IO                    */
    unsigned twice;                     /* a name is in a directory twice    */
    unsigned added;                     /* a directory has more entries      */
};

/* What the tree looks like after a run. */
static void
look(TALLY *t)
{
    unsigned na, nb, nd, nf, nroot, nsub;

    (void)entry(UFSD_ROOT_INO, "a", &na, &nroot);
    (void)entry(UFSD_ROOT_INO, "b", &nb, NULL);
    (void)entry(UFSD_ROOT_INO, "d", &nd, NULL);
    (void)entry(g_ino_d, "f", &nf, &nsub);

    if (na > 1U || nb > 1U || nd > 1U || nf > 1U) t->twice++;
    if (nroot > g_nroot || nsub > g_nsub) t->added++;
}

static void
each_failure(const REQUEST *r, int buffered, int alloc)
{
    TALLY t = { 0U, 0U, 0U, 0U };
    char  how[100];
    char  msg[160];

    snprintf(how, sizeof how, "%s, %s block buffer, one failed %s", r->name,
             buffered ? "with" : "without", alloc ? "allocation" : "read");
    for (unsigned n = 1U; ; n++) {
        UFS *ufs;
        int  rc;

        start(buffered);
        ufs = ufsnew();
        CHECK(ufs != NULL, "session");
        if (!ufs) return;

        g_nth = n;
        g_seen = 0U;
        g_hits = 0U;
        if (alloc) g_alloc_on = 1;
        else       g_rfail    = fail_read_nth;
        rc = r->run(ufs);
        no_failure();
        ufsfree(&ufs);

        if (g_hits == 0U) {             /* there is no n-th one */
            snprintf(msg, sizeof msg, "%s: nothing failed, the usual answer",
                     how);
            CHECK_EQ(rc, r->rc, msg);
            stop();
            break;
        }
        t.runs++;
        if (rc != UFSD_RC_IO) t.answered++;
        look(&t);
        stop();
    }

    printf("  %s: %u runs, %u not answered with 52, %u with a name twice\n",
           how, t.runs, t.answered, t.twice);
    snprintf(msg, sizeof msg, "%s: the request gets that far", how);
    CHECK(t.runs > 0U, msg);
    snprintf(msg, sizeof msg, "%s: every run answers UFSD_RC_IO", how);
    CHECK_EQ(t.answered, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no name is in a directory twice", how);
    CHECK_EQ(t.twice, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no entry is added", how);
    CHECK_EQ(t.added, 0U, msg);
}

/* mkdir_p below an existing directory: no run leaves a name twice, and OK
** says that both directories are there.  A run can end well in spite of the
** failure: the allocator passes on to the next group when it cannot read one.
** A failure after the first new directory leaves what was made before it. */
static void
each_failure_new(int buffered, int alloc)
{
    unsigned runs = 0U, refused = 0U, twice = 0U, short_ok = 0U;
    char     how[100];
    char     msg[160];

    snprintf(how, sizeof how, "mkdir_p /d/new/sub, %s block buffer, one failed "
             "%s", buffered ? "with" : "without",
             alloc ? "allocation" : "read");
    for (unsigned n = 1U; ; n++) {
        TALLY    t = { 0U, 0U, 0U, 0U };
        unsigned nnew, nnewsub = 0U, nsub, ino;
        unsigned hits;
        int      rc;

        start(buffered);
        g_nth = n;
        g_seen = 0U;
        g_hits = 0U;
        if (alloc) g_alloc_on = 1;
        else       g_rfail    = fail_read_nth;
        rc = do_mkdir_p_new(NULL);
        no_failure();
        hits = g_hits;

        look(&t);
        ino = entry(g_ino_d, "new", &nnew, &nsub);
        if (ino != 0U) (void)entry(ino, "sub", &nnewsub, NULL);
        twice += t.twice + (nnew > 1U || nnewsub > 1U ? 1U : 0U);
        if (rc == UFSD_RC_OK && (nnew != 1U || nnewsub != 1U)) short_ok++;
        stop();

        if (hits == 0U) {               /* there is no n-th one */
            snprintf(msg, sizeof msg, "%s: nothing failed, OK", how);
            CHECK_EQ(rc, UFSD_RC_OK, msg);
            break;
        }
        runs++;
        if (rc != UFSD_RC_OK) refused++;
    }

    printf("  %s: %u runs, %u refused\n", how, runs, refused);
    snprintf(msg, sizeof msg, "%s: the walk gets that far", how);
    CHECK(refused > 0U, msg);
    snprintf(msg, sizeof msg, "%s: no name is in a directory twice", how);
    CHECK_EQ(twice, 0U, msg);
    snprintf(msg, sizeof msg, "%s: OK says both are there", how);
    CHECK_EQ(short_ok, 0U, msg);
}

int
main(void)
{
    for (unsigned i = 0; i < sizeof g_requests / sizeof g_requests[0]; i++) {
        for (int buffered = 1; buffered >= 0; buffered--) {
            each_failure(&g_requests[i], buffered, 0);
            each_failure(&g_requests[i], buffered, 1);
        }
    }
    for (int buffered = 1; buffered >= 0; buffered--) {
        each_failure_new(buffered, 0);
        each_failure_new(buffered, 1);
    }

    free(g_img);
    return mbt_test_summary("TSTUFSLU");
}
