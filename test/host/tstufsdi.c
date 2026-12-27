/* TSTUFSDI - indirect blocks, block-range truncation, directories past their
** direct blocks (#211)
**
** Host-only.  The fixture is ufsvol.h, the one of TSTUFSBA: libufs writes
** through the real file, directory, block map and format 2 allocator layers
** over a RAM volume; only libufs_transport() and the block device are
** stand-ins.  After the mutating steps the checker of ufsf2chk.h compares the
** inodes with the bitmaps, the counters and the summaries.
**
** What is under test, with 4096-byte blocks (1,024 pointers in an indirect
** block: 12 direct blocks, then 1,024 through the single indirect block, then
** 1,024 x 1,024 through the double indirect block):
**
**   - a file across the direct/single and single/double boundaries reads back
**     as written, the inode holds the blocks that size needs (data and
**     indirect), no fragment is claimed twice, and what the mount wrote is
**     still there when the volume is mounted again and more files are written;
**   - remove gives every block back, indirect ones included;
**   - a directory grows past its 12 direct blocks into the single indirect
**     block; lookup, listing, remove, reuse of freed slots, rmdir;
**   - a volume that fills up while the indirect chain is built leaves no block
**     taken by the call that fails;
**   - a shorter file (ufsd_f2_trunc) gives back exactly the blocks from the
**     new end on, and the indirect blocks that become empty;
**   - an indirect block that cannot be read is an error, not a hole;
**   - a 100 MB file is written, read back, compared and removed, and a file
**     that takes the whole volume gets exactly the space that was free.
**
** What was format 1 only is gone: the free block scan, REBUILD and the free
** cache, the 512-byte block size and the 16-direct-block layout.  A directory
** reaches its double indirect block only with some 16,000 entries of 255
** characters (a lookup reads the directory from its start: a test that
** creates them takes minutes), so only the single indirect block is run.
*/

#include "ufsvol.h"

#define NPTR   (BSZ / 4U)               /* pointers in an indirect block   */
#define NDIR   UFSD_F2_NDADDR           /* direct blocks                   */
#define SINGLE (NDIR + NPTR)            /* blocks up to the single range   */
#define BLK(n) ((unsigned long long)(n) * BSZ)

/* ============================================================
** Files by content: block i of file `id` is fill(.., id, i)
** ============================================================ */

/* The file read back: the pattern of file `id` in all of nbytes. */
static unsigned
check_file(UFS *ufs, const char *path, unsigned nbytes, int id)
{
    return check_file_keep(ufs, path, nbytes, nbytes, id);
}

/* ============================================================
** A file across the direct, single and double boundaries
** ============================================================ */

