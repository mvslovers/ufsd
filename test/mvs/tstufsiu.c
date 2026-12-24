/* TSTUFSIU.C - the identity of a session, against a running server (#288)
**
** MVS-only, and not a test that decides anything by itself: test/stc/identity.sh
** submits it as several jobs, one parameter each, edits /etc/passwd and
** /etc/group between them and sends F UFSD,REFRESH.  `mbt test --mvs` runs it
** with the parameter SKIP, which does nothing; that run only puts the load
** module into the test library.
**
** The caller is NOT authorized here (no clib_apf_setup) unless the parameter
** says AUTH: that is the case this step is about.  SEED and CLEAN are not
** that case: they are authorized, and become uid 0, because the files they
** edit are root's (permission bits are checked, #289; the user the other
** jobs run as maps to another uid after each edit).
**
**   SEED n            makes /etc/passwd and /etc/group (text number n, below)
**   CLEAN             removes both and /etc
**   WHO,u,g,n,s       asks UFSD who the session is and says OK or DIFF by the
**                     four numbers (uid, gid, supplementary groups, source:
**                     0 nobody, 1 from the ACEE); then tries SETUSER and
**                     SETIDS, which have to be refused (EPERM, 84) and change
**                     nothing
**   AUTH              authorizes the task (SVC 244, as every other test does),
**                     which is the caller whose ACEE UFSD must not read: the
**                     session is nobody until SETUSER; SETUSER maps a user id
**                     through the files, SETIDS takes the numbers it is given
**
** Output lines (the script reads them): "TSTUFSIU WHO uid=.. gid=.. n=..
** src=.. owner=.. group=.. g0=.. g1=..", "TSTUFSIU OK" or "TSTUFSIU DIFF ...",
** and the return code is 0 when nothing differs.
**
** Text 1: IBMUSER is uid 1000, gid 100, in groups 50 (staff) and 10 (wheel)
** Text 2: IBMUSER is uid 2000, gid 100, in group 300 (ops)
** Text 3: no line for IBMUSER (it is nobody), and a malformed line each
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mvs/apf.h>
#include "libufs.h"

static int
put_file(UFS *ufs, const char *path, const char *text)
{
    UFSFILE *fp = ufs_fopen(ufs, path, "w");
    size_t   n  = strlen(text);
    char     buf[256];

    if (!fp) {
        printf("TSTUFSIU: cannot create %s (rc %d)\n", path, ufs_last_rc(ufs));
        return 8;
    }
    memcpy(buf, text, n + 1U);
    if (n > sizeof buf || ufs_fwrite(buf, 1, (UINT32)n, fp) != (UINT32)n) {
        printf("TSTUFSIU: cannot write %s\n", path);
        ufs_fclose(&fp);
        return 8;
    }
    ufs_fclose(&fp);
    return 0;
}

static int
seed(UFS *ufs, int n)
{
    const char *pw, *gr;
    int         rc;

    switch (n) {
    case 1:
        pw = "root:x:0:0:root:/:\n"
             "ibmuser:x:1000:100:Ibm User:/u/ibmuser:\n"
             "nobody:x:65534:65534:nobody:/:\n";
        gr = "users:x:100:ibmuser\n"
             "staff:x:50:IBMUSER\n"
             "wheel:x:10:ibmuser\n";
        break;
    case 2:
        pw = "root:x:0:0:root:/:\n"
             "IBMUSER:x:2000:100:Ibm User:/u/ibmuser:\n";
        gr = "users:x:100:\n"
             "ops:x:300:ibmuser\n";
        break;
    case 3:
        pw = "root:x:0:0:root:/:\n"
             "this line has no colons\n"
             "herc01:x:1001:100::/:\n";
        gr = "users:x:100:herc01\n"
             "broken:x:abc:\n";
        break;
    default:
        printf("TSTUFSIU: no text %d\n", n);
        return 8;
    }
    rc = ufs_mkdir(ufs, "/etc");
    if (rc != UFSD_RC_OK && rc != UFSD_RC_EXIST)
        printf("TSTUFSIU: mkdir /etc rc %d\n", rc);
    if (put_file(ufs, "/etc/passwd", pw)) return 8;
    if (put_file(ufs, "/etc/group", gr)) return 8;
    printf("TSTUFSIU SEEDED %d\n", n);
    return 0;
}

static void
show(const UFS_USER *u)
{
    printf("TSTUFSIU WHO uid=%u gid=%u n=%u src=%u owner=%s group=%s g0=%u g1=%u\n",
           u->uid, u->gid, u->ngroups, u->source, u->owner, u->group,
           u->groups[0], u->groups[1]);
}

/* the numbers of PARM 'WHO,u,g,n,s' (or 'AUTH,...'): 0 when they match */
static int
compare(const UFS_USER *u, const char *spec)
{
    unsigned uid, gid, n, src;

    if (sscanf(spec, "%u,%u,%u,%u", &uid, &gid, &n, &src) != 4) {
        printf("TSTUFSIU: bad parameter %s\n", spec);
        return 8;
    }
    if (u->uid != uid || u->gid != gid || u->ngroups != n || u->source != src) {
        printf("TSTUFSIU DIFF want uid=%u gid=%u n=%u src=%u\n", uid, gid, n, src);
        return 4;
    }
    printf("TSTUFSIU OK\n");
    return 0;
}

