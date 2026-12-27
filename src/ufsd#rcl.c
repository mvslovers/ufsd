/* UFSD#RCL.C - Orphaned Predecessor Reclaim (issue #49)
**
** Shared teardown for a UFSD instance that terminated without freeing
** its CSA footprint.  After an abend the ESTAE path deliberately frees
** nothing (see ufsd.c): the SSCT stays chained, the SVC routine module
** and the pools stay in CSA.  (The SVC slot itself is given back by the
** ESTAE; a server that never got that far -- FORCE -- left it taken, and
** the reclaim gives it back.)  Both callers run the same MVS-verified
** sequence (originally in ufsdclnp.c, moved here):
**
**   UFSD startup   main() reclaims BEFORE registering, so after /C a
**                  plain /S UFSD suffices: no second SSCT chained, no
**                  CSA leak.  force=0.
**   UFSDCLNP       standalone emergency utility.  force=1.
**
** Liveness (#53, #577).  Neither caller may tear down what a UFSD is still
** using: a running one, or one that is stopping.  Two anchor flags open the
** question.  UFSD_ANCHOR_ACTIVE is set while the server serves; every path
** out of a UFSD instance clears it, so a SET flag means either a live
** server or one that died before even its ESTAE ran (FORCE).  A normal stop
** clears it first and then goes on closing disks, draining and freeing: in
** the same store it sets UFSD_ANCHOR_QUIESCE, and takes it off again only
** when it keeps the CSA and is through with it.  The ESTAE does not set it,
** and takes it off when a stop is cancelled or abends (#604).
** With either flag the anchor's server_ascb answers --
** ufsd_server_state() looks that ASCB up in the ASVT:
**
**   neither flag                       both callers reclaim
**   a flag + ASCB assigned    LIVE     both callers refuse
**   a flag + ASCB not found   DEAD     both callers reclaim
**   a flag + ASCB is our own  DEAD     both callers reclaim
**   a flag + no ASCB to check UNKNOWN  force reclaims, startup refuses
**
** With neither flag the ASCB is not asked: after an abend the old address
** space may still be ending, and its ASCB block may have gone to another.
**
** `force` therefore no longer skips the liveness check -- it skips only
** the undecidable case.  A running server is off limits to UFSDCLNP as
** well; stop it first, and let the stop end.  Every error the scan can
** make lands on the safe side: SQA address reuse can make a dead server
** look LIVE (cleanup is refused, nothing is lost but convenience), while
** calling a live server DEAD -- the one that frees CSA under live clients
** -- would take an assigned ASVT entry that does not hold its own ASCB.
**
** Quiescing (#39): clear UFSD_ANCHOR_ACTIVE, wake the callers parked in the
** SVC routine and, when somebody was in the routine (#451), DRAIN
** anchor->inflight to zero -- keeping the eye
** catcher and the routine module present -- so a caller still parked
** in UFSDSVC is told the server is gone and leaves the module before we
** free it.  Freeing the routine out from under a parked caller is an
** S0C4 in that caller's address space (see issue #39); the drain
** closes that window.  Only then is the SVC slot given back.
**
** As long as the slot names the routine, a program can still enter it.  So
** when the reclaim gave the slot back itself, it lets the settle time pass
** once more before it frees anything and reads the count again (#520).
**
** The drain is best-effort: a count still standing after the ceiling is almost
** certainly leaked (a caller that faulted or whose AS was cancelled
** while in-flight never runs its decrement), so we warn and free anyway
** -- the alternative is stranding the CSA until an IPL.
*/

#include "ufsd.h"
#include "ufsdasv.h"
#include <stdint.h>
#include <string.h>
#include <mvs/apf.h>
#include <mvs/storage.h>
#include <mvs/xmem.h>
#include <mvs/wto.h>
#include <ibm/mvs/cvt.h>
#include <ibm/mvs/ihaasvt.h>

/* Drain tuning -- see ufsd.c ufsd_drain().  A woken caller leaves the
** routine at once, so the ceiling is a safety net: a count still standing
** after it is leaked and the CSA is freed anyway. */
#define UFSD_RCL_DRAIN_POLL    10U   /* 0.10 s per poll                    */
#define UFSD_RCL_DRAIN_MAX    120U   /* 120 * 0.10 s = 12.00 s ceiling     */
#define UFSD_RCL_DRAIN_SETTLE  20U   /* 0.20 s after inflight reaches zero */

