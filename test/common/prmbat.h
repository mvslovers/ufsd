/* PRMBAT.H - the permission scenarios of plan-2.0 C.5 (#289), shared by the host
** test (TSTUFSPM, over RAM volumes) and the MVS test (TSTUFSPR, against a running
** UFSD): the same rules, each once where the request is let through and once where
** it is refused (EACCES, EPERM), as five users.
**
** The users (uid/gid/other groups):
**   root    0/0          alice 1000/100          bob 1001/100 + 200
**   carol   1002/300     nobody 65534/65534
**
** The tree root makes, under pmb_base (empty on the host, a directory of a mount on
** MVS):
**   /pub          0755 alice:100     /pub/readme 0644   /pub/secret 0600
**   /pub/grp      0660 alice:200     /priv 0700 alice:100 with /priv/file 0644
**   /xonly 0711   /ronly 0744        /shared 0775 alice:100    /stk 01777 root
**
** The includer has mbtcheck.h, libufs.h and string.h before this file, defines the two
** functions declared below after it, and sets pmb_base.  The scenario functions need the session to start as uid 0.
** Everything is a file static of a test program, not of an AC(1) module.
*/

#ifndef PRMBAT_H
#define PRMBAT_H

#ifndef OK
#define OK    UFSD_RC_OK
#define EACC  UFSD_RC_EACCES
#define EPRM  UFSD_RC_PERM
#endif

#define PMB_NO12  0xFFFFFFFFU

/* the session becomes that user */
static void     pmb_who(UFS *ufs, unsigned uid, unsigned gid, unsigned g1,
                        unsigned g2);
/* the 12 bits of the mode of path (type not included), or PMB_NO12 when the
** includer cannot say: libufs shows nine */
static unsigned pmb_mode12(UFS *ufs, const char *path);

static char pmb_base[96];       /* "" or "/dir/name", no trailing slash */

/* base + rel, in one of four buffers (a call may name two paths) */
static const char *
P(const char *rel)
{
    static char buf[4][160];
    static unsigned n;
    char *b = buf[n++ & 3U];

    if (pmb_base[0] != '\0' && strcmp(rel, "/") == 0) {
        strcpy(b, pmb_base);
        return b;
    }
    strcpy(b, pmb_base);
    strcat(b, rel);
    return b;
}

static unsigned pmb_cur[4];     /* the user the session is now, for pmb_probe */

static void
pmb_set(UFS *ufs, unsigned uid, unsigned gid, unsigned g1, unsigned g2)
{
    pmb_cur[0] = uid;
    pmb_cur[1] = gid;
    pmb_cur[2] = g1;
    pmb_cur[3] = g2;
    pmb_who(ufs, uid, gid, g1, g2);
}

#define ROOT()   pmb_set(ufs, 0, 0, 0, 0)
#define ALICE()  pmb_set(ufs, 1000, 100, 0, 0)
#define BOB()    pmb_set(ufs, 1001, 100, 200, 0)
#define CAROL()  pmb_set(ufs, 1002, 300, 0, 0)
#define NOBODY() pmb_set(ufs, 65534, 65534, 0, 0)

/* open for mode, close at once; the code */
static int
open_rc(UFS *ufs, const char *path, const char *mode)
{
    UFSFILE *fp = ufs_fopen(ufs, path, mode);

    if (fp == NULL) return ufs_last_rc(ufs);
    ufs_fclose(&fp);
    return OK;
}

static int
list_rc(UFS *ufs, const char *path)
{
    UFSDDESC *d = ufs_diropen(ufs, path, NULL);

    if (d == NULL) return ufs_last_rc(ufs);
    ufs_dirclose(&d);
    return OK;
}

static int
stat_rc(UFS *ufs, const char *path)
{
    UFSDLIST st;

    return ufs_stat(ufs, path, &st);
}

/* The content of a file, or "<none>"; write text (at most 63 bytes) to a file. */
static const char *
get(UFS *ufs, const char *path)
{
    static char buf[64];
    UFSFILE    *fp = ufs_fopen(ufs, path, "r");
    UINT32      n;

    if (!fp) return "<none>";
    n = ufs_fread(buf, 1, sizeof buf - 1U, fp);
    buf[n] = '\0';
    ufs_fclose(&fp);
    return buf;
}

static int
put(UFS *ufs, const char *path, const char *text)
{
    char     copy[64];
    UINT32   n = (UINT32)strlen(text);
    UFSFILE *fp;
    int      ok;

    if (n >= sizeof copy) return 0;
    memcpy(copy, text, n + 1U);
    fp = ufs_fopen(ufs, path, "w");
    if (!fp) return 0;
    ok = ufs_fwrite(copy, 1, n, fp) == n;
    ufs_fclose(&fp);
    return ok;
}

