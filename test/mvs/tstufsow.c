/* TSTUFSOW.C - is the owner of a session still there? (#228)
**
** Covers the decision SESSIONS PRUNE and the session open rest on
** (src/ufsd#own.c).  Dual-target: `mbt test` runs it natively, `mbt test
** --mvs` runs it as a load module.
**
** The case #228 is about: a batch job runs in its initiator's address
** space, which stays when the job ends, so the ASID and the ASCB are the
** same before and after.  What differs is ASCBJBNI (0 between jobs, another
** CSCB, another job name or step), and, for a job of the same name in the
** same initiator, only the JES job id.  The dangerous direction is the
** other one: a false "gone" releases the session of a job that still runs,
** so every case that must stay alive is asserted as hard as every case that
** must go.
*/

#include <mbtcheck.h>
#include <string.h>
#include "ufsdown.h"

#define ASCB_A   0x00F01000U
#define ASCB_B   0x00F02000U
#define CSCB_1   0x00FE1740U
#define CSCB_2   0x00FE1690U

/* A job as the open records it: in ASCB_A, CSCB_1, job and step names, JES id */
static UFSD_OWNER
job(unsigned ascb, unsigned jbni, const char *jobname, const char *step,
    const char *jobid)
{
    UFSD_OWNER o;

    memset(&o, 0, sizeof(o));
    o.ascb = ascb;
    o.jbni = jbni;
    if (jobname) memcpy(o.job,     jobname, 8);
    if (step)    memcpy(o.job + 8, step,     8);
    if (jobid)   memcpy(o.jobid,   jobid,    8);
    return o;
}

static UFSD_OWNER
rec_job(void)
{
    return job(ASCB_A, CSCB_1, "SESLEAK ", "S01     ", "JOB00044");
}

/* ============================================================
** The job is still running: never gone.
** ============================================================ */
static void
check_alive(void)
{
    UFSD_OWNER rec = rec_job();
    UFSD_OWNER now = rec_job();

    CHECK(!ufsd_owner_gone(&rec, &now), "the same job in the same initiator is not gone");

    /* ufsd_owner_gone does not look at the job id: the SVC routine does not send
    ** it for the PRUNE, and the id is not read cross-address-space */
    memcpy(now.jobid, "JOB00099", 8);
    CHECK(!ufsd_owner_gone(&rec, &now), "the job id is not part of the PRUNE decision");
}

/* ============================================================
** The cases #228 reports, and the ones around them
** ============================================================ */
static void
check_gone(void)
{
    UFSD_OWNER rec = rec_job();
    UFSD_OWNER now;

    /* the address space is gone */
    now = job(0U, 0U, NULL, NULL, NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "no address space at the ASID: gone");

    /* the ASID belongs to another address space */
    now = job(ASCB_B, CSCB_1, "SESLEAK ", "S01     ", NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "another ASCB at the ASID: gone");

    /* the initiator keeps its address space; the job is gone (#228):
    ** cancelled, or ended normally without ufs_fclose()/ufsfree() */
    now = job(ASCB_A, 0U, NULL, NULL, NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "the initiator is idle (ASCBJBNI 0): gone");

    /* another job in the initiator, with its own CSCB */
    now = job(ASCB_A, CSCB_2, NULL, NULL, NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "another CSCB: gone");

    /* another job on the same CSCB */
    now = job(ASCB_A, CSCB_1, "OTHERJOB", "S01     ", NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "same CSCB, another job name: gone");

    /* the next step of the job: the task that opened the session has ended */
    now = job(ASCB_A, CSCB_1, "SESLEAK ", "S02     ", NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "same job, another step: gone");
}

/* ============================================================
** An owner that is not a batch job: the address space is all there is
** ============================================================ */
static void
check_not_a_job(void)
{
    UFSD_OWNER rec = job(ASCB_A, 0U, NULL, NULL, "STC00012");
    UFSD_OWNER now;

    now = job(ASCB_A, 0U, NULL, NULL, NULL);
    CHECK(!ufsd_owner_gone(&rec, &now), "a started task or TSO user in its address space is not gone");

    /* a job came into the address space: it is not this owner's business */
    now = job(ASCB_A, CSCB_1, "SESLEAK ", "S01     ", NULL);
    CHECK(!ufsd_owner_gone(&rec, &now), "ASCBJBNI appearing does not end a session that had none");

    now = job(0U, 0U, NULL, NULL, NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "its address space ended: gone");

    now = job(ASCB_B, 0U, NULL, NULL, NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "another address space at the ASID: gone");
}

/* ============================================================
** The open could not read the ASCB: judged by the ASID alone, as before
** ============================================================ */
static void
check_no_ascb(void)
{
    UFSD_OWNER rec = job(0U, 0U, NULL, NULL, NULL);
    UFSD_OWNER now;

    now = job(ASCB_A, CSCB_1, "SESLEAK ", "S01     ", NULL);
    CHECK(!ufsd_owner_gone(&rec, &now), "no ASCB recorded, an address space at the ASID: not gone");

    now = job(0U, 0U, NULL, NULL, NULL);
    CHECK(ufsd_owner_gone(&rec, &now), "no ASCB recorded, none at the ASID: gone");
}

