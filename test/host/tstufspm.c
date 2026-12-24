/* TSTUFSPM.C - permission checks, CHMOD, CHOWN and the permission bits of new
** objects (plan-2.0 step C.5, #289)
**
** Host-only.  The first half drives src/ufsd#prm.c, the one function that
** decides, over every combination of mode bits, requested access and class of
** the caller.  The second half is a client working through libufs against the
** real request code (src/ufsd#fil.c, #sym.c, #nam.c, #dir.c, the format 2
** modules over a RAM volume, formatted as UFSFMT does it): the session's
** identity is set to one of five users and every rule of C.5 is run once where
** it lets the request through and once where it refuses it (EACCES, EPERM).
**
** The users (uid/gid/other groups):
**   root    0/0          alice 1000/100          bob 1001/100 + 200
**   carol   1002/300     nobody 65534/65534
**
** The tree root makes:
**   /pub          0755 alice:100     /pub/readme 0644   /pub/secret 0600
**   /pub/grp      0660 alice:200     /priv 0700 alice:100 with /priv/file 0644
**   /xonly 0711   /ronly 0744        /shared 0775 alice:100    /stk 01777 root
**
** The counters are file statics: this is a test, not an AC(1) module.
*/

#include <mbtcheck.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "libufs.h"
#include "ufsd.h"
#include "ufsdf2.h"
#include "ufsfmt.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define OK    UFSD_RC_OK
#define EACC  UFSD_RC_EACCES
#define EPRM  UFSD_RC_PERM

#define TOKEN     1U
#define BSZ       4096U
#define NBLK      512U

#include "ufsrig.h"

static unsigned char *g_img;
#include "ufsf2chk.h"

static UFSD_DISK g_disk;
static UFSD_DISK g_mnt;     /* the same volume again, mounted at /priv/m */

int
ufsd_blk_read(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NBLK) return UFSD_RC_IO;
    memcpy(buf, g_img + (size_t)sector * BSZ, BSZ);
    return UFSD_RC_OK;
}

int
ufsd_blk_write(UFSD_DISK *disk, unsigned sector, void *buf)
{
    (void)disk;
    if (sector >= NBLK) return UFSD_RC_IO;
    memcpy(g_img + (size_t)sector * BSZ, buf, BSZ);
    return UFSD_RC_OK;
}

void wtof(const char *text, ...) { (void)text; }

/* ============================================================
** The decision itself
** ============================================================ */

static void
mk_sess(UFSD_SESSION *s, unsigned uid, unsigned gid, unsigned g1)
{
    memset(s, 0, sizeof *s);
    s->uid = uid;
    s->gid = gid;
    if (g1 != 0U) {
        s->groups[0] = g1;
        s->ngroups   = 1;
    }
}

static void
mk_ino(UFSD_DINODE *d, unsigned type, unsigned perm, const char *owner,
       const char *group)
{
    memset(d, 0, sizeof *d);
    d->mode = (unsigned short)(type | perm);
    strncpy(d->owner, owner, sizeof d->owner - 1U);
    strncpy(d->group, group, sizeof d->group - 1U);
}

/* All 512 modes, every access asked for, the five kinds of caller: the
** answer is the bit of the class that applies, and nothing else. */
static void
test_truth_table(void)
{
    UFSD_SESSION own, grp, sup, oth, root;
    UFSD_DINODE  d;
    unsigned     perm, want, cls;
    unsigned     bits;
    int          want_rc;
    int          bad = 0;

    printf("-- the decision: every mode, every access\n");
    mk_sess(&own, 1000, 100, 0);
    mk_sess(&grp, 1001, 100, 0);        /* the primary group of the file   */
    mk_sess(&sup, 1002, 300, 200);      /* a supplementary group           */
    mk_sess(&oth, 1003, 300, 0);
    mk_sess(&root, 0, 0, 0);

    for (perm = 0; perm < 01000U; perm++) {
        for (want = 1; want < 8U; want++) {
            for (cls = 0; cls < 4U; cls++) {
                const UFSD_SESSION *s = cls == 0 ? &own : cls == 1 ? &grp
                                      : cls == 2 ? &sup : &oth;
                /* the file belongs to 1000:100, except one the supplementary
                ** group owns: 1000:200 */
                mk_ino(&d, UFSD_IFREG, perm, "1000", cls == 2 ? "200" : "100");
                bits = cls == 0 ? (perm >> 6) & 7U
                     : cls == 3 ? perm & 7U : (perm >> 3) & 7U;
                want_rc = (bits & want) == want ? OK : EACC;
                if (ufsd_prm_check(s, &d, want) != want_rc) bad++;
            }
            /* root: everything but execute of a file nobody may execute */
            mk_ino(&d, UFSD_IFREG, perm, "1000", "100");
            want_rc = ((want & UFSD_PRM_X) && (perm & 0111U) == 0U) ? EACC : OK;
            if (ufsd_prm_check(&root, &d, want) != want_rc) bad++;
            mk_ino(&d, UFSD_IFDIR, perm, "1000", "100");
            if (ufsd_prm_check(&root, &d, want) != OK) bad++;
        }
    }
    CHECK_EQ(bad, 0, "the answer is the bit of the class that applies, 5 callers x 512 modes x 7 accesses");
}