/* The nine permission bits libufs shows ("-rw-r--r--"); the type character is
** not looked at. */
static unsigned
pmb_mode9(const UFSDLIST *st)
{
    unsigned m = 0U;
    int      k;

    for (k = 0; k < 9; k++)
        if (st->attr[1 + k] != '-') m |= 1U << (8 - k);
    return m;
}

/* What path is as root sees it, and back to the user that asked.  The stat
** needs search on the path, which the user under test may not have. */
static int
pmb_probe(UFS *ufs, const char *path, UFSDLIST *st)
{
    unsigned u[4];
    int      rc;

    memcpy(u, pmb_cur, sizeof u);
    pmb_who(ufs, 0, 0, 0, 0);
    rc = ufs_lstat(ufs, path, st);
    pmb_who(ufs, u[0], u[1], u[2], u[3]);
    return rc;
}

/* The mode of path is `want`: the nine bits always, the twelve when the
** includer can read them. */
static int
pmb_mode_is(UFS *ufs, const char *path, unsigned want)
{
    UFSDLIST st;
    unsigned m12;

    if (pmb_probe(ufs, path, &st) != OK) return 0;
    if (pmb_mode9(&st) != (want & 0777U)) return 0;
    m12 = pmb_mode12(ufs, path);
    return m12 == PMB_NO12 || m12 == want;
}

static int
pmb_owned_by(UFS *ufs, const char *path, const char *owner, const char *group)
{
    UFSDLIST st;

    return pmb_probe(ufs, path, &st) == OK && strcmp(st.owner, owner) == 0
           && strcmp(st.group, group) == 0;
}

static int
mkd(UFS *ufs, const char *path, unsigned mode, unsigned uid, unsigned gid)
{
    return ufs_mkdir(ufs, path) == OK && ufs_chown(ufs, path, uid, gid) == OK
           && ufs_chmod(ufs, path, mode) == OK;
}

static int
mkf(UFS *ufs, const char *path, const char *text, unsigned mode, unsigned uid,
    unsigned gid)
{
    return put(ufs, path, text) && ufs_chown(ufs, path, uid, gid) == OK
           && ufs_chmod(ufs, path, mode) == OK;
}

/* The tree of the header, made by root. */
static void
pmb_build(UFS *ufs)
{
    CHECK(mkd(ufs, P("/pub"), 0755, 1000, 100), "fixture: /pub");
    CHECK(mkf(ufs, P("/pub/readme"), "hello", 0644, 1000, 100), "fixture: /pub/readme");
    CHECK(mkf(ufs, P("/pub/secret"), "secret", 0600, 1000, 100), "fixture: /pub/secret");
    CHECK(mkf(ufs, P("/pub/grp"), "group", 0660, 1000, 200), "fixture: /pub/grp");
    CHECK(mkd(ufs, P("/priv"), 0700, 1000, 100), "fixture: /priv");
    CHECK(mkf(ufs, P("/priv/file"), "private", 0644, 1000, 100), "fixture: /priv/file");
    CHECK(mkd(ufs, P("/xonly"), 0711, 1000, 100), "fixture: /xonly");
    CHECK(mkf(ufs, P("/xonly/file"), "x", 0644, 1000, 100), "fixture: /xonly/file");
    CHECK(mkd(ufs, P("/ronly"), 0744, 1000, 100), "fixture: /ronly");
    CHECK(mkf(ufs, P("/ronly/file"), "r", 0644, 1000, 100), "fixture: /ronly/file");
    CHECK(mkd(ufs, P("/shared"), 0775, 1000, 100), "fixture: /shared");
    CHECK(mkd(ufs, P("/stk"), 01777, 0, 0), "fixture: /stk");
    CHECK(pmb_mode_is(ufs, P("/stk"), 01777U), "fixture: the sticky bit is stored");
}


/* Everything under `dir` goes, as root; the directory itself stays. */
static void
pmb_rmtree(UFS *ufs, const char *dir)
{
    UFSDDESC *d = ufs_diropen(ufs, dir, NULL);
    UFSDLIST *e;
    char      path[200];

    if (d == NULL) return;
    while ((e = ufs_dirread(d)) != NULL) {
        if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) continue;
        if (strlen(dir) + strlen(e->name) + 2U > sizeof path) continue;
        strcpy(path, dir);
        strcat(path, "/");
        strcat(path, e->name);
        if (e->attr[0] == 'd') {
            pmb_rmtree(ufs, path);              /* three levels deep at most */
            (void)ufs_rmdir(ufs, path);
        } else {
            (void)ufs_remove(ufs, path);
        }
    }
    ufs_dirclose(&d);
}