/* ============================================================
** A job of the same name in the same initiator: same ASCB, CSCB, name and
** step.  Only the JES job id tells them apart, and only the session open
** (which has the new job's id) can use it.
** ============================================================ */
static void
check_superseded(void)
{
    UFSD_OWNER rec = rec_job();

    CHECK(ufsd_owner_superseded(&rec, ASCB_A, "JOB00045"),
          "same ASCB, another job id: superseded");
    CHECK(!ufsd_owner_superseded(&rec, ASCB_A, "JOB00044"),
          "same ASCB, the same job id: another session of the same job, not superseded");
    CHECK(!ufsd_owner_superseded(&rec, ASCB_B, "JOB00045"),
          "another ASCB: another address space's session is not touched");
    CHECK(!ufsd_owner_superseded(&rec, 0U, "JOB00045"),
          "no ASCB: not superseded");

    /* an id that is not known on either side decides nothing */
    CHECK(!ufsd_owner_superseded(&rec, ASCB_A, "\0\0\0\0\0\0\0\0"),
          "the opener's id unknown: not superseded");
    rec = job(ASCB_A, CSCB_1, "SESLEAK ", "S01     ", NULL);
    CHECK(!ufsd_owner_superseded(&rec, ASCB_A, "JOB00045"),
          "the recorded id unknown: not superseded");

    CHECK(!ufsd_owner_superseded(NULL, ASCB_A, "JOB00045"), "no record: not superseded");
    CHECK(!ufsd_owner_superseded(&rec, ASCB_A, NULL), "no id: not superseded");
    CHECK(!ufsd_owner_gone(NULL, &rec), "no record: not gone");
    CHECK(!ufsd_owner_gone(&rec, NULL), "nothing read: not gone");
}

/* ============================================================
** #313: the job a request comes from, against the job the session was opened
** by.  Both ids known and different: another job.  An id unknown on either
** side decides nothing.
** ============================================================ */
static void
check_otherjob(void)
{
    UFSD_OWNER rec = rec_job();

    CHECK(ufsd_owner_otherjob(&rec, "JOB00045"), "another job id: another job");
    CHECK(!ufsd_owner_otherjob(&rec, "JOB00044"), "the same job id: the same job");
    CHECK(!ufsd_owner_otherjob(&rec, "\0\0\0\0\0\0\0\0"), "the request's id unknown: not another job");
    rec = job(ASCB_A, CSCB_1, "SESLEAK ", "S01     ", NULL);
    CHECK(!ufsd_owner_otherjob(&rec, "JOB00045"), "the recorded id unknown: not another job");
    CHECK(!ufsd_owner_otherjob(NULL, "JOB00045"), "no record: not another job");
    CHECK(!ufsd_owner_otherjob(&rec, NULL), "no id: not another job");
}

/* ============================================================
** #313: the count of refused requests per address space.  Said at the
** fifth, then each time it has doubled, per address space.
** ============================================================ */
static void
check_badsess(void)
{
    UFSD_BADSESS tab[3];
    unsigned     i;
    unsigned     said[8];
    unsigned     nsaid = 0U;

    memset(tab, 0, sizeof(tab));
    for (i = 1U; i <= 41U; i++) {
        unsigned c = ufsd_badsess_note(tab, 3U, 0x21U);
        if (c != 0U && nsaid < 8U) said[nsaid++] = c;
    }
    CHECK(nsaid == 4U && said[0] == 5U && said[1] == 10U && said[2] == 20U && said[3] == 40U,
          "reported at 5, 10, 20 and 40");

    memset(tab, 0, sizeof(tab));
    for (i = 1U; i <= 4U; i++) {
        CHECK(ufsd_badsess_note(tab, 3U, 0x21U) == 0U, "four from one address space: not yet");
        CHECK(ufsd_badsess_note(tab, 3U, 0x22U) == 0U, "four from another: its own count");
    }
    CHECK(ufsd_badsess_note(tab, 3U, 0x21U) == 5U, "the fifth from the first");
    CHECK(ufsd_badsess_note(tab, 3U, 0x22U) == 5U, "the fifth from the second");

    /* a full table gives up the address space with the fewest refusals */
    memset(tab, 0, sizeof(tab));
    for (i = 1U; i <= 4U; i++) (void)ufsd_badsess_note(tab, 3U, 0x21U);
    for (i = 1U; i <= 3U; i++) (void)ufsd_badsess_note(tab, 3U, 0x22U);
    (void)ufsd_badsess_note(tab, 3U, 0x23U);
    (void)ufsd_badsess_note(tab, 3U, 0x24U);       /* takes the slot of 0x23 */
    CHECK(ufsd_badsess_note(tab, 3U, 0x21U) == 5U, "the address space with the most refusals is kept");

    CHECK(ufsd_badsess_note(tab, 3U, 0U) == 0U, "ASID 0 is not counted");
    CHECK(ufsd_badsess_note(NULL, 3U, 0x21U) == 0U, "no table: nothing");
    CHECK(ufsd_badsess_note(tab, 0U, 0x21U) == 0U, "no slots: nothing");
}

int
main(void)
{
    check_alive();
    check_gone();
    check_not_a_job();
    check_no_ascb();
    check_superseded();
    check_otherjob();
    check_badsess();
    return mbt_test_summary("TSTUFSOW");
}