static void
test_decision_edges(void)
{
    UFSD_SESSION s;
    UFSD_DINODE  d, dir, ent;
    unsigned     id;

    printf("-- the decision: owner, group and fail-closed edges\n");

    /* The owner class decides alone: 0070 does not help the owner. */
    mk_sess(&s, 1000, 100, 0);
    mk_ino(&d, UFSD_IFREG, 0070U, "1000", "100");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "the owner is not given the group's bits");
    mk_ino(&d, UFSD_IFREG, 0407U, "1000", "100");
    mk_sess(&s, 1001, 100, 0);
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "a group member is not given the other bits");

    /* An owner or group that is not a number matches nobody. */
    mk_sess(&s, 0xFFFFFFFFU, 0xFFFFFFFFU, 0);
    mk_ino(&d, UFSD_IFREG, 0700U, "", "");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "no owner text: not the owner, even for uid -1");
    mk_ino(&d, UFSD_IFREG, 0070U, "x", "y");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "no group text: not in the group, even for gid -1");
    mk_sess(&s, 1000, 100, 0);
    mk_ino(&d, UFSD_IFREG, 0700U, "1000x", "100");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "an owner with a letter in it is no number");
    mk_ino(&d, UFSD_IFREG, 0700U, "123456789", "100");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "nine digits do not fit an owner");

    /* Fail closed on what is missing. */
    CHECK_EQ(ufsd_prm_check(NULL, &d, UFSD_PRM_R), EACC, "no session");
    CHECK_EQ(ufsd_prm_check(&s, NULL, UFSD_PRM_R), EACC, "no inode");
    CHECK_EQ(ufsd_prm_dirmod(NULL, &d, NULL), EACC, "dirmod: no session");
    CHECK_EQ(ufsd_prm_owner(NULL, &d), EPRM, "owner: no session");
    CHECK_EQ(ufsd_prm_owner(&s, NULL), EPRM, "owner: no inode");
    CHECK_EQ(ufsd_prm_new(NULL, &d, &ent, UFSD_IFREG, 0644U), EACC, "new: no session");

    /* The supplementary groups beyond the count are not looked at. */
    mk_sess(&s, 1002, 300, 200);
    s.groups[1] = 100;
    mk_ino(&d, UFSD_IFREG, 0070U, "1000", "100");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "a group past ngroups is not one");
    s.ngroups = 2;
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), OK, "the second supplementary group");
    s.ngroups = 200;                      /* a damaged count stays inside the array */
    mk_ino(&d, UFSD_IFREG, 0070U, "1000", "777");
    CHECK_EQ(ufsd_prm_check(&s, &d, UFSD_PRM_R), EACC, "a count above 16 does not read past the array");

    /* Create, remove, rename: write and search on the directory, and the
    ** sticky bit. */
    mk_sess(&s, 1001, 100, 0);
    mk_ino(&dir, UFSD_IFDIR, 01777U, "0", "0");
    mk_ino(&ent, UFSD_IFREG, 0666U, "1000", "100");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, NULL), OK, "sticky: creating needs no ownership");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, &ent), EPRM, "sticky: removing another's entry is EPERM");
    mk_sess(&s, 1000, 100, 0);
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, &ent), OK, "sticky: the owner of the entry");
    mk_sess(&s, 1001, 100, 0);
    mk_ino(&dir, UFSD_IFDIR, 01777U, "1001", "0");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, &ent), OK, "sticky: the owner of the directory");
    mk_sess(&s, 0, 0, 0);
    mk_ino(&dir, UFSD_IFDIR, 01777U, "5", "0");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, &ent), OK, "sticky: uid 0");
    mk_sess(&s, 1001, 100, 0);
    mk_ino(&dir, UFSD_IFDIR, 0777U, "5", "0");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, &ent), OK, "no sticky bit: write and search are enough");
    mk_ino(&dir, UFSD_IFDIR, 0755U, "5", "0");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, NULL), EACC, "no write on the directory");
    mk_ino(&dir, UFSD_IFDIR, 0766U, "5", "0");
    CHECK_EQ(ufsd_prm_dirmod(&s, &dir, NULL), EACC, "write without search");

    /* Ids and their text. */
    CHECK(ufsd_prm_id("0", &id) && id == 0U, "id: 0");
    CHECK(ufsd_prm_id("99999999", &id) && id == 99999999U, "id: eight digits");
    CHECK(!ufsd_prm_id("100000000", &id), "id: nine digits");
    CHECK(!ufsd_prm_id("", &id) && !ufsd_prm_id("1a", &id) && !ufsd_prm_id("-1", &id)
          && !ufsd_prm_id(" 1", &id), "id: no digits, a letter, a sign, a blank");
    {
        char t[9];

        CHECK(ufsd_prm_text(t, 65534U) && strcmp(t, "65534") == 0, "text: 65534");
        CHECK(ufsd_prm_text(t, 0U) && strcmp(t, "0") == 0, "text: 0");
        CHECK(ufsd_prm_text(t, 99999999U) && strcmp(t, "99999999") == 0, "text: eight digits");
        CHECK(!ufsd_prm_text(t, 100000000U) && t[0] == '\0', "text: nine digits is empty");
    }

    /* A uid that does not fit the inode creates nothing. */
    mk_sess(&s, 100000000U, 100, 0);
    mk_ino(&dir, UFSD_IFDIR, 0777U, "0", "0");
    CHECK_EQ(ufsd_prm_new(&s, &dir, &d, UFSD_IFREG, 0644U), EACC,
             "a uid of nine digits cannot own a new file");

    /* setgid at creation follows the CHMOD rule: it stays only for a member
    ** of the group the new object takes from the directory. */
    mk_ino(&dir, UFSD_IFDIR, 0777U, "0", "100");
    mk_sess(&s, 1000, 200, 0);
    CHECK_EQ(ufsd_prm_new(&s, &dir, &d, UFSD_IFREG, 02755U), UFSD_RC_OK,
             "new setgid: a non-member creates");
    CHECK_EQ(d.mode, UFSD_IFREG | 0755U, "new setgid: and the bit is gone");
    mk_sess(&s, 1000, 100, 0);
    CHECK_EQ(ufsd_prm_new(&s, &dir, &d, UFSD_IFREG, 02755U), UFSD_RC_OK,
             "new setgid: a member creates");
    CHECK_EQ(d.mode, UFSD_IFREG | 02755U, "new setgid: and the bit stays");
    mk_sess(&s, 0, 200, 0);
    CHECK_EQ(ufsd_prm_new(&s, &dir, &d, UFSD_IFREG, 02755U), UFSD_RC_OK,
             "new setgid: uid 0 creates");
    CHECK_EQ(d.mode, UFSD_IFREG | 02755U, "new setgid: and the bit stays for uid 0");
}