/* A new tree: what an earlier run left is removed (the host starts on a
** volume of its own), the tree of the header is made by root. */
static void
pmb_fresh(UFS *ufs)
{
    ROOT();
    CHECK_EQ(ufs_chgdir(ufs, "/"), OK, "fixture: the working directory is the root");
    if (pmb_base[0] != '\0') {
        pmb_rmtree(ufs, pmb_base);
        (void)ufs_rmdir(ufs, pmb_base);
        CHECK_EQ(ufs_mkdir(ufs, pmb_base), OK, "fixture: the directory of the tree");
    }
    pmb_build(ufs);
}

/* ------------------------------------------------------------
** read, write, search and list
** ------------------------------------------------------------ */
static void
pmb_open_and_search(UFS *ufs)
{
    pmb_fresh(ufs);

    printf("-- FOPEN: read and write\n");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/pub/secret"), "r"), OK, "owner reads rw-------");
    CHECK_EQ(open_rc(ufs, P("/pub/secret"), "w"), OK, "owner writes rw-------");
    BOB();
    CHECK_EQ(open_rc(ufs, P("/pub/secret"), "r"), EACC, "group member is refused ------ on a 0600 file");
    CHECK_EQ(open_rc(ufs, P("/pub/readme"), "r"), OK, "group member reads rw-r--r--");
    CHECK_EQ(open_rc(ufs, P("/pub/readme"), "w"), EACC, "group member may not write rw-r--r--");
    CAROL();
    CHECK_EQ(open_rc(ufs, P("/pub/readme"), "r"), OK, "other reads rw-r--r--");
    CHECK_EQ(open_rc(ufs, P("/pub/readme"), "w"), EACC, "other may not write rw-r--r--");
    CHECK(strcmp(get(ufs, P("/pub/readme")), "hello") == 0, "the refused write did not truncate the file");
    NOBODY();
    CHECK_EQ(open_rc(ufs, P("/pub/secret"), "r"), EACC, "nobody reads nothing of a 0600 file");
    CHECK_EQ(open_rc(ufs, P("/pub/readme"), "r"), OK, "nobody reads rw-r--r--");

    printf("-- FOPEN: supplementary groups\n");
    BOB();
    CHECK_EQ(open_rc(ufs, P("/pub/grp"), "r"), OK, "bob reads through the supplementary group 200");
    CHECK_EQ(open_rc(ufs, P("/pub/grp"), "w"), OK, "bob writes through it");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/pub/grp"), "w"), OK, "alice owns the file: rw- of the owner");
    CAROL();
    CHECK_EQ(open_rc(ufs, P("/pub/grp"), "r"), EACC, "carol, in none of its groups, is refused 0660");

    printf("-- search on every directory of a path\n");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/priv/file"), "r"), OK, "owner searches rwx------");
    CAROL();
    CHECK_EQ(open_rc(ufs, P("/priv/file"), "r"), EACC, "no x on /priv: its readable file is out of reach");
    CHECK_EQ(stat_rc(ufs, P("/priv/file")), EACC, "STAT refused through /priv");
    CHECK_EQ(stat_rc(ufs, P("/priv")), OK, "the directory itself is named, not searched");
    CHECK_EQ(ufs_chgdir(ufs, P("/priv")), EACC, "CHGDIR needs search on the directory");
    CHECK_EQ(open_rc(ufs, P("/xonly/file"), "r"), OK, "x without r: a known name is reached");
    CHECK_EQ(list_rc(ufs, P("/xonly")), EACC, "x without r: it cannot be listed");
    CHECK_EQ(list_rc(ufs, P("/ronly")), OK, "r without x: it can be listed");
    CHECK_EQ(open_rc(ufs, P("/ronly/file"), "r"), EACC, "r without x: its names cannot be looked up");
    CHECK_EQ(stat_rc(ufs, P("/ronly/file")), EACC, "r without x: STAT is refused too");
    CHECK_EQ(ufs_chgdir(ufs, P("/xonly")), OK, "CHGDIR into a directory with x only");
    CHECK_EQ(open_rc(ufs, "file", "r"), OK, "the working directory is searched for a relative path");
    CHECK_EQ(ufs_chgdir(ufs, P("/")), OK, "back to the root");
    ALICE();
    CHECK_EQ(ufs_chgdir(ufs, P("/priv")), OK, "the owner changes into /priv");
    CHECK_EQ(open_rc(ufs, "file", "r"), OK, "and reads from it");
    CAROL();
    CHECK_EQ(open_rc(ufs, "file", "r"), EACC, "a relative path: the working directory is searched, as the caller");
    ALICE();
    CHECK_EQ(ufs_chgdir(ufs, P("/")), OK, "alice back to the root");

    printf("-- a link is walked with the caller's rights\n");
    ROOT();
    CHECK_EQ(ufs_symlink(ufs, P("/priv/file"), P("/lnk-abs")), OK, "fixture: absolute link into /priv");
    CHECK_EQ(ufs_symlink(ufs, "priv/file", P("/lnk-rel")), OK, "fixture: relative link into /priv");
    CAROL();
    CHECK_EQ(open_rc(ufs, P("/lnk-abs"), "r"), EACC, "an absolute link into a closed directory");
    CHECK_EQ(open_rc(ufs, P("/lnk-rel"), "r"), EACC, "a relative link into a closed directory");
    CHECK_EQ(stat_rc(ufs, P("/lnk-abs")), EACC, "STAT follows it and is refused");
    {
        UFSDLIST st;

        CHECK_EQ(ufs_lstat(ufs, P("/lnk-abs"), &st), OK, "LSTAT names the link itself");
    }
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/lnk-abs"), "r"), OK, "the owner follows it");

}