/* Block for `hsec` hundredths on a private stack ECB nobody posts -- the
** interval timer wakes us.  Same primitive as ufsd_pause() in ufsd.c. */
static void
ufsd_rcl_pause(unsigned hsec)
{
    ECB local = 0;
    ecb_timed_wait(&local, hsec, 0);
}

/* Poll anchor->inflight to zero.  Returns 1 if it drained, 0 on ceiling.
** Runs in problem state: inflight is in CSA without fetch-protection and
** another address space decrements it (volatile: reload every poll).  Each
** poll wakes first, in a key-0 window of its own: it picks up what waits
** for a POST still on its way.  A caller that parks after the flag was
** cleared takes itself back in the routine (ufsd#492). */
static int
ufsd_rcl_drain(UFSD_ANCHOR *anchor)
{
    volatile unsigned *inflight = &anchor->inflight;
    unsigned           n;
    unsigned char      key;

    for (n = 0; n < UFSD_RCL_DRAIN_MAX; n++) {
        if (!__super(PSWKEY0, &key)) {
            ufsd_svc_wake(anchor);
            __prob(key, NULL);
        }
        if (*inflight == 0) {
            ufsd_rcl_pause(UFSD_RCL_DRAIN_SETTLE);
            return (*inflight == 0);      /* re-check: catch a racing exit */
        }
        ufsd_rcl_pause(UFSD_RCL_DRAIN_POLL);
    }
    return 0;
}

/* The drain of the reclaim: a count still standing after the ceiling is
** reported and taken as leaked.  Returns what ufsd_rcl_drain() returns. */
static int
ufsd_rcl_drain_or_warn(UFSD_ANCHOR *anchor)
{
    if (ufsd_rcl_drain(anchor))
        return 1;
    wtof("UFSD152W RECLAIM: %u CLIENT(S) STILL IN FLIGHT AFTER "
         "DRAIN -- ASSUMING LEAKED, FREEING", anchor->inflight);
    return 0;
}

/* The CVT, from page 0.  A host test names its own before it includes this
** file. */
#ifndef UFSD_PSA_CVT
#define UFSD_PSA_CVT()  (*(CVT **)16)
#endif

/* Is the address space that owns this anchor still there?  Problem
** state: the CVT and the ASVT are fetch-accessible, and this runs
** before the key-0 window the teardown needs (same as
** ufsd_sess_cleanup(), ufsd#ses.c).
**
** server_ascb == NULL cannot happen for an anchor reached through a
** registered SSCT -- startup stores the ASCB before ufsd_ssct_init() --
** but it is reported UNKNOWN rather than DEAD anyway: "I could not
** check" must never be answered with "go ahead and free the CSA".
**
** Our own ASCB is excluded first, and that exclusion is not a corner
** case: an ASCB block returns to SQA at memterm, and the address space
** created next -- typically the very restart that is reclaiming here --
** can be handed the same block back.  Without the exclusion a FORCEd
** predecessor would find its own recycled ASCB in the ASVT, call itself
** live, and refuse both the start and the cleanup with no way out but
** an IPL.  It cannot produce a false DEAD either: two address spaces
** that are live at the same time never share one ASCB address, so a
** genuinely running predecessor can never match the caller.
**
** Not static: the branches below are the half of the guard that no
** host test can reach, so TSTUFSRC calls this directly on the target
** with a hand-built anchor (test/mvs/tstufsrc.c). */
int
ufsd_server_state(UFSD_ANCHOR *anchor)
{
    CVT  *cvt;
    ASVT *asvt;

    if (!anchor->server_ascb)
        return UFSD_SRV_UNKNOWN;

    /* __ascb(0) is a PSAAOLD fetch (libc370 @@ascb.c) -- page 0, the
    ** same page as the CVT pointer below, so no key-0 window. */
    if (anchor->server_ascb == __ascb(0))
        return UFSD_SRV_DEAD;             /* inherited, not inhabited */

    cvt = UFSD_PSA_CVT();
    if (!cvt)
        return UFSD_SRV_UNKNOWN;

    asvt = (ASVT *)cvt->cvtasvt;
    if (!asvt || asvt->asvtmaxu == 0U)
        return UFSD_SRV_UNKNOWN;

    if (ufsd_ascb_in_asvt((const unsigned *)&asvt->asvtenty[0],
                          asvt->asvtmaxu,
                          (unsigned)(uintptr_t)anchor->server_ascb))
        return UFSD_SRV_LIVE;

    return UFSD_SRV_DEAD;
}