static void
test_chmod_chown_rules(void)
{
    UFSD_SESSION s;
    UFSD_DINODE  d;

    printf("-- CHMOD and CHOWN: the decision\n");

    mk_ino(&d, UFSD_IFREG, 0644U, "1000", "100");
    mk_sess(&s, 1001, 100, 0);
    CHECK_EQ(ufsd_prm_chmod(&s, &d, 0777U), EPRM, "chmod: not the owner");
    CHECK_EQ(d.mode, UFSD_IFREG | 0644U, "chmod: a refusal changes nothing");
    mk_sess(&s, 1000, 100, 0);
    CHECK_EQ(ufsd_prm_chmod(&s, &d, 0600U), OK, "chmod: the owner");
    CHECK_EQ(d.mode, UFSD_IFREG | 0600U, "chmod: the file type stays");
    CHECK_EQ(ufsd_prm_chmod(&s, &d, 07777U), OK, "chmod: all twelve bits");
    CHECK_EQ(d.mode, UFSD_IFREG | 07777U, "chmod: setuid, setgid and sticky are stored");
    CHECK_EQ(ufsd_prm_chmod(&s, &d, 0170000U | 0644U), OK, "chmod: bits above 07777 are not taken");
    CHECK_EQ(d.mode, UFSD_IFREG | 0644U, "chmod: only the permission bits");

    mk_ino(&d, UFSD_IFREG, 0644U, "1000", "200");
    CHECK_EQ(ufsd_prm_chmod(&s, &d, 02755U), OK, "chmod: setgid, owner outside the group");
    CHECK_EQ(d.mode, UFSD_IFREG | 0755U, "chmod: the owner outside the file's group loses setgid");
    mk_sess(&s, 0, 0, 0);
    CHECK_EQ(ufsd_prm_chmod(&s, &d, 06755U), OK, "chmod: uid 0 on another's file");
    CHECK_EQ(d.mode, UFSD_IFREG | 06755U, "chmod: uid 0 keeps setuid and setgid");

    /* CHOWN */
    mk_ino(&d, UFSD_IFREG, 04755U, "1000", "100");
    mk_sess(&s, 1001, 100, 200);
    CHECK_EQ(ufsd_prm_chown(&s, &d, UFSD_PRM_NOID, 200U), EPRM, "chown: not the owner, not even a group");
    mk_sess(&s, 1000, 100, 200);
    CHECK_EQ(ufsd_prm_chown(&s, &d, 1001U, UFSD_PRM_NOID), EPRM, "chown: the owner may not give the file away");
    CHECK_EQ(ufsd_prm_chown(&s, &d, 1000U, 300U), EPRM, "chown: a group the owner is not in");
    CHECK(strcmp(d.owner, "1000") == 0 && strcmp(d.group, "100") == 0 && d.mode == (UFSD_IFREG | 04755U),
          "chown: a refusal changes nothing");
    CHECK_EQ(ufsd_prm_chown(&s, &d, 1000U, 200U), OK, "chown: the owner, to a group of its own");
    CHECK(strcmp(d.group, "200") == 0 && strcmp(d.owner, "1000") == 0, "chown: only the group changed");
    CHECK_EQ(d.mode, UFSD_IFREG | 0755U, "chown: setuid is gone with a change of group");
    mk_ino(&d, UFSD_IFREG, 02755U, "1000", "100");
    CHECK_EQ(ufsd_prm_chown(&s, &d, UFSD_PRM_NOID, 100U), OK, "chown: the same group is no change");
    CHECK_EQ(d.mode, UFSD_IFREG | 02755U, "chown: setgid stays when nothing changes");
    mk_ino(&d, UFSD_IFDIR, 02755U, "1000", "100");
    CHECK_EQ(ufsd_prm_chown(&s, &d, UFSD_PRM_NOID, 200U), OK, "chown: a directory");
    CHECK_EQ(d.mode, UFSD_IFDIR | 02755U, "chown: a directory keeps setgid");
    CHECK_EQ(ufsd_prm_chown(&s, &d, UFSD_PRM_NOID, UFSD_PRM_NOID), OK, "chown: leave both");

    mk_sess(&s, 0, 0, 0);
    mk_ino(&d, UFSD_IFREG, 06755U, "1000", "100");
    CHECK_EQ(ufsd_prm_chown(&s, &d, 7U, 8U), OK, "chown: uid 0 changes both");
    CHECK(strcmp(d.owner, "7") == 0 && strcmp(d.group, "8") == 0, "chown: the numbers are the text");
    CHECK_EQ(d.mode, UFSD_IFREG | 0755U, "chown: setuid and setgid go with a new owner, also for uid 0");
    CHECK_EQ(ufsd_prm_chown(&s, &d, 100000000U, UFSD_PRM_NOID), UFSD_RC_INVALID, "chown: nine digits");
    CHECK_EQ(ufsd_prm_chown(&s, &d, UFSD_PRM_NOID, 100000000U), UFSD_RC_INVALID, "chown: nine digits, group");
    CHECK(strcmp(d.owner, "7") == 0, "chown: INVALID changes nothing");
}