/* SETUSER and SETIDS from a caller that is not authorized: EPERM, no change */
static int
refused(UFS *ufs)
{
    UFS_USER before, after;
    unsigned groups[1] = { 7U };
    int      rc1, rc2, bad = 0;

    if (ufs_getuser(ufs, &before) != UFSD_RC_OK) return 8;
    rc1 = ufs_setuser(ufs, "IBMUSER", "USERS");
    rc2 = ufs_setids(ufs, "ROOT", "ROOT", 0U, 0U, groups, 1U);
    if (ufs_getuser(ufs, &after) != UFSD_RC_OK) return 8;
    printf("TSTUFSIU SETUSER rc=%d SETIDS rc=%d\n", rc1, rc2);
    if (rc1 != UFSD_RC_PERM || rc2 != UFSD_RC_PERM) bad = 1;
    if (before.uid != after.uid || before.gid != after.gid
        || before.ngroups != after.ngroups
        || strcmp(before.owner, after.owner) != 0) bad = 1;
    if (bad) {
        printf("TSTUFSIU DIFF an unauthorized SETUSER was not refused\n");
        return 4;
    }
    printf("TSTUFSIU REFUSED\n");
    return 0;
}

static int
authorized(UFS *ufs, const char *spec)
{
    UFS_USER u;
    unsigned groups[2] = { 31U, 32U };
    int      rc, worst = 0;

    if (ufs_getuser(ufs, &u) != UFSD_RC_OK) return 8;
    show(&u);
    if (u.uid != 65534U || u.source != 0U || u.owner[0] != '\0') {
        printf("TSTUFSIU DIFF an authorized caller is not nobody before SETUSER\n");
        worst = 4;
    } else {
        printf("TSTUFSIU NOBODY\n");
    }

    rc = ufs_setuser(ufs, "IBMUSER", NULL);
    printf("TSTUFSIU SETUSER rc=%d\n", rc);
    if (rc != UFSD_RC_OK || ufs_getuser(ufs, &u) != UFSD_RC_OK) return 8;
    show(&u);
    if (u.source != 2U) { printf("TSTUFSIU DIFF source is not SETUSER\n"); worst = 4; }
    if (compare(&u, spec) == 4) worst = 4;

    rc = ufs_setids(ufs, "FTPUSER", "FTP", 4242U, 4243U, groups, 2U);
    printf("TSTUFSIU SETIDS rc=%d\n", rc);
    if (rc != UFSD_RC_OK || ufs_getuser(ufs, &u) != UFSD_RC_OK) return 8;
    show(&u);
    if (u.uid != 4242U || u.gid != 4243U || u.ngroups != 2U
        || u.groups[0] != 31U || u.groups[1] != 32U
        || strcmp(u.owner, "FTPUSER") != 0 || strcmp(u.group, "FTP") != 0
        || u.source != 2U) {
        printf("TSTUFSIU DIFF SETIDS did not take what it was given\n");
        worst = 4;
    }
    rc = ufs_setuser(ufs, "NOSUCH", NULL);
    if (rc != UFSD_RC_OK || ufs_getuser(ufs, &u) != UFSD_RC_OK) return 8;
    show(&u);
    if (u.uid != 65534U || strcmp(u.owner, "NOSUCH") != 0) {
        printf("TSTUFSIU DIFF a user with no entry is not nobody\n");
        worst = 4;
    }
    if (!worst) printf("TSTUFSIU OK\n");
    return worst;
}