/* ------------------------------------------------------------
** create, remove, rename, link: write and search on the directory
** ------------------------------------------------------------ */
static void
pmb_directory_changes(UFS *ufs)
{
    pmb_fresh(ufs);

    printf("-- creating a name\n");
    CAROL();
    CHECK_EQ(open_rc(ufs, P("/pub/new"), "w"), EACC, "create in a directory carol may not write");
    CHECK_EQ(ufs_mkdir(ufs, P("/pub/newdir")), EACC, "MKDIR in it");
    CHECK_EQ(ufs_symlink(ufs, "x", P("/pub/newlink")), EACC, "SYMLINK in it");
    CHECK_EQ(ufs_link(ufs, P("/pub/readme"), P("/pub/newhard")), EACC, "LINK into it");
    CHECK_EQ(stat_rc(ufs, P("/pub/new")), UFSD_RC_NOFILE, "nothing was created");
    BOB();
    CHECK_EQ(open_rc(ufs, P("/pub/new"), "w"), EACC, "group bits r-x: no create for a group member");
    CHECK_EQ(open_rc(ufs, P("/shared/b"), "w"), OK, "rwxrwxr-x: a group member creates");
    CAROL();
    CHECK_EQ(open_rc(ufs, P("/shared/c"), "w"), EACC, "rwxrwxr-x: carol is other, r-x");
    CHECK_EQ(open_rc(ufs, P("/xonly/c"), "w"), EACC, "x without w");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/pub/a"), "w"), OK, "the owner creates in rwxr-xr-x");
    CHECK_EQ(ufs_mkdir(ufs, P("/pub/adir")), OK, "MKDIR");
    CHECK_EQ(ufs_symlink(ufs, "a", P("/pub/alink")), OK, "SYMLINK");
    CHECK_EQ(ufs_link(ufs, P("/pub/a"), P("/pub/ahard")), OK, "LINK");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/shared"), 0575), OK, "fixture: /shared without w for its owner");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/shared/d"), "w"), EACC, "the owner's own bits decide: r-x is no create");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/shared"), 0675), OK, "fixture: /shared with w, no x for its owner");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/shared/d"), "w"), EACC, "w without x: no create");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/shared"), 0775), OK, "fixture: /shared back");

    printf("-- removing a name\n");
    CAROL();
    CHECK_EQ(ufs_remove(ufs, P("/pub/a")), EACC, "REMOVE in a directory carol may not write");
    CHECK_EQ(ufs_rmdir(ufs, P("/pub/adir")), EACC, "RMDIR in it");
    CHECK_EQ(stat_rc(ufs, P("/pub/a")), OK, "the file is still there");
    ALICE();
    CHECK_EQ(ufs_remove(ufs, P("/pub/a")), OK, "the owner removes it");
    CHECK_EQ(ufs_rmdir(ufs, P("/pub/adir")), OK, "and the directory");
    CHECK_EQ(ufs_remove(ufs, P("/pub/alink")), OK, "and the link");
    CHECK_EQ(ufs_remove(ufs, P("/pub/ahard")), OK, "and the hard link");

    printf("-- renaming\n");
    CHECK_EQ(open_rc(ufs, P("/pub/r1"), "w"), OK, "fixture: /pub/r1");
    CAROL();
    CHECK_EQ(ufs_rename(ufs, P("/pub/r1"), P("/pub/r2")), EACC, "RENAME in a directory carol may not write");
    CHECK_EQ(ufs_rename(ufs, P("/pub/readme"), P("/shared/stolen")), EACC, "RENAME out of /pub: no w there");
    ALICE();
    CHECK_EQ(ufs_rename(ufs, P("/pub/r1"), P("/pub/r2")), OK, "the owner renames within /pub");
    CHECK_EQ(ufs_rename(ufs, P("/pub/r2"), P("/priv/r2")), OK, "and into /priv, which she owns");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/priv"), 0500), OK, "fixture: /priv without w");
    ALICE();
    CHECK_EQ(ufs_rename(ufs, P("/pub/readme"), P("/priv/readme")), EACC, "RENAME into a directory with no w");
    CHECK_EQ(stat_rc(ufs, P("/pub/readme")), OK, "the name is still where it was");
    CHECK_EQ(ufs_remove(ufs, P("/priv/r2")), EACC, "REMOVE from a directory with no w");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/priv"), 0700), OK, "fixture: /priv back");

    printf("-- moving a directory needs write on it\n");
    ALICE();
    CHECK_EQ(ufs_mkdir(ufs, P("/pub/mv")), OK, "fixture: /pub/mv");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/pub/mv"), 0555), OK, "fixture: /pub/mv without w");
    ALICE();
    CHECK_EQ(ufs_rename(ufs, P("/pub/mv"), P("/shared/mv")), EACC,
             "a directory that changes parent has its .. rewritten: it needs w");
    CHECK_EQ(ufs_rename(ufs, P("/pub/mv"), P("/pub/mv2")), OK, "the same parent: its name only");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/pub/mv2"), 0755), OK, "fixture: /pub/mv2 with w");
    ALICE();
    CHECK_EQ(ufs_rename(ufs, P("/pub/mv2"), P("/shared/mv")), OK, "with w it moves");

    printf("-- the sticky bit\n");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/stk/alice"), "w"), OK, "anyone creates in /stk");
    BOB();
    CHECK_EQ(open_rc(ufs, P("/stk/bob"), "w"), OK, "bob too");
    CHECK_EQ(ufs_remove(ufs, P("/stk/alice")), EPRM, "bob may not remove alice's file");
    CHECK_EQ(ufs_rename(ufs, P("/stk/alice"), P("/stk/bobs")), EPRM, "nor rename it");
    CHECK_EQ(ufs_rename(ufs, P("/stk/bob"), P("/stk/alice")), EPRM, "nor replace it");
    CHECK_EQ(stat_rc(ufs, P("/stk/alice")), OK, "it is still there");
    CHECK_EQ(ufs_mkdir(ufs, P("/stk/bdir")), OK, "fixture: bob's directory");
    CHECK_EQ(ufs_remove(ufs, P("/stk/bob")), OK, "bob removes his own file");
    ALICE();
    CHECK_EQ(ufs_rmdir(ufs, P("/stk/bdir")), EPRM, "alice may not remove bob's directory");
    CHECK_EQ(ufs_remove(ufs, P("/stk/alice")), OK, "alice removes her own");
    BOB();
    CHECK_EQ(ufs_rmdir(ufs, P("/stk/bdir")), OK, "bob removes his directory");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/stk/a2"), "w"), OK, "fixture: /stk/a2");
    ROOT();
    CHECK_EQ(ufs_remove(ufs, P("/stk/a2")), OK, "uid 0 removes anything in a sticky directory");
    CAROL();
    CHECK_EQ(ufs_mkdir(ufs, P("/stk/cdir")), OK, "carol makes a directory");
    CHECK_EQ(ufs_chmod(ufs, P("/stk/cdir"), 01777), OK, "and makes it sticky");
    BOB();
    CHECK_EQ(open_rc(ufs, P("/stk/cdir/b"), "w"), OK, "bob creates in it");
    CAROL();
    CHECK_EQ(ufs_remove(ufs, P("/stk/cdir/b")), OK, "the owner of the sticky directory removes bob's file");

}

