/* TSTUFSTH.C - the tasks of one job, against a running server
**
** MVS-only: drives UFSD through libufs and the SVC routine.
**
** A session belongs to the job that opened it and to its address space (#309,
** #313).  A server such as FTPD or HTTPD runs many tasks in one job: each one
** has its own TCB and the same job.  This test is such a job, with subtasks
** made by cthread_create_ex():
**
**   A  three subtasks each open a session of their own, write a file, read it
**      back and compare, remove it and close the session
**   B  a subtask uses the session its parent opened -- STAT, STATFS, SETUSER
**      and a read of a file the parent wrote -- and every request must be
**      answered UFSD_RC_OK, not UFSD_RC_BADSESS (16)
**   C  the parent's session is as it was after the subtasks have ended
**
** What it catches: a job id taken from the task and not from the job (every
** subtask refused), or a check that lets only the task that opened a session
** use it.
**
** The files are made in /u/ibmuser, the working area of a standard UFSD, and
** removed again.
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mvs/apf.h>
#include <mvs/thread.h>
#include "libufs.h"

#define HOME    "/u/ibmuser"
#define OWNER   "IBMUSER"
#define NOWN    3                 /* subtasks with a session of their own    */
#define BUFSZ   5000U             /* more than one block of 4096             */
#define SHRFILE HOME "/QATHSHR"

#define NOT_RUN (-1000)

typedef struct {
    UFS     *shared;              /* the parent's session, B                 */
    int      id;
    int      open_rc;             /* ufsnew() returned a session: 0          */
    int      write_ok;
    int      read_ok;
    int      same;                /* what was read is what was written       */
    int      remove_rc;
    int      stat_rc;
    int      statfs_rc;
    int      setuser_rc;
    int      read_rc;
    int      done;
} TASK;

static TASK task[NOWN + 1];

static void
fill(char *buf, int id)
{
    for (unsigned i = 0; i < BUFSZ; i++) buf[i] = (char)('A' + (i + (unsigned)id) % 26);
}

/* A: a session of the subtask's own, a file, back and compare. */
static int
own_task(void *arg1, void *arg2)
{
    TASK     *t = (TASK *)arg1;
    UFS      *ufs;
    UFSFILE  *fp;
    char     *out;
    char     *in;
    char      path[40];

    (void)arg2;
    t->open_rc = NOT_RUN;
    ufs = ufsnew();
    if (!ufs) { t->open_rc = -1; t->done = 1; return 8; }
    t->open_rc = ufs_setuser(ufs, OWNER, "SYS1");
    out = (char *)malloc(BUFSZ);
    in  = (char *)malloc(BUFSZ);
    if (out && in) {
        snprintf(path, sizeof path, "%s/QATH%d", HOME, t->id);
        fill(out, t->id);
        (void)ufs_remove(ufs, path);
        fp = ufs_fopen(ufs, path, "w");
        if (fp) {
            t->write_ok = (ufs_fwrite(out, 1, BUFSZ, fp) == BUFSZ);
            ufs_fclose(&fp);
        }
        fp = ufs_fopen(ufs, path, "r");
        if (fp) {
            t->read_ok = (ufs_fread(in, 1, BUFSZ, fp) == BUFSZ);
            t->same = t->read_ok && memcmp(in, out, BUFSZ) == 0;
            ufs_fclose(&fp);
        }
        t->remove_rc = ufs_remove(ufs, path);
    }
    free(out);
    free(in);
    ufsfree(&ufs);
    t->done = 1;
    return 0;
}

/* B: the parent's session, presented by another task of the same job. */
static int
shared_task(void *arg1, void *arg2)
{
    TASK      *t = (TASK *)arg1;
    UFSDLIST   st;
    UFSSTATFS  sf;
    UFSFILE   *fp;
    char       in[100];

    (void)arg2;
    t->stat_rc = ufs_stat(t->shared, SHRFILE, &st);
    t->statfs_rc = ufs_statfs(t->shared, HOME, &sf);
    t->setuser_rc = ufs_setuser(t->shared, OWNER, "SYS1");
    t->read_rc = NOT_RUN;
    fp = ufs_fopen(t->shared, SHRFILE, "r");
    if (fp) {
        t->read_rc = (ufs_fread(in, 1, sizeof in, fp) == sizeof in) ? 0 : 8;
        ufs_fclose(&fp);
    }
    t->done = 1;
    return 0;
}

