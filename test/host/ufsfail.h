/* UFSFAIL.H - one request of the server with one read, write or allocation
** made to fail, and a look at the disk it leaves.
**
** Shared by tstufsib.c and tstufstr.c.  Include it after ufsvol.h.  The volume
** has NREC records; a run works on /w/a, /w/v is the neighbor whose block must
** survive, /w/big is read to push everything out of the block buffer, /w/z
** takes the free blocks away and /w/b takes them all after the request.
*/
#ifndef UFSFAIL_H
#define UFSFAIL_H

#define NREC      256U
#define NIND      (BSZ / 4U)            /* pointers in an indirect block     */
#define DBL       (12U + NIND)          /* first block of the double tree    */
#define BIGLEN    (10U * BSZ)           /* /w/big: reading it evicts all     */
enum { ID_A = 1, ID_B, ID_V, ID_BIG, ID_N, ID_Z };

/* ---- the failure of one run -------------------------------------------- */

enum { F_READ, F_WRITE, F_TORN, F_STUCK, F_ALLOC, F_SPACE, F_KINDS };

static const char *const g_kind_name[F_KINDS]
    = { "read", "write", "torn write", "stuck write", "alloc", "block" };

static int      g_kind;                 /* what fails                        */
static unsigned g_nth;                  /* which one, 1-based                */
static unsigned g_seen;                 /* how many there were               */
static unsigned g_hit;                  /* the failure happened              */
static int      g_armed;                /* inside the request                */
static unsigned g_bad_on_way;           /* bad states of the disk on the way */
static unsigned g_stuck;                /* this record takes no more writes  */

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
    if (g_chk_shared != 0U) g_bad_on_way++;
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
    look_at_disk();
    if (nth_is_it(F_WRITE)) return 1;
    if (g_stuck != 0U && sector == g_stuck) return 1;
    if (nth_is_it(F_TORN) || nth_is_it(F_STUCK)) {
        memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
        if (g_kind == F_STUCK) g_stuck = sector;
        return 1;
    }
    return 0;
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

static void
pattern(unsigned char *p, unsigned pos, unsigned len, int id)
{
    for (unsigned k = 0; k < len; k++) {
        unsigned at = pos + k;

        p[k] = (unsigned char)(at * 31U + (at >> 8) + (at >> 16)
                               + (unsigned)id * 97U);
    }
}

static void
set_pos(int fd, unsigned pos)
{
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = pos;
}

/* len bytes of pattern `id` at `pos`, in one request. */
static int
write_at(int fd, unsigned pos, unsigned len, int id)
{
    unsigned char buf[CHUNK];
    unsigned      w = 0;

    pattern(buf, pos, len, id);
    set_pos(fd, pos);
    return srv_write(fd, buf, len, &w) == UFSD_RC_OK && w == len;
}

static unsigned
ptr_of(unsigned frag, unsigned i)
{
    if (frag == 0U || frag / 4U >= NREC) return 0U;
    return f2_get32(rec_at(frag) + 4U * i);
}

/* The inode of the image. */
static const unsigned char *
image_inode(unsigned ino)
{
    unsigned rec;
    unsigned off;

    f2_ino_at(g_disk.f2, BSZ, ino, &rec, &off);
    return g_img + (size_t)rec * BSZ + off;
}

/* The fragment of block lbn of the file on the image. */
static unsigned
image_block(unsigned ino, unsigned lbn)
{
    const unsigned char *di = image_inode(ino);
    unsigned             l;

    if (lbn < 12U) return f2_get32(di + DI_DB + 4U * lbn);
    l = lbn - 12U;
    if (l < NIND)
        return ptr_of(f2_get32(di + DI_DB + 4U * 12U), l);
    l -= NIND;
    return ptr_of(ptr_of(f2_get32(di + DI_DB + 4U * 13U), l / NIND),
                  l % NIND);
}

static inline int
truncate_to(int fd, unsigned len)
{
    UFSCALL u;

    memset(&u, 0, sizeof u);
    u.func = UFSREQ_FTRUNCATE;
    u.token = TOKEN;
    *(unsigned *)u.data       = (unsigned)fd;
    *(unsigned *)(u.data + 4) = len;
    u.data_len = 8U;
    serve(&u);
    return u.rc == UFSD_RC_OK;
}

/* Leaves `room` free blocks on the volume. */
static int
fill_up(unsigned room)
{
    int      fd = srv_open("/w/z");
    unsigned i  = 0;

    if (fd < 0) return 0;
    g_disk.f2->minfree = 0U;
    while (free_blocks() > room) {
        /* the 13th block of /w/z takes two: stop short of it when one is
        ** all there is to take */
        if (i == 12U && free_blocks() == room + 1U) break;
        if (!write_at(fd, i * BSZ, BSZ, ID_Z)) return 0;
        i++;
    }
    if (free_blocks() > room) {
        int fd2 = srv_open("/w/z2");

        if (fd2 < 0 || !write_at(fd2, 0U, BSZ, ID_Z)) return 0;
        srv_close(fd2);
    }
    srv_close(fd);
    return free_blocks() == room && ufsd_fs_sync(&g_disk) == UFSD_RC_OK;
}

/* Every free block goes to a second file.  Returns its length. */
static unsigned
take_all(UFS *ufs)
{
    g_disk.f2->minfree = 0U;
    return put_file(ufs, "/w/b", NREC * BSZ, ID_B);
}