/* ============================================================
** ufsd_reclaim
**
** Find a registered UFSD_SSNAME SSCT and reclaim it: quiesce, drain,
** deregister, free all CSA.  Caller must be APF authorized and
** in a normal task environment (timed WAITs; not under RTM).
**
** Returns UFSD_RECLAIM_NONE / _DONE / _ACTIVE / _FAIL.
** ============================================================ */
int
ufsd_reclaim(int force)
{
    SSCT           *ssct;
    UFSD_ANCHOR    *anchor;
    unsigned char   savekey;
    int             anchor_ok;
    unsigned        woken = 0;
    unsigned        busy  = 0;
    int             drained = 1;

    ssct = ssct_find(UFSD_SSNAME);
    if (!ssct)
        return UFSD_RECLAIM_NONE;

    anchor    = (UFSD_ANCHOR *)ssct->ssctsuse;
    anchor_ok = (anchor && memcmp(anchor->eye, "UFSDANCR", 8) == 0
                 && anchor->version >= 3U);

    /* Liveness gate (#53, #577).  An SSCT whose anchor never carried the
    ** eye catcher cannot be a live server -- reclaim it.  Otherwise ACTIVE
    ** (running) or QUIESCE (stopping) opens the question and the ASCB
    ** answers it; see the table in the file header.  A refusal states here
    ** what was found; what follows from it ("not starting" / "cleanup
    ** suppressed") is the caller's message. */
    if (anchor_ok
        && (anchor->flags & (UFSD_ANCHOR_ACTIVE | UFSD_ANCHOR_QUIESCE))) {
        switch (ufsd_server_state(anchor)) {
        case UFSD_SRV_LIVE:
            if (anchor->flags & UFSD_ANCHOR_QUIESCE) {
                wtof("UFSD189W RECLAIM: UFSD IS STOPPING -- WAIT FOR "
                     "UFSD099I");
                return UFSD_RECLAIM_ACTIVE;
            }
            wtof("UFSD155W RECLAIM: UFSD IS ACTIVE IN ASCB %08X -- "
                 "NOT RECLAIMED (VERIFY WITH D A,L)",
                 (unsigned)(uintptr_t)anchor->server_ascb);
            return UFSD_RECLAIM_ACTIVE;

        case UFSD_SRV_UNKNOWN:
            if (!force) {
                wtof("UFSD156W RECLAIM: ANCHOR FLAGGED ACTIVE AND THE "
                     "SERVER ASCB CANNOT BE CHECKED -- NOT RECLAIMED");
                return UFSD_RECLAIM_ACTIVE;
            }
            break;                        /* force: reclaim anyway */

        default:                          /* UFSD_SRV_DEAD */
            break;                        /* orphan after FORCE    */
        }
    }

    /* A stop can have unchained the SSCT and freed the anchor after the eye
    ** catcher was read: the flags then read as off, and the ASCB was not
    ** asked.  The stop unchains the SSCT before it frees anything, so a
    ** second look comes before the first write (#604). */
    if (ssct_find(UFSD_SSNAME) != ssct)
        return UFSD_RECLAIM_NONE;

    /* --- Step 1: close the door and wake the parked callers ---
    ** Clear UFSD_ANCHOR_ACTIVE so the routine turns every new caller away,
    ** and tell the callers already parked there is no answer.  Keep the eye
    ** catcher and the routine module present: the routine decrements
    ** inflight on the way out, so clearing the eye now would strand the
    ** counter and defeat the drain in step 2. */
    if (__super(PSWKEY0, &savekey)) {
        wtof("UFSD143E RECLAIM: CANNOT ENTER SUPERVISOR STATE");
        return UFSD_RECLAIM_FAIL;
    }
    if (anchor_ok) {
        anchor->flags &= ~UFSD_ANCHOR_ACTIVE;
        /* read before the wake: it takes counts off itself (ABANDONED,
        ** ORPHANED) and does not report them in woken */
        busy  = anchor->inflight;
        woken = ufsd_svc_wake(anchor);
    }
    __prob(savekey, NULL);
    if (woken)
        wtof("UFSD171I %u CALLER(S) WAITING FOR AN ANSWER WERE TOLD UFSD "
             "IS GONE", woken);

    /* --- Step 2: drain in-flight callers out of the routine (problem
    ** state) --- a woken caller leaves at once, decrementing inflight on
    ** the way out.  A caller is counted out before it has left the module,
    ** so whenever somebody was in the routine the drain and its settle
    ** run, also with the count already zero (ufsd#451).  Best-effort: a
    ** count still standing after the ceiling is treated as leaked and freed
    ** anyway (see file header). */
    if (anchor_ok && (busy || woken || anchor->inflight))
        drained = ufsd_rcl_drain_or_warn(anchor);

    /* --- Step 3: give the SVC slot back if the dead server still held it
    ** (the ESTAE does it for an abend; a FORCE does not run the ESTAE).
    ** Only the entry that names the routine of this anchor is touched. */
    if (anchor_ok && anchor->svc_taken) {
        unsigned n = anchor->svc_no;
        int      given = ufsd_svc_restore(anchor);

        if (given < 0) {
            /* Freeing the routine under a slot that still names it would
            ** leave the SVC pointing into free CSA. */
            wtof("UFSD143E RECLAIM: CANNOT ENTER SUPERVISOR STATE");
            return UFSD_RECLAIM_FAIL;
        }
        if (given > 0) {
            wtof("UFSD144I RECLAIM: SVC %u GIVEN BACK", n);

            /* Nobody can enter from here on.  One that came in after the
            ** drain of step 2 is turned away (ACTIVE is off) but may still
            ** be in the module, and one that has left again shows in neither
            ** busy nor woken: the settle time passes whatever those said,
            ** and the count is read again (#520).  A drain that ran into its
            ** ceiling is not run a second time, its count is taken as leaked
            ** already.  Time, not proof: internals/svc-transport.md. */
            ufsd_rcl_pause(UFSD_RCL_DRAIN_SETTLE);
            if (drained && *(volatile unsigned *)&anchor->inflight)
                (void)ufsd_rcl_drain_or_warn(anchor);
        } else {
            wtof("UFSD175W RECLAIM: SVC %u NOT GIVEN BACK (THE ENTRY IS "
                 "NOT THE ROUTINE OF THIS ANCHOR)", n);
        }
    }

    /* --- Step 4: tear down under key-0 -- deregister the SSCT, unload the
    ** SVC routine module, release the pools, then the anchor.
    ** Order matters: the module references the pool blocks, so it goes
    ** first; the anchor goes last. */
    if (__super(PSWKEY0, &savekey)) {
        wtof("UFSD143E RECLAIM: CANNOT ENTER SUPERVISOR STATE");
        return UFSD_RECLAIM_FAIL;
    }

    /* Freed only if it was still in the chain: a stop that ended between
    ** ssct_find() above and here has removed and freed it (#577). */
    if (!ssct_remove(ssct))
        ssct_free(ssct);
    wtof("UFSD145I RECLAIM: SSCT DEREGISTERED");

    if (anchor_ok) {
        /* Free the UFSDSVC CSA load module */
        if (anchor->svc_lpa) {
            freemain(anchor->svc_lpa);
            anchor->svc_lpa = NULL;
            wtof("UFSD146I RECLAIM: SVC ROUTINE MODULE FREED");
        }

        /* Free trace ring buffer */
        if (anchor->trace_buf) {
            freemain(anchor->trace_buf);
            anchor->trace_buf = NULL;
        }

        /* Free 4K buffer pool (contiguous allocation) */
        if (anchor->buf_pool_base) {
            freemain(anchor->buf_pool_base);
            anchor->buf_pool_base = NULL;
        }

        /* Free request pool (contiguous allocation) */
        if (anchor->req_pool_base) {
            freemain(anchor->req_pool_base);
            anchor->req_pool_base = NULL;
        }

        wtof("UFSD147I RECLAIM: CSA POOLS FREED");

        /* Invalidate the eye catcher BEFORE the FREEMAIN so a client still
        ** in the drain settle window bails on eye-mismatch instead of
        ** trusting a live-looking anchor.  Anchor goes last. */
        memset(anchor->eye, 0, sizeof(anchor->eye));
        freemain(anchor);
        wtof("UFSD148I RECLAIM: ANCHOR FREED");
    } else if (anchor) {
        wtof("UFSD153W RECLAIM: ANCHOR EYE MISMATCH AT %08X",
             (unsigned)(uintptr_t)anchor);
    } else {
        wtof("UFSD154I RECLAIM: NO ANCHOR (SSCTSUSE=NULL)");
    }

    __prob(savekey, NULL);

    return UFSD_RECLAIM_DONE;
}