/* ------------------------------------------------------------
** UTIME
** ------------------------------------------------------------ */
static void
pmb_utime(UFS *ufs)
{
    mtime64_t t;

    pmb_fresh(ufs);
    memset(&t, 0, sizeof t);

    printf("-- UTIME\n");
    CAROL();
    CHECK_EQ(ufs_utime(ufs, P("/pub/readme"), NULL, NULL), EACC, "the current time: no w, refused");
    CHECK_EQ(ufs_utime(ufs, P("/pub/readme"), &t, &t), EPRM, "given times: not the owner");
    BOB();
    CHECK_EQ(ufs_utime(ufs, P("/pub/grp"), NULL, NULL), OK, "the current time: w by group");
    CHECK_EQ(ufs_utime(ufs, P("/pub/grp"), &t, &t), EPRM, "given times: w is not enough");
    ALICE();
    CHECK_EQ(ufs_utime(ufs, P("/pub/readme"), &t, &t), OK, "given times: the owner");
    CHECK_EQ(ufs_utime(ufs, P("/pub/readme"), NULL, NULL), OK, "the owner, the current time");
    ROOT();
    CHECK_EQ(ufs_utime(ufs, P("/pub/readme"), &t, NULL), OK, "uid 0");
    CAROL();
    CHECK_EQ(ufs_utime(ufs, P("/priv/file"), NULL, NULL), EACC, "through /priv: search first");

}

