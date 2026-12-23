/* TSTUFSSO.C - the session of a job that is gone, against a running server (#228)
**
** MVS-only, and not a test that decides anything by itself: test/stc/sesprune.sh
** submits it as several jobs, one parameter each, and judges what the server's
** console and the free block count say between them.  `mbt test --mvs` runs it
** with the parameter SKIP, which does nothing; that run only puts the load
** module into the test library.
**
**   LEAK   opens a session, makes a file of about 40 KB, takes its name away
**          and ends normally -- without ufs_fclose() and without ufsfree().
**          The job ends, the initiator keeps its address space, and the
**          session stays in the server with the file open.
**   HOLD   the same, then waits (up to 15 minutes) so that the job can be
**          cancelled.  A job that returns from the wait ends like LEAK.
**   FREE   opens a session, prints the free block count of /u/ibmuser as
**          "TSTUFSSO FREE=n", and closes the session properly.
**
** The same module is the two jobs of test/stc/sesbind.sh (#309), a session
** belongs to the address space that opened it:
**
**   OWN             opens a session and a file, prints the token and the fd as
**                   "TSTUFSSO TOKEN=hhhhhhhh FD=n", waits about 100 seconds,
**                   then uses its session once more (a write to the open file,
**                   a SETUSER, a STAT) and prints what it finds: the size of
**                   the file, "TSTUFSSO OWNSIZE=n OWNRC=n", and the owner.
**   FOREIGN,tok,fd  a job in another address space that holds that token and
**                   fd: it presents them as its own -- STATFS, SETUSER, a
**                   write to and a read from the file, FCLOSE of the fd,
**                   SESS_CLOSE -- and prints the answer of each as
**                   "TSTUFSSO FOREIGN name=rc".  All sixteen (UFSD_RC_BADSESS)
**                   on a server that binds a session to its address space.
**
** And the two jobs of test/stc/sesjob.sh (#313), a session belongs to the job
** as well as to the address space: two jobs that run one after the other in
** the same initiator, so in the same address space.
**
**   LEFT            opens a session and a file, prints "TSTUFSSO TOKEN=hhhhhhhh
**                   FD=n" and ends normally, without closing either.
**   STOLEN,tok,fd   the next job in the initiator, without a session of its
**                   own: it presents that token and fd in the same requests as
**                   FOREIGN, and prints "TSTUFSSO STOLEN name=rc" for each.  All
**                   sixteen (UFSD_RC_BADSESS) on a server that binds a session
**                   to its job; it then tries FCLOSE and SESS_CLOSE with them,
**                   which must change nothing in the other job's session.
**
** The file is made in /u/ibmuser, the working area of a standard UFSD.  The
** one block count that matters is printed as "TSTUFSSO BFREE=n" at the start
** and "TSTUFSSO USED=n" after the file is written: the blocks the file holds.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mvs/apf.h>
#include "libufs.h"

#define HOME   "/u/ibmuser"
#define FILE_  HOME "/SESPRUNE"
#define OWNER  "IBMUSER"
#define SIZE   40000U
#define BINDFILE HOME "/SESBIND"
#define OWNMSG   100U        /* what OWN writes at the start, and at the end */

static unsigned
free_blocks(UFS *ufs)
{
    UFSSTATFS s;

    if (ufs_statfs(ufs, HOME, &s) != UFSD_RC_OK) return 0xFFFFFFFFU;
    return s.bfree;
}

/* Make the file, write SIZE bytes, take the name away.  The handle is left
** open on purpose: it is what this program exists to leave behind. */
static int
leave_file(UFS *ufs)
{
    UFSFILE *fp;
    char     buf[1000];
    unsigned off, before, after;

    (void)ufs_remove(ufs, FILE_);
    before = free_blocks(ufs);
    printf("TSTUFSSO BFREE=%u\n", before);

    fp = ufs_fopen(ufs, FILE_, "w");
    if (!fp) {
        printf("TSTUFSSO: cannot create %s\n", FILE_);
        return 8;
    }
    memset(buf, 'S', sizeof buf);
    for (off = 0; off < SIZE; off += (unsigned)sizeof buf) {
        if (ufs_fwrite(buf, 1, sizeof buf, fp) != sizeof buf) {
            printf("TSTUFSSO: write failed at %u\n", off);
            return 8;
        }
    }
    if (ufs_remove(ufs, FILE_) != UFSD_RC_OK) {
        printf("TSTUFSSO: cannot remove the name\n");
        return 8;
    }
    after = free_blocks(ufs);
    printf("TSTUFSSO USED=%u\n", before - after);
    return 0;
}