static void
test_boundary(void)
{
    static const unsigned nb[] = { 11, 12, 13, 1036, 1037, 2060, 2061 };
    UFS         *ufs = start_work(8192U);
    UFSD_DINODE  d;
    unsigned     i;
    char         path[32], msg[160];

    CHECK(ufs != NULL, "boundary: session and /w");
    if (!ufs) return;

    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks written", nb[i]);
        CHECK_EQ(put_file(ufs, path, (unsigned)BLK(nb[i]), (int)i),
                 (unsigned)BLK(nb[i]), msg);
    }
    audit_image("boundary");

    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks read back as written",
                 nb[i]);
        CHECK_EQ(check_file(ufs, path, (unsigned)BLK(nb[i]), (int)i), 0, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, inode readable", nb[i]);
        CHECK_EQ(inode_of(ufs, path, &d), 0, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, the inode holds data "
                 "and indirect blocks", nb[i]);
        CHECK_EQ(inode_units(&d), units_for(BLK(nb[i])), msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, single indirect "
                 "pointer iff past the direct blocks", nb[i]);
        CHECK_EQ(d.addr[NDIR] != 0, nb[i] > NDIR, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, double indirect "
                 "pointer iff past the single range", nb[i]);
        CHECK_EQ(d.addr[NDIR + 1U] != 0, nb[i] > SINGLE, msg);
        snprintf(msg, sizeof msg, "boundary: %u blocks, no triple indirect "
                 "pointer", nb[i]);
        CHECK_EQ(d.addr[NDIR + 2U], 0, msg);
    }

    /* What the mount wrote is read from the disk again: a file written
    ** after the next mount may not take a block of the old ones (the free
    ** format 1 scan had to count the double indirect chain for this). */
    ufsfree(&ufs);
    unmount_vol();
    CHECK(mount_vol(), "boundary: mounted again");
    ufs = ufsnew();
    CHECK(ufs != NULL, "boundary: session again");
    if (!ufs) return;
    audit_image("boundary after the mount");
    CHECK_EQ(put_file(ufs, "/w/after", (unsigned)BLK(300), 77), (unsigned)BLK(300),
             "boundary: a file after the mount");
    audit_image("boundary, file after the mount");
    for (i = 0; i < sizeof nb / sizeof nb[0]; i++) {
        snprintf(path, sizeof path, "/w/b%u", nb[i]);
        snprintf(msg, sizeof msg, "boundary: %u blocks still intact", nb[i]);
        CHECK_EQ(check_file(ufs, path, (unsigned)BLK(nb[i]), (int)i), 0, msg);
    }
    CHECK_EQ(check_file(ufs, "/w/after", (unsigned)BLK(300), 77), 0,
             "boundary: the file after the mount reads back");
    ufsfree(&ufs);
}

/* Remove gives back every block: data, single and double indirect. */
static void
test_remove_gives_back(void)
{
    enum { NB = 2100 };
    UFS         *ufs = start_work(6000U);
    UFSD_DINODE  d;
    unsigned     before, held;

    CHECK(ufs != NULL, "remove: session and /w");
    if (!ufs) return;

    before = free_frags();
    CHECK_EQ(put_file(ufs, "/w/big", (unsigned)BLK(NB), 5), (unsigned)BLK(NB),
             "remove: 2100 blocks written");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "remove: inode readable");
    held = inode_units(&d);
    /* 2100 data blocks; 12 direct + 1024 single + 1064 double = 2 single
    ** blocks under the double; plus the single and the double block. */
    CHECK_EQ(held, (NB + 1U + 1U + 2U) * (BSZ / 512U),
             "remove: data + indirect blocks held");
    CHECK_EQ(held, units_for(BLK(NB)), "remove: as many as the size needs");
    CHECK_EQ(before - free_frags(), held / 2U,
             "remove: the free count dropped by what the inode holds");
    audit_image("remove, written");

    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "remove: removed");
    CHECK_EQ(free_frags(), before, "remove: every fragment is given back");
    audit_image("remove");
    ufsfree(&ufs);
}

/* ============================================================
** Directories past their 12 direct blocks
** ============================================================ */

/* A name of 64 characters: its entry is 76 bytes, 53 entries a block, so
** 12 blocks hold some 640 entries.  Every entry is an inode: the volume has
** one for each 8,192 bytes. */
static void
ename(char *out, size_t n, const char *pre, unsigned i)
{
    snprintf(out, n, "/d/%s%04uxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx",
             pre, i);
    out[3U + 64U] = '\0';
}

static unsigned
create_entries(UFS *ufs, const char *pre, unsigned from, unsigned to)
{
    char     path[96];
    UFSFILE *fp;
    unsigned i, bad = 0;

    for (i = from; i < to; i++) {
        ename(path, sizeof path, pre, i);
        fp = ufs_fopen(ufs, path, "w");
        if (!fp) { bad++; continue; }
        ufs_fclose(&fp);
    }
    return bad;
}

static unsigned
missing_entries(UFS *ufs, const char *pre, unsigned from, unsigned to,
                unsigned step)
{
    char     path[96];
    UFSDLIST st;
    unsigned i, bad = 0;

    for (i = from; i < to; i += step) {
        ename(path, sizeof path, pre, i);
        if (ufs_stat(ufs, path, &st) != UFSD_RC_OK) bad++;
    }
    return bad;
}