/* Start fn on a subtask, wait for its end, free it; 0 if it ran. */
static int
run_tasks(int n, int (*fn)(void *, void *), TASK *tasks)
{
    CTHDTASK *th[NOWN + 1];
    int       i;
    int       rc = 0;

    for (i = 0; i < n; i++) {
        th[i] = cthread_create_ex((void *)fn, &tasks[i], NULL, 64U * 1024U);
        if (!th[i]) rc = 8;
    }
    for (i = 0; i < n; i++) {
        if (!th[i]) continue;
        cthread_wait(&th[i]->termecb);
        cthread_delete(&th[i]);
    }
    return rc;
}

int
main(int argc, char **argv)
{
    UFS       *ufs;
    UFSFILE   *fp;
    UFSDLIST   st;
    char       buf[100];
    int        i;
    int        rc;

    (void)argc;
    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSTH: APF setup failed, RC=%d\n", rc);
        return 8;
    }

    ufs = ufsnew();
    if (!ufs) {
        printf("TSTUFSTH: ufsnew() failed -- UFSD running?\n");
        return 8;
    }
    rc = ufs_setuser(ufs, OWNER, "SYS1");
    if (rc != UFSD_RC_OK) {
        printf("TSTUFSTH: SETUSER failed, RC=%d\n", rc);
        ufsfree(&ufs);
        return 8;
    }

    /* A */
    for (i = 0; i < NOWN; i++) {
        memset(&task[i], 0, sizeof task[i]);
        task[i].id = i;
    }
    CHECK_EQ(run_tasks(NOWN, own_task, task), 0, "A: the subtasks started");
    for (i = 0; i < NOWN; i++) {
        CHECK(task[i].done, "A: the subtask ran to its end");
        CHECK_EQ(task[i].open_rc, UFSD_RC_OK, "A: its own session, SETUSER");
        CHECK(task[i].write_ok, "A: file written");
        CHECK(task[i].read_ok, "A: file read back");
        CHECK(task[i].same, "A: what was read is what was written");
        CHECK_EQ(task[i].remove_rc, UFSD_RC_OK, "A: file removed");
    }

    /* B: the parent's session and a file in it, used from a subtask */
    memset(buf, 'P', sizeof buf);
    (void)ufs_remove(ufs, SHRFILE);
    fp = ufs_fopen(ufs, SHRFILE, "w");
    CHECK(fp != NULL, "B: the parent's file");
    if (fp) {
        CHECK(ufs_fwrite(buf, 1, sizeof buf, fp) == sizeof buf,
              "B: the parent wrote it");
        ufs_fclose(&fp);
    }
    memset(&task[0], 0, sizeof task[0]);
    task[0].shared = ufs;
    CHECK_EQ(run_tasks(1, shared_task, task), 0, "B: the subtask started");
    CHECK(task[0].done, "B: the subtask ran to its end");
    CHECK_EQ(task[0].stat_rc, UFSD_RC_OK, "B: STAT in the parent's session");
    CHECK_EQ(task[0].statfs_rc, UFSD_RC_OK, "B: STATFS in the parent's session");
    CHECK_EQ(task[0].setuser_rc, UFSD_RC_OK, "B: SETUSER in the parent's session");
    CHECK_EQ(task[0].read_rc, 0, "B: a read of the parent's file");

    /* C */
    CHECK_EQ(ufs_stat(ufs, SHRFILE, &st), UFSD_RC_OK,
             "C: the parent's session is as it was");
    CHECK_EQ(ufs_remove(ufs, SHRFILE), UFSD_RC_OK, "C: file removed");
    ufsfree(&ufs);

    return mbt_test_summary("TSTUFSTH");
}
