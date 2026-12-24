/* UFSD#CAL.C - is the caller's address space still there?
**
** The one place the SVC transport reads the CVT and the ASVT.  Kept apart
** from UFSD#SVR so that file is portable and host-tested.
**
** No writable static: UFSD and UFSDCLNP are AC(1) (constraint 7).
*/

#include <stdint.h>
#include "ufsd.h"
#include "ufsdasv.h"
#include <ibm/mvs/cvt.h>
#include <ibm/mvs/ihaasvt.h>

/* ============================================================
** ufsd_client_alive
**
** Is the address space of the caller parked on this request still there?
** Pointer identity against the ASVT, nothing read from the ASCB itself
** (ufsd_ascb_in_asvt).  A POST names an ASCB, and one that ended may be
** somebody else's by now, so the server posts only where this says yes.
** Problem state is enough: the CVT and the ASVT are fetchable.
** ============================================================ */
int
ufsd_client_alive(const UFSREQ *req)
{
    CVT  *cvt;
    ASVT *asvt;

    if (!req || !req->client_ascb) return 0;
    cvt = *(CVT **)16;
    if (!cvt) return 0;
    asvt = (ASVT *)cvt->cvtasvt;
    if (!asvt || asvt->asvtmaxu == 0U) return 0;
    return ufsd_ascb_in_asvt((const unsigned *)&asvt->asvtenty[0],
                             asvt->asvtmaxu,
                             (unsigned)(uintptr_t)req->client_ascb);
}