static unsigned
list_entries(UFS *ufs, const char *path)
{
    UFSDDESC *dd = ufs_diropen(ufs, path, NULL);
    unsigned  n = 0;

    if (!dd) return 0xFFFFFFFFU;
    while (ufs_dirread(dd) != NULL) n++;
    ufs_dirclose(&dd);
    return n;
}

static void
test_directory_growth(void)
{
    UFS         *ufs = start_work(6000U);
    UFSD_DINODE  d;
    unsigned     before_mkdir, i, fsize;
    char         path[96];
    UFSDLIST     st;

    CHECK(ufs != NULL, "directory: session and /w");
    if (!ufs) return;
    before_mkdir = free_frags();
    CHECK_EQ(ufs_mkdir(ufs, "/d"), UFSD_RC_OK, "directory: mkdir /d");

    /* 300 entries stay in the 12 direct blocks. */
    CHECK_EQ(create_entries(ufs, "e", 0, 300), 0,
             "directory: 300 entries created");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK_EQ(d.addr[NDIR], 0, "directory: no single indirect block yet");
    CHECK_EQ(missing_entries(ufs, "e", 0, 300, 1), 0,
             "directory: all 300 entries found by lookup");
    CHECK_EQ(list_entries(ufs, "/d"), 302U,
             "directory: a listing shows all 300 entries and . and ..");

    /* Past 12 blocks: the single indirect block. */
    CHECK_EQ(create_entries(ufs, "e", 300, 1500), 0,
             "directory: 1500 entries created (past the direct blocks)");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK(d.addr[NDIR] != 0, "directory: the single indirect block is in use");
    CHECK_EQ(missing_entries(ufs, "e", 0, 1500, 1), 0,
             "directory: all 1500 entries found by lookup");
    CHECK_EQ(list_entries(ufs, "/d"), 1502U,
             "directory: a listing shows all 1500 entries and . and ..");
    ename(path, sizeof path, "e", 9999);
    CHECK_EQ(ufs_stat(ufs, path, &st) != UFSD_RC_OK, 1,
             "directory: a name that is not there is not found");
    audit_image("directory");

    /* Remove every second entry; the freed slots are reused, the
    ** directory does not grow. */
    fsize = d.filesize;
    for (i = 0; i < 1500; i += 2) {
        ename(path, sizeof path, "e", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 1500U, "directory: every second entry removed");
    CHECK_EQ(missing_entries(ufs, "e", 1, 1500, 2), 0,
             "directory: the other half is still found");
    ename(path, sizeof path, "e", 0);
    CHECK_EQ(ufs_stat(ufs, path, &st) != UFSD_RC_OK, 1,
             "directory: a removed entry is gone");
    CHECK_EQ(create_entries(ufs, "n", 0, 750), 0,
             "directory: 750 entries into the freed slots");
    CHECK_EQ(inode_of(ufs, "/d", &d), 0, "directory: inode readable");
    CHECK_EQ(d.filesize, fsize, "directory: the freed slots were reused");
    CHECK_EQ(list_entries(ufs, "/d"), 1502U,
             "directory: 750 + 750 entries and . and ..");
    audit_image("directory, slots reused");

    /* rmdir refuses while there are entries, then works. */
    CHECK_EQ(ufs_rmdir(ufs, "/d") != UFSD_RC_OK, 1,
             "directory: rmdir of a directory with entries is refused");
    for (i = 1; i < 1500; i += 2) {
        ename(path, sizeof path, "e", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 1501U, "directory: the rest of the old entries removed");
    for (i = 0; i < 750; i++) {
        ename(path, sizeof path, "n", i);
        if (ufs_remove(ufs, path) != UFSD_RC_OK) break;
    }
    CHECK_EQ(i, 750U, "directory: the new entries removed");
    CHECK_EQ(list_entries(ufs, "/d"), 2U, "directory: only . and .. left");
    CHECK_EQ(ufs_rmdir(ufs, "/d"), UFSD_RC_OK, "directory: rmdir");
    CHECK_EQ(free_frags(), before_mkdir,
             "directory: every block of the directory is given back");
    audit_image("directory after rmdir");
    ufsfree(&ufs);
}

/* ============================================================
** The volume fills up while the chain is built
** ============================================================ */

/* Appends one fragment (1,024 bytes) at a time to files of 12 blocks at most
** (the name `z`, `z1`, ... each exists before) until usable_frags() is `left`
** or less; each append takes exactly one fragment.  Whole blocks go first. */
static void
leave_usable(int left)
{
    unsigned char *data = (unsigned char *)calloc(1, BSZ);
    unsigned       w, nfile = 0;
    char           path[32];
    int            fd, i;

    while (usable_frags() > left + 4 * 12 && nfile < 4000U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        if (fd < 0) break;
        for (i = 0; i < 12 && usable_frags() > left + 4 * 12; i++)
            if (srv_write(fd, data, BSZ, &w) != UFSD_RC_OK) break;
        srv_close(fd);
    }
    while (usable_frags() > left && nfile < 4000U) {
        snprintf(path, sizeof path, "/w/f%u", nfile++);
        fd = srv_open(path);
        if (fd < 0) break;
        for (i = 0; i < 48 && usable_frags() > left; i++)
            if (srv_write(fd, data, 1024U, &w) != UFSD_RC_OK) break;
        srv_close(fd);
    }
    free(data);
}

/* A file of `boundary` blocks, then one more block, with `left` fragments
** above the reserve when the last block is asked for.  The block at the
** boundary needs `need` blocks (the indirect blocks and the data block).  An
** allocation is granted while the space above the reserve is more than 0, so
** the call succeeds when left > 4 * (need - 1) and otherwise takes nothing:
** what the call had taken before it ran out is given back. */
static void
chain_full(unsigned boundary, unsigned need, int left, unsigned nrec)
{
    UFS           *ufs = start_work(nrec);
    unsigned char *data = (unsigned char *)calloc(1, BSZ);
    unsigned       w = 99, before, units0, i, extra = 0;
    UFSD_DINODE    d;
    int            fd, rc, ok = left > 4 * (int)(need - 1U);
    char           label[120];

    snprintf(label, sizeof label, "chain full (boundary %u, %d fragments above "
             "the reserve, %u blocks needed)", boundary, left, need);
    CHECK(ufs != NULL, "chain full: session and /w");
    if (!ufs) {
        free(data);
        return;
    }

    /* Every name exists before the volume is filled: a name that has to be
    ** added later might need a directory block of its own. */
    srv_close(srv_open("/w/t"));
    srv_close(srv_open("/w/z"));
    leave_usable(left + (int)(units_for(BLK(boundary)) / 2U));

    fd = srv_open("/w/t");
    rc = UFSD_RC_OK;
    for (i = 0; i < boundary && rc == UFSD_RC_OK; i++)
        rc = srv_write(fd, data, BSZ, &w);
    CHECK_EQ(rc, UFSD_RC_OK, label);
    CHECK_EQ(usable_frags(), left, "chain full: space above the reserve as planned");
    audit_image("chain full, prepared");
    inode_of(ufs, "/w/t", &d);
    units0 = inode_units(&d);
    before = free_frags();

    rc = srv_write(fd, data, BSZ, &w);
    srv_close(fd);
    inode_of(ufs, "/w/t", &d);

    if (ok) {
        CHECK_EQ(rc, UFSD_RC_OK, "chain full: the block is written");
        CHECK_EQ(w, BSZ, "chain full: all 4096 bytes");
        CHECK_EQ(before - free_frags(), need * 4U, "chain full: blocks taken");
        CHECK_EQ(inode_units(&d), units0 + need * 8U, "chain full: the inode holds them");
    } else {
        CHECK_EQ(rc, UFSD_RC_NOSPACE, "chain full: the block is refused");
        CHECK_EQ(w, 0, "chain full: nothing written");
        CHECK_EQ(free_frags(), before, "chain full: the failing call took no block");
        CHECK_EQ(inode_units(&d), units0, "chain full: and the inode holds none");
        CHECK_EQ(d.filesize, (unsigned)BLK(boundary), "chain full: the size did not change");
        /* Nothing leaked: the space that was free can all be had. */
        fd = srv_open("/w/z");
        while (srv_write(fd, data, 1024U, &w) == UFSD_RC_OK && extra < 100U)
            extra++;
        srv_close(fd);
        CHECK_EQ(extra, (unsigned)left, "chain full: every free fragment can still be had");
    }
    audit_image("chain full");
    free(data);
    ufsfree(&ufs);
}

static void
test_chain_full(void)
{
    static const int left1[] = { 1, 4, 5, 8 };      /* need 2: ok above 4     */
    static const int left2[] = { 1, 8, 9, 12 };     /* need 3: ok above 8     */
    unsigned         i;

    for (i = 0; i < sizeof left1 / sizeof left1[0]; i++)
        chain_full(NDIR, 2U, left1[i], 1500U);           /* single + data      */
    for (i = 0; i < sizeof left2 / sizeof left2[0]; i++)
        chain_full(SINGLE, 3U, left2[i], 2800U);         /* double + single + data */
    for (i = 0; i < sizeof left1 / sizeof left1[0]; i++)
        chain_full(SINGLE + NPTR, 2U, left1[i], 3600U);  /* second single + data   */
}

/* ============================================================
** A shorter file
** ============================================================ */

static void
truncate_to(unsigned k)
{
    enum { NB = 2100 };
    UFS         *ufs = start_work(6000U);
    UFSDLIST     st;
    UFSD_DINODE  d;
    unsigned     before, expect, kept = k < NB ? k : NB;
    char         msg[160];

    snprintf(msg, sizeof msg, "cut at %u: session and /w", k);
    CHECK(ufs != NULL, msg);
    if (!ufs) return;

    before = free_frags();
    CHECK_EQ(put_file(ufs, "/w/t", (unsigned)BLK(NB), 9), (unsigned)BLK(NB),
             "cut at: written");
    CHECK_EQ(ufs_stat(ufs, "/w/t", &st), UFSD_RC_OK, "cut at: stat");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "cut at: inode read");

    CHECK_EQ(ufsd_f2_trunc(&g_disk, st.inode_number, &d, (unsigned)BLK(kept)),
             UFSD_RC_OK, "cut at: ran");
    CHECK_EQ(ufsd_fs_ino_write(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "cut at: inode written");

    expect = units_for(BLK(kept));
    snprintf(msg, sizeof msg, "cut at %u: the inode holds %u units", k, expect);
    CHECK_EQ(inode_units(&d), expect, msg);
    snprintf(msg, sizeof msg, "cut at %u: the others went to the free count", k);
    CHECK_EQ(before - free_frags(), expect / 2U, msg);
    snprintf(msg, sizeof msg, "cut at %u: single indirect block iff past 12", k);
    CHECK_EQ(d.addr[NDIR] != 0, k > NDIR && NB > NDIR, msg);
    snprintf(msg, sizeof msg, "cut at %u: double indirect block iff past the single range", k);
    CHECK_EQ(d.addr[NDIR + 1U] != 0, k > SINGLE, msg);
    snprintf(msg, sizeof msg, "cut at %u: what is left reads back", k);
    CHECK_EQ(check_file(ufs, "/w/t", (unsigned)BLK(kept), 9), 0, msg);
    audit_image("cut at");

    /* Again to the same length: nothing more to do. */
    CHECK_EQ(ufsd_f2_trunc(&g_disk, st.inode_number, &d, (unsigned)BLK(kept)),
             UFSD_RC_OK, "cut at: again");
    CHECK_EQ(inode_units(&d), expect, "cut at: again changes nothing");
    CHECK_EQ(before - free_frags(), expect / 2U, "cut at: again frees nothing");

    CHECK_EQ(ufs_remove(ufs, "/w/t"), UFSD_RC_OK, "cut at: removed");
    CHECK_EQ(free_frags(), before, "cut at: the rest goes with it");
    audit_image("cut at, removed");
    ufsfree(&ufs);
}

static void
test_free_from(void)
{
    static const unsigned at[] = { 5000, 2100, 2099, 2060, 2059, 1037, 1036,
                                   1035, 100, 13, 12, 11, 1, 0 };
    unsigned i;

    for (i = 0; i < sizeof at / sizeof at[0]; i++)
        truncate_to(at[i]);
}

/* An indirect block that cannot be read is an error, not a hole: the
** pointer to it is kept, so that what is behind it stays reachable.  What
** was freed before the read failed stays freed, and the inode (written by the
** caller) stops naming it: the checker finds the volume consistent. */
static void
test_indirect_unreadable(void)
{
    enum { NB = 2100 };
    UFSD_DINODE d;
    UFSDLIST    st;
    unsigned    phys = 7, sblk, dblk, bad, before;
    UFSD_BMWALK w;
    UFS        *ufs = start_work(6000U);

    CHECK(ufs != NULL, "unreadable: session");
    if (!ufs) return;
    CHECK_EQ(put_file(ufs, "/w/u", (unsigned)BLK(NB), 5), (unsigned)BLK(NB),
             "unreadable: written");
    CHECK_EQ(ufs_stat(ufs, "/w/u", &st), UFSD_RC_OK, "unreadable: stat");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "unreadable: inode read");
    sblk = d.addr[NDIR];
    dblk = d.addr[NDIR + 1U];
    CHECK(sblk != 0 && dblk != 0, "unreadable: single and double indirect blocks exist");
    CHECK_EQ(ufsd_fs_sync(&g_disk), UFSD_RC_OK, "unreadable: sync");

    /* The single indirect block: the map is an error, not a hole; free_all
    ** releases nothing, for the pointers behind that block are not checked
    ** (#575). */
    g_fail_rrec = sblk / (BSZ / 1024U);
    ufsd_fs_bmap_init(&w, &g_disk, &d);
    CHECK_EQ(ufsd_fs_bmap_get(&w, 20U, &phys), UFSD_RC_IO,
             "unreadable: a block behind a bad single indirect block");
    CHECK_EQ(phys, 0, "unreadable: and gives no block");
    ufsd_fs_bmap_end(&w);
    before = free_frags();
    CHECK_EQ(ufsd_fs_bmap_free_all(&g_disk, &d), UFSD_RC_IO,
             "unreadable: free_all through a bad single indirect block");
    CHECK_EQ(d.addr[NDIR], sblk, "unreadable: the single pointer is kept");
    CHECK_EQ(d.addr[NDIR + 1U], dblk, "unreadable: the double pointer is kept");
    CHECK_EQ(free_frags(), before, "unreadable: nothing is released");
    g_fail_rrec = 0U;
    CHECK_EQ(ufsd_fs_ino_write(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "unreadable: inode written");
    audit_image("unreadable, single indirect block");
    ufsfree(&ufs);

    /* The same through a remove: the next file gets no block of the one that
    ** could not be released. */
    ufs = start_work(6000U);
    CHECK(ufs != NULL, "unreadable: session (remove)");
    if (!ufs) return;
    CHECK_EQ(put_file(ufs, "/w/u", (unsigned)BLK(NB), 5), (unsigned)BLK(NB),
             "unreadable: written (remove)");
    CHECK_EQ(ufs_stat(ufs, "/w/u", &st), UFSD_RC_OK, "unreadable: stat (remove)");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "unreadable: inode read (remove)");
    ufsfree(&ufs);
    unmount_vol();
    CHECK(mount_vol(), "unreadable: mounted for the remove");
    ufs = ufsnew();
    CHECK(ufs != NULL, "unreadable: session after the mount");
    if (!ufs) return;
    before = free_frags();
    g_fail_rrec = d.addr[NDIR] / (BSZ / 1024U);
    CHECK_EQ(ufs_remove(ufs, "/w/u"), UFSD_RC_IO,
             "unreadable: remove with a bad single indirect block");
    g_fail_rrec = 0U;
    CHECK_EQ(free_frags(), before, "unreadable: the remove releases nothing");
    CHECK_EQ(put_file(ufs, "/w/v", (unsigned)BLK(NB), 6), (unsigned)BLK(NB),
             "unreadable: another file is written");
    /* the inode is gone; its blocks stay taken until UFSFSCK (#481) */
    (void)audit_errors("unreadable, remove");
    CHECK_EQ(g_chk_shared, 0U,
             "unreadable: no block is free and named, or named twice");
    ufsfree(&ufs);

    /* The second single indirect block under the double one: the first one
    ** is freed before the read of the second fails. */
    ufs = start_work(6000U);
    CHECK(ufs != NULL, "unreadable: session (double)");
    if (!ufs) return;
    CHECK_EQ(put_file(ufs, "/w/u", (unsigned)BLK(NB), 5), (unsigned)BLK(NB),
             "unreadable: written (double)");
    CHECK_EQ(ufs_stat(ufs, "/w/u", &st), UFSD_RC_OK, "unreadable: stat (double)");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "unreadable: inode read (double)");
    dblk = d.addr[NDIR + 1U];
    CHECK_EQ(ufsd_fs_sync(&g_disk), UFSD_RC_OK, "unreadable: sync (double)");
    bad = f2_get32(rec_at(dblk) + 4U);
    CHECK(bad != 0, "unreadable: the double indirect block lists two singles");

    /* The blocks are in the buffer of the mount; a mount of the image reads
    ** them from the device. */
    ufsfree(&ufs);
    unmount_vol();
    CHECK(mount_vol(), "unreadable: mounted again");
    CHECK_EQ(ufsd_fs_ino_read(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "unreadable: inode read again");
    g_fail_rrec = bad / (BSZ / 1024U);
    ufsd_fs_bmap_init(&w, &g_disk, &d);
    CHECK_EQ(ufsd_fs_bmap_get(&w, SINGLE + NPTR + 5U, &phys), UFSD_RC_IO,
             "unreadable: resolve through a bad single under the double");
    CHECK_EQ(phys, 0, "unreadable: and gives no block");
    ufsd_fs_bmap_end(&w);
    ufsd_fs_bmap_init(&w, &g_disk, &d);
    CHECK_EQ(ufsd_fs_bmap_get(&w, SINGLE + 5U, &phys), UFSD_RC_OK,
             "unreadable: the first single under the double reads");
    CHECK(phys != 0, "unreadable: and gives its block");
    ufsd_fs_bmap_end(&w);
    before = free_frags();
    CHECK_EQ(ufsd_f2_trunc(&g_disk, st.inode_number, &d, (unsigned)BLK(150U)),
             UFSD_RC_IO,
             "unreadable: a cut with a bad single under the double");
    CHECK_EQ(d.addr[NDIR + 1U], dblk, "unreadable: the double pointer is kept");
    CHECK_EQ(free_frags(), before,
             "unreadable: every block is read before one is freed");
    g_fail_rrec = 0U;
    CHECK_EQ(ufsd_fs_ino_write(&g_disk, st.inode_number, &d), UFSD_RC_OK,
             "unreadable: inode written (double)");
    audit_image("unreadable, single indirect block under the double");
}

/* ============================================================
** 100 MB, 4 KB blocks
** ============================================================ */

static void
test_100mb(void)
{
    enum { MB100 = 100 * 1024 * 1024 };
    UFS         *ufs = start_work(28000U);
    UFSD_DINODE  d;
    unsigned     before, taken;
    unsigned     free0;

    CHECK(ufs != NULL, "100 MB: session and /w");
    if (!ufs) return;
    before = free_frags();

    CHECK_EQ(put_file(ufs, "/w/big", MB100, 11), (unsigned)MB100,
             "100 MB: written");
    CHECK_EQ(inode_of(ufs, "/w/big", &d), 0, "100 MB: inode readable");
    CHECK_EQ(d.filesize, (unsigned)MB100, "100 MB: size");
    /* 25600 data blocks; 12 direct, 1024 single, 24564 double = 24 single
    ** blocks under the double; plus the single and the double block. */
    CHECK_EQ(inode_units(&d), (25600U + 1U + 1U + 24U) * 8U,
             "100 MB: data and indirect blocks");
    CHECK_EQ(check_file(ufs, "/w/big", MB100, 11), 0, "100 MB: read back as written");
    audit_image("100 MB");

    CHECK_EQ(ufs_remove(ufs, "/w/big"), UFSD_RC_OK, "100 MB: removed");
    CHECK_EQ(free_frags(), before, "100 MB: every fragment given back");
    audit_image("100 MB, removed");

    /* A file that takes the whole volume gets exactly the space the
    ** allocator will give: nothing it holds is free, nothing is held twice. */
    free0 = free_frags();
    taken = put_file(ufs, "/w/fill", 120U * 1024U * 1024U, 12);
    CHECK_EQ(inode_of(ufs, "/w/fill", &d), 0, "100 MB: fill inode readable");
    printf("  100 MB: %u fragments free, the filler file got %u bytes\n", free0, taken);
    CHECK(usable_frags() <= 0, "100 MB: the volume is full");
    CHECK_EQ(free0 - free_frags(), inode_units(&d) / 2U,
             "100 MB: the filler file holds what the free count lost");
    CHECK_EQ(check_file(ufs, "/w/fill", taken, 12), 0, "100 MB: the filler file reads back");
    audit_image("100 MB, after the fill");
    ufsfree(&ufs);
}

/* filesize is 32 bits: a write that would pass it is refused, not wrapped. */
static void
test_filesize_limit(void)
{
    UFS           *ufs = start_work(1100U);
    unsigned char *data = (unsigned char *)calloc(1, BSZ);
    unsigned       w = 99, before;
    int            fd, rc;
    UFSD_DINODE    d;

    CHECK(ufs != NULL, "filesize limit: session and /w");
    if (!ufs) {
        free(data);
        return;
    }
    fd = srv_open("/w/huge");
    CHECK(fd >= 0, "filesize limit: opened");
    if (fd < 0) {
        free(data);
        ufsfree(&ufs);
        return;
    }
    g_gfiles[g_sess.fd_table[fd].gfile_idx].position = 0xFFFFFF00U;
    before = free_frags();
    rc = srv_write(fd, data, BSZ, &w);
    srv_close(fd);
    CHECK(rc != UFSD_RC_OK, "filesize limit: a write past 4 GB is refused");
    CHECK_EQ(w, 0, "filesize limit: nothing written");
    CHECK_EQ(free_frags(), before, "filesize limit: no block taken");
    CHECK_EQ(inode_of(ufs, "/w/huge", &d), 0, "filesize limit: inode readable");
    CHECK_EQ(d.filesize, 0, "filesize limit: the size did not change");
    audit_image("filesize limit");
    free(data);
    ufsfree(&ufs);
}

int
main(void)
{
    printf("TSTUFSDI: indirect blocks, directories (#211)\n");
    test_boundary();
    test_remove_gives_back();
    test_directory_growth();
    test_chain_full();
    test_filesize_limit();
    test_free_from();
    test_indirect_unreadable();
    test_100mb();
    return mbt_test_summary("TSTUFSDI");
}