/* ============================================================
** The requests, as a client sees them: the scenarios of test/common/prmbat.h
** over one RAM volume of format 2
** ============================================================ */

#include "../common/prmbat.h"

/* The session of the rig becomes that user: the server reads the identity from it. */
static void
pmb_who(UFS *ufs, unsigned uid, unsigned gid, unsigned g1, unsigned g2)
{
    (void)ufs;
    g_sess.uid       = uid;
    g_sess.gid       = gid;
    g_sess.ngroups   = 0;
    memset(g_sess.groups, 0, sizeof g_sess.groups);
    if (g1 != 0U) g_sess.groups[g_sess.ngroups++] = g1;
    if (g2 != 0U) g_sess.groups[g_sess.ngroups++] = g2;
}

/* The twelve bits of the mode, as the server's own code reads the inode (no
** permission asked): libufs shows nine. */
static unsigned
pmb_mode12(UFS *ufs, const char *path)
{
    UFSD_RESOLVED r;
    UFSD_DINODE   d;

    (void)ufs;
    if (ufsd_resolve(&g_stc, &g_ufs, NULL, path, UFSD_RES_NOFOLLOW, &r) != OK
        || r.ino == 0U || ufsd_fs_ino_read(r.disk, r.ino, &d) != OK)
        return PMB_NO12;
    return (unsigned)(d.mode & 07777U);
}


