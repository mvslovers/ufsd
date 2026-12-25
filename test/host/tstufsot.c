/* TSTUFSOT - an open for writing that fails must not leave a block of the file
** free while its inode on the disk still names it (#462)
**
** The open of an existing file for writing empties it: it frees the blocks and
** writes the inode.  Each run fails one thing inside that one request, the
** n-th read, the n-th write or the n-th allocation, for every n the request
** has, over files with direct blocks only, with a short last fragment and with
** single and double indirect blocks.  Then a second file is written until the
** volume is full.
**
** What is checked is the image, not the mount:
**  - before every write of the open and after it: no fragment an inode names
**    is free or named twice (the server may end at any of these points);
**  - after the second file: the same, the second file reads back, and the
**    first one is empty or still what it was.
** Blocks that nobody names and that are not free are allowed (fsck_ffs gets
** them back), but not on a disk marked clean.
**
** Each run is made twice: the server goes on after the failed open, or it
** ends there (what was only in storage is lost) and the disk is mounted again.
**
** Runs on the host only, over the RAM volume of ufsvol.h.
*/

#include "ufsvol.h"

/* ---- the failure of one run -------------------------------------------- */

enum { F_READ, F_WRITE, F_ALLOC, F_KINDS };

static const char *const g_kind_name[F_KINDS] = { "read", "write", "alloc" };

static int      g_kind;                 /* what fails                        */
static unsigned g_nth;                  /* which one, 1-based                */
static unsigned g_seen;                 /* how many there were               */
static unsigned g_hit;                  /* the failure happened              */
static int      g_armed;                /* inside the open                   */
static unsigned g_shared_on_way;        /* bad states of the disk in the open */

static int
nth_is_it(int kind)
{
    if (!g_armed || kind != g_kind) return 0;
    g_seen++;
    if (g_seen != g_nth) return 0;
    g_hit = 1U;
    return 1;
}

static void
look_at_disk(void)
{
    g_chk_quiet = 1;
    (void)check_image("on the way");
    g_chk_quiet = 0;
    if (g_chk_shared != 0U) g_shared_on_way++;
}

static int
on_read(unsigned sector)
{
    (void)sector;
    return nth_is_it(F_READ);
}

