/* UFSDOWN.H - is the owner of a session still there?
**
** Deliberately free of MVS dependencies, like ufsdasv.h: this header and
** src/ufsd#own.c see what the server records and reads back as plain
** words and bytes, so the decision compiles for cc370 and for a host
** compiler and test/mvs/tstufsow.c runs it under `mbt test`.  Reading the
** control blocks (ASVT, ASCB, the CSCB of the job) stays in src/ufsd#ses.c.
**
** A batch job runs in the address space of its initiator, and the
** initiator keeps that address space when the job ends.  The ASID, and
** the ASCB, therefore say nothing about the job.  What common storage
** does say (measured for OFTPD, internals/xmem.md there):
**
**   ASCBJBNI    points at the CSCB of the job while one runs in the
**               address space, is 0 between jobs, and is 0 for a TSO user
**               and a started task
**   the CSCB    holds the job name and the step name
**   the JES id  of the job is in the SSIB, which is private storage: only
**               the router, running in the client's address space, can
**               read it, and sends it with the request
** A job of the same name resubmitted into the same initiator gets the
** same CSCB, name and step: only the JES id tells the two apart.
*/

#ifndef UFSDOWN_H
#define UFSDOWN_H

/* External names: cc370 derives an 8-character MVS name from the first
** characters of the C name, so ufsd_owner_gone and ufsd_owner_superseded
** would both become UFSD@OWN.  The host build keeps the C names. */
#ifdef __MVS__
#define UFSD_OWN_EXTNAME(n)  asm(n)
#else
#define UFSD_OWN_EXTNAME(n)
#endif

/* What is known of the owner of a session, at the open and now. */
typedef struct ufsd_owner UFSD_OWNER;
struct ufsd_owner {
    unsigned        ascb;       /* ASCB at the ASID; 0: no address space     */
    unsigned        jbni;       /* ASCBJBNI; 0: no job in it, or no job kind */
    char            job[16];    /* jobname (8) and stepname (8) of that CSCB */
    char            jobid[8];   /* JES job id (SSIBJBID); all zero: unknown  */
};

/* How many requests of an address space were refused for the session they
** named (UFSD_RC_BADSESS), #313.  A short table, the address spaces that
** were refused most kept when it is full. */
#define UFSD_BADSESS_SLOTS  16U
#define UFSD_BADSESS_FIRST  5U      /* report at this many, then at each double */

typedef struct ufsd_badsess UFSD_BADSESS;
struct ufsd_badsess {
    unsigned        asid;       /* address space; 0: slot unused             */
    unsigned        count;      /* refusals so far                           */
};

/* ============================================================
** ufsd_owner_gone
**
** Has the owner recorded in `rec` gone away, judged by what is read `now`?
**
** Gone when the ASID has no address space now, when it has another one
** (a different ASCB), or, for an owner that was a job (rec->jbni != 0),
** when no job is in the address space now, another CSCB is, or the name
** or the step name in it differs (the next step of the same job, or the
** next job).
**
** `now->job` is only looked at when now->jbni equals rec->jbni: the
** caller reads the CSCB only while ASCBJBNI still points at the one that
** was recorded, so storage given back is never followed.
**
** An owner recorded without ASCBJBNI (a started task, a TSO user) has
** nothing but the ASCB to be judged by, and one recorded without an ASCB
** (rec->ascb 0: the open could not read it) only by whether the ASID is
** assigned.  Returns 1 if gone, else 0.
** ============================================================ */
int ufsd_owner_gone(const UFSD_OWNER *rec, const UFSD_OWNER *now)
    UFSD_OWN_EXTNAME("UFSD@OWG");

/* ============================================================
** ufsd_owner_superseded
**
** A session is opened from `ascb` under `jobid`: has this ended the owner
** recorded in `rec`?  An address space runs one job at a time, so a
** session recorded from the same ASCB under another JES job id belongs to
** a job that has ended -- also when the new job has the name, step and
** CSCB of the old one, which is the one case ufsd_owner_gone cannot see.
**
** Needs a job id on both sides (an all-zero id is unknown, and never
** supersedes).  Returns 1 if superseded, else 0.
** ============================================================ */
int ufsd_owner_superseded(const UFSD_OWNER *rec, unsigned ascb,
                          const char *jobid)
    UFSD_OWN_EXTNAME("UFSD@OWS");

/* ============================================================
** ufsd_owner_otherjob
**
** Does the job id a request carries differ from the one recorded for the
** session (#313)?  An address space can run more than one job over its
** lifetime, so the ASCB and the ASID alone name the address space and not the
** job.  Needs a job id on both sides: an all-zero id is unknown, and then the
** address space alone decides.  Returns 1 if both are known and differ, else
** 0.
** ============================================================ */
int ufsd_owner_otherjob(const UFSD_OWNER *rec, const char *jobid)
    UFSD_OWN_EXTNAME("UFSD@OOJ");

/* ============================================================
** ufsd_badsess_note
**
** One more request of address space `asid` was refused.  Counts it in `tab`
** (`n` slots) and returns the count when it is time to say so (at
** UFSD_BADSESS_FIRST, then each time it has doubled), else 0.  An unassigned
** ASID (0) is not counted.
** ============================================================ */
unsigned ufsd_badsess_note(UFSD_BADSESS *tab, unsigned n, unsigned asid)
    UFSD_OWN_EXTNAME("UFSD@OBN");

#endif /* UFSDOWN_H */
