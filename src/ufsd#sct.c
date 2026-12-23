/* UFSD#SCT.C - Subsystem Control Table Registration
**
** AP-1b: Allocate an SSCT in CSA, install it in the JESCT chain.
**
** Since the SVC transport (plan-2.0 step C) it is a directory and nothing
** else: it has no SSVT, so nothing can be routed through it and no IEFSSREQ
** is ever answered by it.  A client finds the anchor -- and with it the SVC
** number -- by the name UFSD_SSNAME, and the next start finds an orphan of
** this one by it.
*/

#include "ufsd.h"
#include <stdio.h>
#include <mvs/apf.h>
#include <mvs/storage.h>
#include <mvs/wto.h>

/* ============================================================
** ufsd_ssct_init
**
** Allocate the SSCT in CSA, chain it into JESCT, and store the pointer
** in the anchor for later cleanup.
**
** ssctsuse is set to the anchor address so a client, the next start and
** UFSDCLNP can recover the anchor from the name.
**
** Returns 0 on success, -1 on failure (WTO issued on error).
** ============================================================ */
int
ufsd_ssct_init(UFSD_ANCHOR *anchor)
{
    unsigned char   savekey;
    SSCT           *ssct;
    int             rc;

    if (__super(PSWKEY0, &savekey)) {
        wtof("UFSD091E CANNOT ENTER SUPERVISOR STATE FOR SSCT INIT");
        return -1;
    }

    ssct = ssct_new(UFSD_SSNAME, NULL, (void *)anchor);
    if (!ssct) {
        __prob(savekey, NULL);
        wtof("UFSD094E CANNOT ALLOCATE SSCT");
        return -1;
    }

    rc = ssct_install(ssct, NULL);
    if (rc) {
        ssct_free(ssct);
        __prob(savekey, NULL);
        wtof("UFSD025E CANNOT INSTALL SSCT, RC=%d", rc);
        return -1;
    }

    anchor->ssct = ssct;

    __prob(savekey, NULL);
    return 0;
}

/* ============================================================
** ufsd_ssct_free
**
** Remove the SSCT from the JESCT chain and free it.
** Nulls the anchor fields so double-free is safe.
** ============================================================ */
void
ufsd_ssct_free(UFSD_ANCHOR *anchor)
{
    unsigned char savekey;

    if (!anchor || !anchor->ssct) return;
    if (__super(PSWKEY0, &savekey)) return;

    ssct_remove(anchor->ssct);
    ssct_free(anchor->ssct);

    anchor->ssct = NULL;

    __prob(savekey, NULL);
}