/* Asked before the write: the image is what the disk holds if the server ends
** here. */
static int
on_write(unsigned sector, const void *buf)
{
    (void)sector;
    (void)buf;
    if (g_armed) look_at_disk();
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

/* ---- the files ---------------------------------------------------------- */

typedef struct shape {
    const char *name;
    unsigned    nrec;                   /* records of the volume             */
    unsigned    size;                   /* bytes of the first file           */
} SHAPE;

static const SHAPE g_shapes[] = {
    { "direct blocks",        512U, 3U * BSZ },
    { "short last fragment",  512U, 2U * BSZ + 100U },
    { "single indirect",      512U, 20U * BSZ + 100U },
    { "double indirect",     1536U, (12U + 1024U + 3U) * BSZ },
};

static unsigned char *g_snap;           /* the volume with the first file    */

static void
make_volume(const SHAPE *s)
{
    UFS *ufs = start_work(s->nrec);

    CHECK(ufs != NULL && put_file(ufs, "/w/a", s->size, 1) == s->size,
          "the first file is written");
    ufsfree(&ufs);
    unmount_vol();
    free(g_snap);
    g_snap = (unsigned char *)malloc((size_t)s->nrec * BSZ);
    memcpy(g_snap, g_img, (size_t)s->nrec * BSZ);
}

/* The server ends: what was not written is lost. */
static void
server_ends(void)
{
    ufsd_cg_discard(&g_disk);
    ufsd_bc_discard(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

static void
server_stops(void)
{
    (void)ufsd_fs_close(&g_disk);
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

/* ---- the runs ------------------------------------------------------------ */

typedef struct tally {
    unsigned runs;
    unsigned failed_opens;
    unsigned on_way;        /* runs with a bad disk during or after the open */
    unsigned at_end;        /* runs with a bad disk after the second file    */
    unsigned second_bad;    /* the second file does not read back            */
    unsigned first_bad;     /* the first one is neither empty nor itself     */
    unsigned lost_clean;    /* blocks lost and the disk says clean           */
} TALLY;

/* One run.  Returns 0 when the open has no n-th read, write or allocation:
** then nothing failed. */
static int
one_run(const SHAPE *s, int ends, TALLY *t)
{
    UFSD_DINODE d;
    UFS        *ufs;
    unsigned    errors;
    unsigned    len;
    int         fd;

    memcpy(g_img, g_snap, (size_t)s->nrec * BSZ);
    if (!mount_vol()) {
        CHECK(0, "the volume is mounted");
        return 0;
    }

    g_seen          = 0U;
    g_hit           = 0U;
    g_shared_on_way = 0U;
    g_rfail = on_read;
    g_wfail = on_write;
    g_armed = 1;
    fd = srv_open("/w/a");
    g_armed = 0;
    g_rfail = NULL;
    g_wfail = NULL;

    look_at_disk();
    if (ends) {
        server_ends();
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    }

    /* the second file takes every block that is free */
    ufs = ufsnew();
    len = put_file(ufs, "/w/b", s->nrec * BSZ, 2);
    ufsfree(&ufs);
    server_stops();

    g_chk_quiet = 1;
    errors = check_image("at the end");
    g_chk_quiet = 0;
    t->runs++;
    if (fd < 0) t->failed_opens++;
    if (g_shared_on_way != 0U) t->on_way++;
    if (g_chk_shared != 0U) t->at_end++;
    if (errors != 0U && g_img[F2_SB_AT + SB_CLEAN] != 0U) t->lost_clean++;

    /* nothing failed: the file was opened, emptied, and no block is lost */
    if (!g_hit) {
        CHECK(fd >= 0, "without a failure the open works");
        CHECK_EQ(errors, 0U, "without a failure every block is accounted for");
    }

    if (!mount_vol()) {
        CHECK(0, "the volume is mounted for the look at the files");
        return 0;
    }
    ufs = ufsnew();
    if (len == 0U || check_file_keep(ufs, "/w/b", len, len, 2) != 0U)
        t->second_bad++;
    if (inode_of(ufs, "/w/a", &d) != 0
        || (d.filesize != 0U
            && (d.filesize != s->size
                || check_file_keep(ufs, "/w/a", s->size, s->size, 1) != 0U))
        || (!g_hit && d.filesize != 0U))
        t->first_bad++;
    ufsfree(&ufs);
    server_stops();
    return g_hit != 0U;
}

static void
runs_of(const SHAPE *s, unsigned bc_max, int ends)
{
    TALLY    t;
    unsigned n[F_KINDS];
    char     how[120];
    char     msg[200];

    memset(&t, 0, sizeof t);
    g_bc_max = bc_max;
    for (g_kind = 0; g_kind < F_KINDS; g_kind++) {
        for (g_nth = 1U; g_nth < 500U; g_nth++)
            if (!one_run(s, ends, &t)) break;
        n[g_kind] = g_nth - 1U;
    }
    g_bc_max = 0U;

    snprintf(how, sizeof how, "%s, %u buffers, the server %s", s->name,
             bc_max, ends ? "ends" : "goes on");
    printf("  %s:", how);
    for (unsigned i = 0; i < F_KINDS; i++)
        printf(" %u %ss", n[i], g_kind_name[i]);
    printf("; %u failed opens; bad disk %u on the way, %u at the end\n",
           t.failed_opens, t.on_way, t.at_end);

    snprintf(msg, sizeof msg, "%s: reads, writes and allocations were failed", how);
    CHECK(n[F_READ] > 0U && n[F_WRITE] > 0U && n[F_ALLOC] > 0U
          && t.failed_opens > 0U, msg);
    snprintf(msg, sizeof msg, "%s: the disk never names a free block in the "
             "open", how);
    CHECK_EQ(t.on_way, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no block is in two files or named and free "
             "at the end", how);
    CHECK_EQ(t.at_end, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the second file reads back", how);
    CHECK_EQ(t.second_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the first file is empty or unchanged", how);
    CHECK_EQ(t.first_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: no disk with lost blocks says clean", how);
    CHECK_EQ(t.lost_clean, 0U, msg);
}

int
main(void)
{
    for (unsigned i = 0; i < sizeof g_shapes / sizeof g_shapes[0]; i++) {
        make_volume(&g_shapes[i]);
        runs_of(&g_shapes[i], 8U, 0);
        runs_of(&g_shapes[i], 8U, 1);
        /* one buffer: records are written in the middle of the request */
        runs_of(&g_shapes[i], 1U, 0);
        runs_of(&g_shapes[i], 1U, 1);
    }
    free(g_snap);
    free(g_img);
    return mbt_test_summary("TSTUFSOT");
}