/* The job that owns a session and waits for another job to try it. */
static int
own_session(UFS *ufs)
{
    UFSFILE *fp;
    UFSDLIST st;
    char     buf[OWNMSG];
    int      i, rc, wrc = 0;

    (void)ufs_remove(ufs, BINDFILE);
    fp = ufs_fopen(ufs, BINDFILE, "w");
    if (!fp) {
        printf("TSTUFSSO: cannot create %s\n", BINDFILE);
        return 8;
    }
    memset(buf, 'O', sizeof buf);
    if (ufs_fwrite(buf, 1, sizeof buf, fp) != sizeof buf) wrc = 8;
    ufs_fsync(fp);
    printf("TSTUFSSO TOKEN=%08X FD=%d\n", ufs->token, fp->fd);
    printf("TSTUFSSO: waiting\n");
    fflush(stdout);
    for (i = 0; i < 50; i++) sleep(2);

    /* The session as this job left it? */
    if (ufs_fwrite(buf, 1, sizeof buf, fp) != sizeof buf) wrc = 8;
    ufs_fsync(fp);
    if (fp->error) wrc = fp->error;
    ufs_fclose(&fp);
    rc = ufs_stat(ufs, BINDFILE, &st);
    printf("TSTUFSSO OWNSIZE=%u OWNRC=%d OWNER=%s\n",
           rc == UFSD_RC_OK ? st.filesize : 0xFFFFFFFFU, wrc ? wrc : rc,
           rc == UFSD_RC_OK ? st.owner : "?");
    (void)ufs_remove(ufs, BINDFILE);
    return 0;
}

/* Present the token and the fd of another job's session in the places where
** a program would present its own: STATFS, SETUSER, a write to and a read from
** the file.  `ufs` is any handle; its token is changed for the time and put
** back.  Prints "TSTUFSSO <tag> name=rc". */
static int
present_token(UFS *ufs, unsigned tok, int fd, const char *tag)
{
    UFSSTATFS sf;
    UFSFILE  *fp;
    unsigned  mine = ufs->token;
    char      buf[50];
    int       rc;

    ufs->token = tok;
    rc = ufs_statfs(ufs, HOME, &sf);
    printf("TSTUFSSO %s statfs=%d\n", tag, rc);
    rc = ufs_setuser(ufs, "MALLORY", "SYS1");
    printf("TSTUFSSO %s setuser=%d\n", tag, rc);
    ufs->token = mine;

    fp = (UFSFILE *)calloc(1, sizeof(UFSFILE));
    if (!fp) return 8;
    memcpy(fp->eye, "LIBUFSFP", 8);
    fp->token = tok;
    fp->fd    = fd;
    memset(buf, 'X', sizeof buf);
    (void)ufs_fwrite(buf, 1, sizeof buf, fp);
    ufs_fsync(fp);
    printf("TSTUFSSO %s fwrite=%d\n", tag, fp->error);
    fp->error = 0;
    fp->flags = 0;
    (void)ufs_fread(buf, 1, sizeof buf, fp);
    printf("TSTUFSSO %s fread=%d\n", tag, fp->error);
    free(fp);                          /* no fclose: it hides the answer   */
    return 0;
}

/* A handle that has no session of its own, only the token of another. */
static UFS *
handle_of(unsigned tok)
{
    UFS *h = (UFS *)calloc(1, sizeof(UFS));

    if (!h) return NULL;
    memcpy(h->eye, "LIBUFSUFS", 8);
    h->token       = tok;
    h->create_perm = 0755U;
    memcpy(h->cwd.eye, "LIBCWD  ", 8);
    h->cwd.path[0] = '/';
    h->cwd.path[1] = '\0';
    return h;
}