static UFS *
start(void)
{
    UFS *ufs;

    free(g_img);
    g_img = (unsigned char *)calloc(NBLK, BSZ);
    CHECK_EQ(rig_format2(g_img, NBLK, BSZ, 8192U), 0, "the test volume is formatted");

    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize    = BSZ;
    g_disk.flags      = UFSD_DISK_OPEN | UFSD_DISK_ROOT;
    g_disk.format     = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    CHECK_EQ(ufsd_fs_mount(&g_disk), OK, "the test volume is mounted");

    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks   = 1;
    g_stc.disks[0] = &g_disk;
    g_stc.bc_max   = 8U;
    g_stc.cg_max   = 4U;
    CHECK_EQ(ufsd_fs_attach(&g_stc, &g_disk), OK, "allocator storage");
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;

    rig_session();
    pmb_base[0] = '\0';
    ufs = ufsnew();
    CHECK(ufs != NULL, "a session");
    if (ufs != NULL) ROOT();
    return ufs;
}

static void
finish(UFS **ufs)
{
    ufsfree(ufs);
    CHECK(ufsd_fs_close(&g_disk) == OK, "the mount is written at close");
    CHECK_EQ(check_image("root"), 0U, "the image agrees with its bitmaps, inodes and counters");
    (void)ufsd_bc_detach(&g_stc, &g_disk);
    (void)ufsd_cg_detach(&g_stc, &g_disk);
    ufsd_f2_umount(&g_disk);
}

#define SCENARIO(fn)                                         \
    do {                                                     \
        UFS *ufs_ = start();                                 \
                                                             \
        if (ufs_ != NULL) { fn(ufs_); finish(&ufs_); }       \
    } while (0)