/* ------------------------------------------------------------
** CHMOD and CHOWN
** ------------------------------------------------------------ */
static void
pmb_chmod_chown(UFS *ufs)
{
    pmb_fresh(ufs);

    printf("-- CHMOD\n");
    CAROL();
    CHECK_EQ(ufs_chmod(ufs, P("/pub/readme"), 0777), EPRM, "chmod: not the owner");
    CHECK(pmb_mode_is(ufs, P("/pub/readme"), 0644U), "chmod: a refusal changes nothing");
    BOB();
    CHECK_EQ(ufs_chmod(ufs, P("/pub/grp"), 0777), EPRM, "chmod: write by group is not ownership");
    ALICE();
    CHECK_EQ(ufs_chmod(ufs, P("/pub/readme"), 0600), OK, "chmod: the owner");
    CHECK(pmb_mode_is(ufs, P("/pub/readme"), 0600U), "chmod: stored");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/readme"), 04755), OK, "chmod: setuid");
    CHECK(pmb_mode_is(ufs, P("/pub/readme"), 04755U), "chmod: setuid is stored and returned");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/readme"), 01644), OK, "chmod: sticky on a file");
    CHECK(pmb_mode_is(ufs, P("/pub/readme"), 01644U), "chmod: sticky is stored");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/readme"), 010000), UFSD_RC_INVALID, "chmod: more than the twelve bits");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/nothing"), 0644), UFSD_RC_NOFILE, "chmod: no such file");
    CHECK_EQ(ufs_chmod(ufs, "", 0644), UFSD_RC_INVALID, "chmod: empty path");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/grp"), 02777), OK, "chmod: setgid, group 200 is not alice's");
    CHECK(pmb_mode_is(ufs, P("/pub/grp"), 0777U), "chmod: setgid is dropped for an owner outside the group");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/readme"), 02644), OK, "chmod: setgid, group 100 is alice's");
    CHECK(pmb_mode_is(ufs, P("/pub/readme"), 02644U), "chmod: setgid kept for a member");
    CAROL();
    CHECK_EQ(ufs_chmod(ufs, P("/priv/file"), 0600), EACC, "chmod: through /priv, search first");
    ROOT();
    CHECK_EQ(ufs_chmod(ufs, P("/pub/grp"), 06770), OK, "chmod: uid 0 on another's file");
    CHECK(pmb_mode_is(ufs, P("/pub/grp"), 06770U), "chmod: uid 0 keeps setuid and setgid");
    ROOT();
    CHECK_EQ(ufs_symlink(ufs, P("/pub/readme"), P("/rl")), OK, "fixture: link");
    CHECK_EQ(ufs_chmod(ufs, P("/rl"), 0640), OK, "chmod: a link is followed");
    CHECK(pmb_mode_is(ufs, P("/pub/readme"), 0640U), "chmod: the file it leads to changed");

    printf("-- CHOWN\n");
    ALICE();
    CHECK_EQ(ufs_chown(ufs, P("/pub/secret"), 1001, UFS_NOID), EPRM, "chown: the owner may not give the file away");
    CHECK_EQ(ufs_chown(ufs, P("/pub/secret"), UFS_NOID, 300), EPRM, "chown: to a group the owner is not in");
    CHECK_EQ(ufs_chown(ufs, P("/pub/secret"), 1000, 100), OK, "chown: the same ids");
    CHECK(pmb_owned_by(ufs, P("/pub/secret"), "1000", "100"), "chown: a refusal changes nothing");
    CAROL();
    CHECK_EQ(ufs_chown(ufs, P("/pub/readme"), 1002, UFS_NOID), EPRM, "chown: not the owner takes it for herself");
    CHECK_EQ(ufs_chown(ufs, P("/pub/readme"), UFS_NOID, 300), EPRM, "chown: not the owner, her own group");
    BOB();
    CHECK_EQ(ufs_chown(ufs, P("/pub/grp"), UFS_NOID, 100), EPRM, "chown: write access gives no right");
    ROOT();
    CHECK_EQ(open_rc(ufs, P("/pub/bobs"), "w"), OK, "fixture: /pub/bobs");
    CHECK_EQ(ufs_chown(ufs, P("/pub/bobs"), 1001, 100), OK, "fixture: it is bob's");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/bobs"), 06755), OK, "fixture: setuid and setgid");
    BOB();
    CHECK_EQ(ufs_chown(ufs, P("/pub/bobs"), UFS_NOID, 200), OK, "chown: the owner, to a group she is in (supplementary)");
    CHECK(pmb_owned_by(ufs, P("/pub/bobs"), "1001", "200"), "chown: owner kept, group changed");
    CHECK(pmb_mode_is(ufs, P("/pub/bobs"), 0755U), "chown: setuid and setgid are gone with the change");
    ROOT();
    CHECK_EQ(ufs_chown(ufs, P("/pub/bobs"), 7, 8), OK, "chown: uid 0 changes both");
    CHECK(pmb_owned_by(ufs, P("/pub/bobs"), "7", "8"), "chown: both set");
    CHECK_EQ(ufs_chown(ufs, P("/pub/bobs"), UFS_NOID, UFS_NOID), OK, "chown: nothing to change");
    CHECK_EQ(ufs_chown(ufs, P("/pub/bobs"), 100000000U, UFS_NOID), UFSD_RC_INVALID, "chown: nine digits");
    CHECK_EQ(ufs_chown(ufs, P("/pub/nothing"), 1, 1), UFSD_RC_NOFILE, "chown: no such file");
    CHECK(pmb_owned_by(ufs, P("/pub/bobs"), "7", "8"), "chown: INVALID changes nothing");
    NOBODY();
    CHECK_EQ(ufs_chown(ufs, P("/pub/bobs"), 65534, UFS_NOID), EPRM, "chown: nobody gets nothing");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/bobs"), 0777), EPRM, "chmod: nobody owns nothing");

}