/* SEED and CLEAN are root's jobs; AUTH is authorized as itself */
static int
is_root_job(const char *mode)
{
    return strncmp(mode, "SEED,", 5) == 0 || strcmp(mode, "CLEAN") == 0;
}

/* The mount at /etc is limited to IBMUSER (OWNER()); the files are root's. */
static int
become_root(UFS *ufs)
{
    if (ufs_setids(ufs, "IBMUSER", "ROOT", 0U, 0U, NULL, 0U) == UFSD_RC_OK)
        return 0;
    printf("TSTUFSIU: cannot become uid 0 (rc %d)\n", ufs_last_rc(ufs));
    return 8;
}

static void
clean(UFS *ufs)
{
    (void)ufs_remove(ufs, "/etc/passwd");
    (void)ufs_remove(ufs, "/etc/group");
    (void)ufs_rmdir(ufs, "/etc");
    printf("TSTUFSIU CLEANED\n");
}

int
main(int argc, char **argv)
{
    UFS        *ufs;
    char        spec[128];
    int         i, rc = 0;
    const char *mode;

    spec[0] = '\0';
    for (i = 1; i < argc; i++) {
        if (spec[0] != '\0') strncat(spec, ",", sizeof spec - strlen(spec) - 1U);
        strncat(spec, argv[i], sizeof spec - strlen(spec) - 1U);
    }
    mode = spec[0] ? spec : "SKIP";

    if (strcmp(mode, "SKIP") == 0) {
        printf("TSTUFSIU: skipped, run by test/stc/identity.sh\n");
        CHECK(1, "loaded");
        return mbt_test_summary("TSTUFSIU");
    }

    if (strncmp(mode, "AUTH", 4) == 0 || is_root_job(mode)) {
        rc = clib_apf_setup(argv[0]);
        if (rc) {
            printf("TSTUFSIU: APF setup failed, RC=%d\n", rc);
            return 8;
        }
    } else if (__isauth()) {
        printf("TSTUFSIU: the task is authorized -- it must not be\n");
        return 8;
    }

    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSIU: ufsnew() failed -- UFSD running?\n");
        return 8;
    }

    if (is_root_job(mode) && become_root(ufs) != 0) {
        ufsfree(&ufs);
        return 8;
    }
    if (strncmp(mode, "SEED,", 5) == 0) {
        rc = seed(ufs, atoi(mode + 5));
    } else if (strcmp(mode, "CLEAN") == 0) {
        clean(ufs);
    } else if (strncmp(mode, "WHO,", 4) == 0) {
        UFS_USER u;

        if (ufs_getuser(ufs, &u) != UFSD_RC_OK) {
            printf("TSTUFSIU: GETUSER failed (rc %d)\n", ufs_last_rc(ufs));
            rc = 8;
        } else {
            show(&u);
            rc = compare(&u, mode + 4);
            if (rc == 0) rc = refused(ufs);
        }
    } else if (strncmp(mode, "AUTH,", 5) == 0) {
        rc = authorized(ufs, mode + 5);
    } else {
        printf("TSTUFSIU: unknown parameter %s\n", mode);
        rc = 8;
    }
    ufsfree(&ufs);
    return rc;
}
