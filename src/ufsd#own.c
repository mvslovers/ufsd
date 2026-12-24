/* UFSD#OWN.C - is the owner of a session still there? (#228)
**
** The decision half, in portable C (see include/ufsdown.h): it compares
** two UFSD_OWNER records and reads nothing else, so `mbt test` runs it
** natively (test/mvs/tstufsow.c).  src/ufsd#ses.c fills the records from
** the ASVT, the ASCB and the CSCB.
**
** A false "gone" releases the session of a job that is still running, and
** the next request of that job answers UFSD_RC_BADSESS.  A false "not
** gone" is what #228 is: a file held until the server restarts.  So every
** test below answers "gone" only on a difference it has actually read.
*/

#include <string.h>
#include "ufsdown.h"

static int
jobid_known(const char *jobid)
{
    unsigned i;

    for (i = 0; i < 8U; i++) {
        if (jobid[i] != '\0')
            return 1;
    }
    return 0;
}

int
ufsd_owner_gone(const UFSD_OWNER *rec, const UFSD_OWNER *now)
{
    if (!rec || !now)
        return 0;

    /* No address space at the ASID */
    if (now->ascb == 0U)
        return 1;

    /* The open could not tell the ASCB: an address space at the ASID is all
    ** there is to judge by */
    if (rec->ascb == 0U)
        return 0;

    /* Another address space has the ASID now */
    if (now->ascb != rec->ascb)
        return 1;

    /* Not a job (started task, TSO user): the address space is all there is */
    if (rec->jbni == 0U)
        return 0;

    /* A job when the session was opened: still that job's CSCB? */
    if (now->jbni != rec->jbni)
        return 1;
    if (memcmp(now->job, rec->job, sizeof(rec->job)) != 0)
        return 1;

    return 0;
}

int
ufsd_owner_superseded(const UFSD_OWNER *rec, unsigned ascb, const char *jobid)
{
    if (!rec || !jobid)
        return 0;
    if (ascb == 0U || rec->ascb != ascb)
        return 0;
    return ufsd_owner_otherjob(rec, jobid);
}

int
ufsd_owner_otherjob(const UFSD_OWNER *rec, const char *jobid)
{
    if (!rec || !jobid)
        return 0;
    if (!jobid_known(rec->jobid) || !jobid_known(jobid))
        return 0;
    return memcmp(rec->jobid, jobid, sizeof(rec->jobid)) != 0;
}

unsigned
ufsd_badsess_note(UFSD_BADSESS *tab, unsigned n, unsigned asid)
{
    unsigned i;
    unsigned use;
    unsigned q;

    if (!tab || n == 0U || asid == 0U)
        return 0;

    /* The table is not serialized: two server tasks refusing at the same time
    ** may lose a count or share a slot.  It only drives a trace entry, so an
    ** off-by-one there is harmless; no decision depends on it.
    **
    ** The slot of this address space, else a free one, else the one with the
    ** fewest refusals (a counter that is already high stays). */
    use = n;
    for (i = 0; i < n; i++) {
        if (tab[i].count != 0U && tab[i].asid == asid) {
            use = i;
            break;
        }
    }
    if (use == n) {
        use = 0;
        for (i = 1; i < n; i++) {
            if (tab[i].count < tab[use].count)
                use = i;
        }
        tab[use].asid  = asid;
        tab[use].count = 0U;
    }

    if (tab[use].count != 0xFFFFFFFFU)
        tab[use].count++;

    /* UFSD_BADSESS_FIRST times a power of two */
    if (tab[use].count % UFSD_BADSESS_FIRST != 0U)
        return 0;
    q = tab[use].count / UFSD_BADSESS_FIRST;
    return (q & (q - 1U)) == 0U ? tab[use].count : 0U;
}