/* ------------------------------------------------------------
** What a new file or directory gets
** ------------------------------------------------------------ */
static void
pmb_new_objects(UFS *ufs)
{
    pmb_fresh(ufs);

    printf("-- owner, group and mode of what is created\n");
    BOB();
    CHECK_EQ(open_rc(ufs, P("/shared/f"), "w"), OK, "new: a file");
    CHECK(pmb_owned_by(ufs, P("/shared/f"), "1001", "100"), "new: the uid of the session, the gid of the directory");
    CHECK(pmb_mode_is(ufs, P("/shared/f"), 0644U), "new: rw-r--r-- as before 2.0.0");
    CHECK_EQ(ufs_mkdir(ufs, P("/shared/d")), OK, "new: a directory");
    CHECK(pmb_owned_by(ufs, P("/shared/d"), "1001", "100"), "new: the same for a directory");
    CHECK(pmb_mode_is(ufs, P("/shared/d"), 0755U), "new: rwxr-xr-x as before 2.0.0");
    CHECK_EQ(ufs_symlink(ufs, "f", P("/shared/l")), OK, "new: a link");
    CHECK(pmb_owned_by(ufs, P("/shared/l"), "1001", "100"), "new: a link too");
    CHECK(pmb_mode_is(ufs, P("/shared/l"), 0777U), "new: rwxrwxrwx");
    ROOT();
    CHECK_EQ(ufs_chown(ufs, P("/shared"), UFS_NOID, 200), OK, "fixture: /shared in group 200");
    BOB();
    CHECK_EQ(ufs_chmod(ufs, P("/shared"), 0775), EPRM, "fixture: bob does not own /shared");
    CHECK_EQ(open_rc(ufs, P("/shared/g"), "w"), OK, "new: group 200 is bob's supplementary group");
    CHECK(pmb_owned_by(ufs, P("/shared/g"), "1001", "200"), "new: the group of the directory, not the primary group of bob");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/shared/h"), "w"), OK, "new: alice, the owner of /shared");
    CHECK(pmb_owned_by(ufs, P("/shared/h"), "1000", "200"), "new: the directory's group again");

    printf("-- the permission bits the program asks for (ufs_set_create_perm)\n");
    ALICE();
    CHECK_EQ(ufs_get_create_perm(ufs), 0755U, "perm: the value of a handle is 0755 at the start");
    CHECK_EQ(ufs_set_create_perm(ufs, 0700), 0755U, "perm: the setter returns the old value");
    CHECK_EQ(open_rc(ufs, P("/pub/p1"), "w"), OK, "perm: a file");
    CHECK(pmb_mode_is(ufs, P("/pub/p1"), 0700U), "perm: the file has what was asked");
    CHECK_EQ(ufs_mkdir(ufs, P("/pub/p2")), OK, "perm: a directory");
    CHECK(pmb_mode_is(ufs, P("/pub/p2"), 0700U), "perm: the directory too");
    (void)ufs_set_create_perm(ufs, 04750);
    CHECK_EQ(open_rc(ufs, P("/pub/p3"), "w"), OK, "perm: setuid asked for");
    CHECK(pmb_mode_is(ufs, P("/pub/p3"), 04750U), "perm: stored as asked");
    (void)ufs_set_create_perm(ufs, 0);
    CHECK_EQ(open_rc(ufs, P("/pub/p4"), "w"), OK, "perm: nothing at all");
    CHECK(pmb_mode_is(ufs, P("/pub/p4"), 0U), "perm: a file may be asked to have no permission");
    CHECK_EQ(open_rc(ufs, P("/pub/p4"), "r"), EACC, "perm: with no bit at all not even its owner reads it");
    CHECK_EQ(ufs_chmod(ufs, P("/pub/p4"), 0600), OK, "perm: but she may chmod it");
    CHECK_EQ(open_rc(ufs, P("/pub/p1"), "r"), OK, "perm: reopening an existing file does not use it");
    CHECK(pmb_mode_is(ufs, P("/pub/p1"), 0700U), "perm: and does not change its mode");

}