/* A path through a mount path is walked from the root of what is mounted, so
** the directories of the mount path are never looked up.  They still need
** search (the same volume stands in for a second filesystem; read only). */
static void
test_mount_path(UFS *ufs)
{
    UFSD_RESOLVED r;

    printf("-- the directories of a mount path need search\n");
    ROOT();
    CHECK_EQ(ufs_symlink(ufs, "/priv/m/pub/readme", "/lnk-mnt"), OK, "fixture: link through the mount path");
    g_mnt = g_disk;
    strcpy(g_mnt.mountpath, "/priv/m");
    g_stc.disks[1]         = &g_mnt;
    g_stc.ndisks           = 2;
    g_stc.mountpt[1].pdisk = UFSD_MNT_NOPARENT;

    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, NULL, "/priv/m/pub/readme", 0U, &r), OK,
             "the server resolves through the mount path");
    CHECK(r.ino != 0U && r.didx == 1, "it is on the mounted filesystem");
    CAROL();
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/priv/pub/readme", 0U, &r), EACC,
             "carol: /priv has no search for her");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/priv/m/pub/readme", 0U, &r), EACC,
             "carol: the same through the mount path");
    CHECK(r.ino == 0U, "a refusal names no inode");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/lnk-mnt", 0U, &r), EACC,
             "carol: an absolute link into the mount path");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/priv/m", 0U, &r), EACC,
             "carol: the mount point itself is reached through /priv");
    ALICE();
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/priv/m/pub/readme", 0U, &r), OK,
             "alice owns /priv: through the mount path");
    CHECK(r.ino != 0U && r.didx == 1, "alice: on the mounted filesystem");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/lnk-mnt", 0U, &r), OK,
             "alice: through the link");

    printf("-- a mount path below directories everybody may search\n");
    strcpy(g_mnt.mountpath, "/pub/m");
    CAROL();
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/pub/m/pub/readme", 0U, &r), OK,
             "carol: /pub is searchable");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/pub/m/priv/file", 0U, &r), EACC,
             "carol: a closed directory on the mounted filesystem is still closed");
    strcpy(g_mnt.mountpath, "/nodir/deep/m");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/nodir/deep/m/pub/readme", 0U, &r), OK,
             "carol: a mount path whose directories do not exist");

    g_stc.ndisks   = 1;
    g_stc.disks[1] = NULL;
}

/* What only the host can do: the mount, the server's own lookup. */
static void
test_host_only(void)
{
    UFS          *ufs = start();
    UFSD_RESOLVED r;

    if (ufs == NULL) return;
    pmb_fresh(ufs);

    printf("-- CHMOD on the root directory\n");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, "/", 0755), OK, "chmod: the root directory");
    CHECK(pmb_mode_is(ufs, "/", 0755U), "chmod: the root directory has what was set");

    printf("-- CHMOD and CHOWN on a read-only mount\n");
    g_disk.mount_mode = UFSD_MOUNT_RO;
    CHECK_EQ(ufs_chmod(ufs, "/pub/readme", 0600), UFSD_RC_ROFS, "chmod: read-only mount");
    CHECK_EQ(ufs_chown(ufs, "/pub/readme", 1, 1), UFSD_RC_ROFS, "chown: read-only mount");
    CHECK_EQ(open_rc(ufs, "/pub/new", "w"), UFSD_RC_ROFS, "create: read-only mount, also for uid 0");
    g_disk.mount_mode = UFSD_MOUNT_RW;

    printf("-- the OWNER() limit of a mount stays on top\n");
    strcpy(g_disk.mount_owner, "ALICE");
    strcpy(g_sess.owner, "BOB");
    CHECK_EQ(ufs_chmod(ufs, "/pub/readme", 0600), UFSD_RC_EACCES, "chmod: not the user the mount is limited to");
    CHECK_EQ(open_rc(ufs, "/pub/limit", "w"), UFSD_RC_EACCES, "create: not that user, not even uid 0");
    strcpy(g_sess.owner, "ALICE");
    CHECK_EQ(ufs_chmod(ufs, "/pub/readme", 0600), OK, "chmod: that user");
    g_disk.mount_owner[0] = '\0';
    g_sess.owner[0]       = '\0';

    test_mount_path(ufs);

    printf("-- the server's own lookups ask nothing\n");
    CAROL();
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, NULL, "/priv/file", 0U, &r), OK,
             "resolve for the server: no session, no check");
    CHECK(r.ino != 0U, "resolve for the server: it finds the file");
    CHECK_EQ(ufsd_resolve(&g_stc, &g_ufs, &g_sess, "/priv/file", 0U, &r), EACC,
             "resolve for carol: refused");
    CHECK(r.ino == 0U, "resolve: a refusal names no inode");

    finish(&ufs);
}

int
main(void)
{
    printf("TSTUFSPM: permission checks\n");
    test_truth_table();
    test_decision_edges();
    test_chmod_chown_rules();
    SCENARIO(pmb_open_and_search);
    SCENARIO(pmb_directory_changes);
    SCENARIO(pmb_utime);
    SCENARIO(pmb_chmod_chown);
    SCENARIO(pmb_new_objects);
    SCENARIO(pmb_every_request);
    test_host_only();
    return mbt_test_summary("TSTUFSPM");
}