/* The job in another address space.  Its own session is open; it presents
** the other job's token, and fd, in the places where it would present its
** own. */
static int
foreign_session(UFS *ufs, unsigned tok, int fd)
{
    UFSFILE  *fp;
    UFS      *other;
    unsigned  mine = ufs->token;
    int       rc;

    rc = present_token(ufs, tok, fd, "FOREIGN");
    if (rc) return rc;

    /* ufs_fclose and ufsfree ignore the answer; what they did shows in the
    ** other job.  Close the fd and the session with the other token, then
    ** give back our own session as usual. */
    fp = (UFSFILE *)calloc(1, sizeof(UFSFILE));
    if (!fp) return 8;
    memcpy(fp->eye, "LIBUFSFP", 8);
    fp->token = tok;
    fp->fd    = fd;
    ufs_fclose(&fp);
    other = (UFS *)calloc(1, sizeof(UFS));
    if (!other) return 8;
    memcpy(other->eye, "LIBUFSUFS", 8);
    other->token = tok;
    ufsfree(&other);                   /* SESS_CLOSE with the other token  */
    ufs->token = mine;
    ufsfree(&ufs);
    printf("TSTUFSSO FOREIGN done\n");
    return 0;
}

/* The job that leaves a session and a file open and ends. */
static int
left_session(UFS *ufs)
{
    UFSFILE *fp;
    char     buf[OWNMSG];

    (void)ufs_remove(ufs, BINDFILE);
    fp = ufs_fopen(ufs, BINDFILE, "w");
    if (!fp) {
        printf("TSTUFSSO: cannot create %s\n", BINDFILE);
        return 8;
    }
    memset(buf, 'O', sizeof buf);
    if (ufs_fwrite(buf, 1, sizeof buf, fp) != sizeof buf) return 8;
    ufs_fsync(fp);
    printf("TSTUFSSO TOKEN=%08X FD=%d\n", ufs->token, fp->fd);
    return 0;                          /* no ufs_fclose(), no ufsfree()    */
}

/* STOLEN,token[,fd]: present another job's token, then FCLOSE and
** SESS_CLOSE with it, answers ignored. */
static int
run_stolen(const char *arg)
{
    char    *end;
    unsigned tok = (unsigned)strtoul(arg, &end, 16);
    int      fd  = (*end == ',') ? atoi(end + 1) : -1;
    UFS     *h   = handle_of(tok);
    UFSFILE *fp;
    int      rc;

    if (!h) return 8;
    rc = present_token(h, tok, fd, "STOLEN");
    if (!rc) {
        fp = (UFSFILE *)calloc(1, sizeof(UFSFILE));
        if (!fp) {
            rc = 8;
        } else {
            memcpy(fp->eye, "LIBUFSFP", 8);
            fp->token = tok;
            fp->fd    = fd;
            ufs_fclose(&fp);
        }
    }
    ufsfree(&h);
    if (!rc) printf("TSTUFSSO STOLEN done\n");
    return rc;
}

int
main(int argc, char **argv)
{
    UFS        *ufs;
    int         rc;
    const char *mode = (argc > 1) ? argv[1] : "SKIP";

    if (strcmp(mode, "SKIP") == 0) {
        printf("TSTUFSSO: skipped, run by test/stc/sesprune.sh\n");
        CHECK(1, "loaded");
        return mbt_test_summary("TSTUFSSO");
    }

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSSO: APF setup failed, RC=%d\n", rc);
        return 8;
    }
    if (strncmp(mode, "STOLEN,", 7) == 0)
        return run_stolen(mode + 7);

    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSSO: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    (void)ufs_setuser(ufs, OWNER, "SYS1");

    if (strcmp(mode, "OWN") == 0) {
        rc = own_session(ufs);
        ufsfree(&ufs);
        return rc;
    }

    if (strncmp(mode, "FOREIGN,", 8) == 0) {
        char    *end;
        unsigned tok = (unsigned)strtoul(mode + 8, &end, 16);
        int      fd  = (*end == ',') ? atoi(end + 1) : -1;

        return foreign_session(ufs, tok, fd);
    }

    if (strcmp(mode, "LEFT") == 0) {
        rc = left_session(ufs);
        return rc;
    }

    if (strcmp(mode, "FREE") == 0) {
        printf("TSTUFSSO FREE=%u\n", free_blocks(ufs));
        ufsfree(&ufs);
        return 0;
    }

    if (strcmp(mode, "LEAK") != 0 && strcmp(mode, "HOLD") != 0) {
        printf("TSTUFSSO: unknown parameter %s\n", mode);
        ufsfree(&ufs);
        return 8;
    }

    rc = leave_file(ufs);
    if (rc) return rc;
    if (strcmp(mode, "HOLD") == 0) {
        printf("TSTUFSSO: waiting\n");
        fflush(stdout);
        sleep(900);
    }
    printf("TSTUFSSO: ends without closing\n");
    return 0;                /* no ufs_fclose(), no ufsfree() */
}