/* ------------------------------------------------------------
** Every request that takes a path, through a directory that is closed
** ------------------------------------------------------------ */
static void
pmb_every_request(UFS *ufs)
{
    UFSDLIST  st;
    char      buf[64];
    mtime64_t t;
    UFSSTATFS fs;

    pmb_fresh(ufs);
    memset(&t, 0, sizeof t);

    printf("-- each request that names a path is refused behind a directory without x\n");
    ROOT();
    CHECK_EQ(ufs_symlink(ufs, "x", P("/priv/lnk")), OK, "fixture: a link in /priv");
    CAROL();
    CHECK(ufs_fopen(ufs, P("/priv/file"), "r") == NULL && ufs_last_rc(ufs) == EACC, "FOPEN read");
    CHECK(ufs_fopen(ufs, P("/priv/file"), "w") == NULL && ufs_last_rc(ufs) == EACC, "FOPEN write");
    CHECK(ufs_fopen(ufs, P("/priv/new"), "w") == NULL && ufs_last_rc(ufs) == EACC, "FOPEN create");
    CHECK(ufs_diropen(ufs, P("/priv/sub"), NULL) == NULL && ufs_last_rc(ufs) == EACC, "DIROPEN");
    CHECK_EQ(ufs_chgdir(ufs, P("/priv/sub")), EACC, "CHGDIR");
    CHECK_EQ(ufs_stat(ufs, P("/priv/file"), &st), EACC, "STAT");
    CHECK_EQ(ufs_lstat(ufs, P("/priv/lnk"), &st), EACC, "LSTAT");
    CHECK_EQ(ufs_readlink(ufs, P("/priv/lnk"), buf, sizeof buf), EACC, "READLINK");
    CHECK_EQ(ufs_mkdir(ufs, P("/priv/d")), EACC, "MKDIR");
    CHECK_EQ(ufs_rmdir(ufs, P("/priv/d")), EACC, "RMDIR");
    CHECK_EQ(ufs_remove(ufs, P("/priv/file")), EACC, "REMOVE");
    CHECK_EQ(ufs_symlink(ufs, "x", P("/priv/l2")), EACC, "SYMLINK");
    CHECK_EQ(ufs_rename(ufs, P("/priv/file"), P("/shared/f")), EACC, "RENAME, the old name behind it");
    CHECK_EQ(ufs_rename(ufs, P("/pub/readme"), P("/priv/f")), EACC, "RENAME, the new name behind it");
    CHECK_EQ(ufs_link(ufs, P("/priv/file"), P("/shared/f")), EACC, "LINK, the old name behind it");
    CHECK_EQ(ufs_link(ufs, P("/pub/readme"), P("/priv/f")), EACC, "LINK, the new name behind it");
    CHECK_EQ(ufs_utime(ufs, P("/priv/file"), NULL, NULL), EACC, "UTIME");
    CHECK_EQ(ufs_statfs(ufs, P("/priv/file"), &fs), EACC, "STATFS");
    CHECK_EQ(ufs_chmod(ufs, P("/priv/file"), 0600), EACC, "CHMOD");
    CHECK_EQ(ufs_chown(ufs, P("/priv/file"), 1, 1), EACC, "CHOWN");
    ROOT();
    CHECK_EQ(ufs_statfs(ufs, P("/priv/file"), &fs), OK, "STATFS: uid 0 searches everything");
    CHECK_EQ(open_rc(ufs, P("/priv/file"), "r"), OK, "FOPEN: uid 0 searches everything");
    CHECK_EQ(ufs_chmod(ufs, P("/priv"), 0000), OK, "fixture: /priv shut for all");
    CHECK_EQ(open_rc(ufs, P("/priv/file"), "r"), OK, "uid 0 passes a directory with no bit at all");
    CHECK_EQ(open_rc(ufs, P("/priv/file"), "w"), OK, "and writes there");
    ALICE();
    CHECK_EQ(open_rc(ufs, P("/priv/file"), "r"), EACC, "the owner too, with the owner's bits 000");

}

#endif /* PRMBAT_H */