/* ---- the runs ------------------------------------------------------------ */

typedef struct tally {
    unsigned failed;        /* runs whose request reported an error          */
    unsigned on_way;        /* runs with a bad disk during or after it       */
    unsigned at_end;        /* runs with a bad disk after the second file    */
    unsigned second_bad;    /* the second file or a neighbor is not intact   */
    unsigned first_bad;     /* /w/a lost what it held                        */
    unsigned not_taken;     /* free blocks that no file took                 */
    unsigned writes;        /* block writes of the request without a failure */
    unsigned lost_clean;    /* blocks lost and the disk says clean           */
} TALLY;

typedef struct mode {
    const char *name;
    unsigned    bc_max;
    int         cold;       /* the request finds nothing in storage          */
} MODE;

static const MODE g_mode[] = {
    { "8 buffers",             8U, 0 },
    { "8 buffers, cold",       8U, 1 },
    { "1 buffer, cold",        1U, 1 },
};

/* Ten blocks come through the block buffer, whatever it held is pushed out. */
static int
read_big(void)
{
    UFS     *ufs = ufsnew();
    UFSFILE *fp = ufs_fopen(ufs, "/w/big", "r");
    unsigned char buf[CHUNK];
    unsigned got = 0;
    unsigned n;

    if (fp) {
        while ((n = ufs_fread(buf, 1, sizeof buf, fp)) != 0U) got += n;
        ufs_fclose(&fp);
    }
    ufsfree(&ufs);
    return got == BIGLEN;
}

/* The block of /w/v, on the image. */
static int
neighbor_is_bad(unsigned victim)
{
    unsigned char want[BSZ];

    pattern(want, 0U, BSZ, ID_V);
    return memcmp(rec_at(victim), want, BSZ) != 0;
}


/* ---- around the request -------------------------------------------------- */

/* The failure of the run is armed for what follows. */
static void
arm(void)
{
    g_seen       = 0U;
    g_hit        = 0U;
    g_bad_on_way = 0U;
    g_stuck      = 0U;
    g_rfail = on_read;
    g_wfail = on_write;
    g_armed = 1;
}

/* A look at the disk the request leaves.  When the server goes on, it serves
** reads next: what they push out of the block buffer must not be a bad disk
** either. */
static void
disarm(int ends)
{
    int done;

    look_at_disk();
    if (!ends) {
        /* with a record stuck in the buffer, a read can fail */
        done = read_big();
        CHECK(done || g_stuck != 0U, "the server reads on");
        look_at_disk();
    }
    g_rfail = NULL;
    g_wfail = NULL;
}

/* The server ends and the volume is mounted again, or it goes on. */
static int
after_request(int ends, int done)
{
    if (g_kind == F_SPACE) g_hit = !done;
    if (ends) {
        server_ends();
        if (!mount_vol()) {
            CHECK(0, "the volume is mounted again");
            return 0;
        }
    }
    if (!g_hit) CHECK(done, "without a failure the request works");
    return 1;
}

/* The second file takes what is free, the server stops, and the image is
** checked.  Returns the length of /w/b, *errors what the check found. */
static unsigned
take_and_check(TALLY *t, int done, unsigned *errors)
{
    UFS     *ufs = ufsnew();
    unsigned len = take_all(ufs);

    ufsfree(&ufs);
    server_stops();
    g_chk_quiet = 1;
    *errors = check_image("at the end");
    g_chk_quiet = 0;
    if (!done) t->failed++;
    if (g_bad_on_way != 0U) t->on_way++;
    if (g_chk_shared != 0U) t->at_end++;
    return len;
}

/* The volume is mounted once more for the files: the second one and the
** neighbor are checked here, /w/a by the caller.  NULL: no mount. */
static UFS *
look_at_files(TALLY *t, unsigned len, unsigned victim)
{
    UFS *ufs;

    if (!mount_vol()) {
        CHECK(0, "the volume is mounted for the look at the files");
        return NULL;
    }
    ufs = ufsnew();
    if ((len != 0U && check_file_keep(ufs, "/w/b", len, len, ID_B) != 0U)
        || neighbor_is_bad(victim))
        t->second_bad++;
    return ufs;
}

/* The line of one set of runs, and what every such set must hold. */
static void
report_runs(const char *how, const unsigned *n, const TALLY *t)
{
    char msg[260];

    printf("  %s:", how);
    for (unsigned i = 0; i < F_KINDS; i++)
        printf(" %u %ss", n[i], g_kind_name[i]);
    printf("; %u failed; bad disk %u on the way, %u at the end\n",
           t->failed, t->on_way, t->at_end);

    snprintf(msg, sizeof msg, "%s: the disk never names a free block or a "
             "block of another file on the way", how);
    CHECK_EQ(t->on_way, 0U, msg);
    snprintf(msg, sizeof msg, "%s: nor at the end", how);
    CHECK_EQ(t->at_end, 0U, msg);
    snprintf(msg, sizeof msg, "%s: every free block the counts name is taken",
             how);
    CHECK_EQ(t->not_taken, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the second file and the neighbor are "
             "intact", how);
    CHECK_EQ(t->second_bad, 0U, msg);
    snprintf(msg, sizeof msg, "%s: the first file keeps what it had", how);
    CHECK_EQ(t->first_bad, 0U, msg);
}

#endif
