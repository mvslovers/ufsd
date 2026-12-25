/* UFSD#SVC.C - the SVC transport: the routine in CSA and its table slot
**
** Plan-2.0 step C.  Clients reach UFSD through one SVC, 238 unless the
** configuration says otherwise.  The routine (asm/ufsdsvc.asm, module
** UFSDSVC) is loaded into CSA once; this file puts the anchor address into
** its one word, takes the SVC table slot at the end of the start, and gives
** it back at the stop, in the ESTAE and at the reclaim of an orphan (that
** half, which UFSDCLNP links as well, is UFSD#SVR).
**
** A slot is "free" when its entry point is the invalid-SVC routine's, the
** one most of 200-255 share (not zero), and it asks for no lock.  The check
** is made at start and a slot that is not free is refused: the start is
** refused with it, rather than taking one another product holds
** (~/repos/mvs/.workspace/context/svc.md).  Only byte +4 is written
** (SVCTYPE3, APF off, because an unauthorized caller has to reach the
** routine); bytes +5 to +7 stay as found and come back from svc_saved.
**
** No writable static: UFSD is AC(1) (constraint 7).  Everything lives in
** the anchor.
*/

#include "ufsd.h"
#include <stddef.h>
#include <string.h>
#include <mvs/apf.h>
#include <mvs/link.h>
#include <mvs/storage.h>
#include <mvs/wto.h>
#include <ibm/mvs/cvt.h>
#include <ibm/mvs/ihascvt.h>

/* The routine and the C structures have to agree on every offset: each
** line below is one EQU of asm/ufsdsvc.asm.  A violation makes the array
** size negative, i.e. fails the build.  The module is a separate load
** module and can be stale against this one, so the anchor version is what
** the routine checks at run time. */
typedef char ufsd_svc_anc_ver[(offsetof(UFSD_ANCHOR, version) == 8) ? 1 : -1];
typedef char ufsd_svc_anc_flag[(offsetof(UFSD_ANCHOR, flags) == 12) ? 1 : -1];
typedef char ufsd_svc_anc_secb[(offsetof(UFSD_ANCHOR, server_ecb) == 16) ? 1 : -1];
typedef char ufsd_svc_anc_rqhd[(offsetof(UFSD_ANCHOR, req_head) == 20) ? 1 : -1];
typedef char ufsd_svc_anc_freec[(offsetof(UFSD_ANCHOR, free_count) == 32) ? 1 : -1];
typedef char ufsd_svc_anc_bufc[(offsetof(UFSD_ANCHOR, buf_count) == 44) ? 1 : -1];
typedef char ufsd_svc_anc_posts[(offsetof(UFSD_ANCHOR, stat_posts_saved) == 88) ? 1 : -1];
typedef char ufsd_svc_anc_sascb[(offsetof(UFSD_ANCHOR, server_ascb) == 120) ? 1 : -1];
typedef char ufsd_svc_anc_infl[(offsetof(UFSD_ANCHOR, inflight) == 128) ? 1 : -1];
typedef char ufsd_svc_anc_rqpl[(offsetof(UFSD_ANCHOR, req_pool) == 136) ? 1 : -1];
typedef char ufsd_svc_anc_bfpl[(offsetof(UFSD_ANCHOR, buf_pool) == 144) ? 1 : -1];
typedef char ufsd_svc_anc_vers[(UFSD_ANCHOR_VERSION == 3) ? 1 : -1];
typedef char ufsd_svc_req_next[(offsetof(UFSREQ, next) == 8) ? 1 : -1];
typedef char ufsd_svc_req_ecbp[(offsetof(UFSREQ, client_ecb_ptr) == 12) ? 1 : -1];
typedef char ufsd_svc_req_ascb[(offsetof(UFSREQ, client_ascb) == 16) ? 1 : -1];
typedef char ufsd_svc_req_func[(offsetof(UFSREQ, func) == 20) ? 1 : -1];
typedef char ufsd_svc_req_token[(offsetof(UFSREQ, session_token) == 24) ? 1 : -1];
typedef char ufsd_svc_req_asid[(offsetof(UFSREQ, client_asid) == 28) ? 1 : -1];
typedef char ufsd_svc_req_jobid[(offsetof(UFSREQ, client_jobid) == 32) ? 1 : -1];
typedef char ufsd_svc_req_rc[(offsetof(UFSREQ, rc) == 40) ? 1 : -1];
typedef char ufsd_svc_req_errno[(offsetof(UFSREQ, errno_val) == 44) ? 1 : -1];
typedef char ufsd_svc_req_dlen[(offsetof(UFSREQ, data_len) == 48) ? 1 : -1];
typedef char ufsd_svc_req_buf[(offsetof(UFSREQ, buf) == 52) ? 1 : -1];
typedef char ufsd_svc_req_data[(offsetof(UFSREQ, data) == 56) ? 1 : -1];
typedef char ufsd_svc_req_ecb[(offsetof(UFSREQ, ecb) == 312) ? 1 : -1];
typedef char ufsd_svc_req_state[(offsetof(UFSREQ, state) == 316) ? 1 : -1];
typedef char ufsd_svc_req_user[(offsetof(UFSREQ, client_user) == 320) ? 1 : -1];
typedef char ufsd_svc_req_cflg[(offsetof(UFSREQ, client_flags) == 328) ? 1 : -1];
typedef char ufsd_svc_req_rsv[(offsetof(UFSREQ, post_due) == 332) ? 1 : -1];
typedef char ufsd_svc_req_cfauth[(UFSREQ_CF_AUTH == 0x80000000U) ? 1 : -1];
typedef char ufsd_svc_req_size[(sizeof(UFSREQ) == 336) ? 1 : -1];
typedef char ufsd_svc_buf_data[(offsetof(UFSBUF, data) == 4) ? 1 : -1];
typedef char ufsd_svc_call_func[(offsetof(UFSCALL, func) == 4) ? 1 : -1];
typedef char ufsd_svc_call_token[(offsetof(UFSCALL, token) == 8) ? 1 : -1];
typedef char ufsd_svc_call_rc[(offsetof(UFSCALL, rc) == 12) ? 1 : -1];
typedef char ufsd_svc_call_dlen[(offsetof(UFSCALL, data_len) == 20) ? 1 : -1];
typedef char ufsd_svc_call_data[(offsetof(UFSCALL, data) == 24) ? 1 : -1];
typedef char ufsd_svc_call_bufp[(offsetof(UFSCALL, buf_ptr) == 280) ? 1 : -1];
typedef char ufsd_svc_call_size[(sizeof(UFSCALL) == 288) ? 1 : -1];
typedef char ufsd_svc_req_max[(UFSREQ_MAX_INLINE == 256) ? 1 : -1];
typedef char ufsd_svc_rc_noreq[(UFSD_RC_NOREQ == 4 && UFSD_RC_CORRUPT == 8 && UFSD_RC_INVALID == 20) ? 1 : -1];
typedef char ufsd_svc_func_open[(UFSREQ_SESS_OPEN == 0x10) ? 1 : -1];
typedef char ufsd_svc_func_rw[(UFSREQ_FREAD == 0x22 && UFSREQ_FWRITE == 0x23) ? 1 : -1];
typedef char ufsd_svc_state_s[(UFSREQ_S_PARKED == 1 && UFSREQ_S_DONE == 2) ? 1 : -1];
typedef char ufsd_svc_state_g[(UFSREQ_S_STOP == 3 && UFSREQ_S_ABANDONED == 4
                               && UFSREQ_S_ORPHANED == 5) ? 1 : -1];

static SVCTABLE *
svc_table(void)
{
    CVT  *cvt  = CVTPTR;
    SCVT *scvt = (SCVT *)cvt->cvtabend;

    return (SVCTABLE *)scvt->scvtsvct;
}

/* The entry point an unused slot carries: the one shared by the most of
** 200-255.  Not zero, and not a constant either: it is 00CCC8 on MVS/CE and
** 017068 on TK5, so a system this has never run on cannot be wrong about
** what "free" means. */
static void *
unused_ep(SVCTABLE *svct)
{
    void    *ep = svct->svcentry[255].svcepa;
    unsigned i, j, best = 0;

    for (i = 200; i <= 255; i++) {
        void    *e = svct->svcentry[i].svcepa;
        unsigned c = 0;

        for (j = 200; j <= 255; j++)
            if (svct->svcentry[j].svcepa == e)
                c++;
        if (c > best) {
            best = c;
            ep   = e;
        }
    }
    return ep;
}

/* ============================================================
** csa_copy
**
** UFSDSVC from STEPLIB into private storage, from there into CSA (subpool
** 241), and the private copy deleted.  Called in supervisor state, key 0.
** Returns the CSA copy and its size, or NULL.
**
** STEPLIB only: __load() with no DCB would search the link list as well,
** so a task without a STEPLIB loads nothing.
**
** The module is copied as it is, nothing is relocated: it holds no
** relocatable address constant and it is entered at offset 0, which
** tools/check-svc-mirror.py checks.  The entry point LOAD answers is
** therefore the start of the module.
** ============================================================ */
static void *
csa_copy(unsigned *size)
{
    void   *steplib = __steplb();
    void   *low;
    void   *lpa;

    if (!steplib) return NULL;
    *size = 0;
    low = __load(steplib, "UFSDSVC", size, NULL);
    if (!low) return NULL;

    lpa = *size ? getmain(*size, 241) : NULL;
    if (lpa) memcpy(lpa, low, *size);

    __delete("UFSDSVC");
    return lpa;
}

/* ============================================================
** ufsd_svc_load
**
** Load UFSDSVC into CSA (subpool 241, key 0, from STEPLIB) and put the
** anchor address into the word at its entry + 4: the only storage the
** routine is given, which it reads and never writes.  Not reachable yet:
** no SVC table entry points at it.
** ============================================================ */
int
ufsd_svc_load(UFSD_ANCHOR *anchor)
{
    unsigned char   savekey;
    void           *epa;
    unsigned        size;

    if (!anchor) return -1;

    if (__super(PSWKEY0, &savekey)) {
        wtof("UFSD026E CANNOT ENTER SUPERVISOR FOR SVC LOAD");
        return -1;
    }

    epa = csa_copy(&size);
    if (!epa) {
        __prob(savekey, NULL);
        wtof("UFSD027E CANNOT LOAD UFSDSVC INTO CSA, RC=4");
        return -1;
    }

    *(void **)((char *)epa + 4) = anchor;

    anchor->svc_lpa  = epa;
    anchor->svc_size = size;
    anchor->svc_epa  = epa;

    __prob(savekey, NULL);
    return 0;
}

/* ============================================================
** ufsd_svc_take
**
** Reserve SVC table slot n for the routine.  Returns 0 when it is ours,
** -1 when it was refused (message issued).  The old entry is saved before
** anything is written, and svc_taken is set before the write: an abend
** between the flag and the write makes the ESTAE put back the bytes that
** are already there, which costs nothing, while an abend between the write
** and the flag would leave the entry taken with nobody owning the restore.
** ============================================================ */
int
ufsd_svc_take(UFSD_ANCHOR *anchor, unsigned n)
{
    unsigned char   savekey;
    SVCTABLE       *svct;
    SVCENTRY       *slot;
    void           *free_ep;
    unsigned        found0, found1;

    if (!anchor || !anchor->svc_epa) return -1;
    if (n < 200U || n > 255U) {
        wtof("UFSD172E SVC %u IS NOT IN 200-255 -- NOT STARTING", n);
        return -1;
    }

    if (__super(PSWKEY0, &savekey)) {
        wtof("UFSD173E CANNOT ENTER SUPERVISOR STATE FOR THE SVC TABLE");
        return -1;
    }

    svct    = svc_table();
    slot    = &svct->svcentry[n];
    free_ep = unused_ep(svct);
    memcpy(&found0, slot, 4);
    memcpy(&found1, (char *)slot + 4, 4);

    /* "Free" is the modal entry point AND no lock request: the first-level
    ** handler takes the locks named at +6 before it enters the routine,
    ** and the routine is written for a type 3 entry that holds none. */
    if (slot->svcepa != free_ep || slot->svclock != 0) {
        __prob(savekey, NULL);
        wtof("UFSD168E SVC %u NOT FREE (EP %08X LOCK %02X, UNUSED EP %08X)"
             " -- NOT STARTING", n, found0, (unsigned)slot->svclock,
             (unsigned)free_ep);
        return -1;
    }

    memcpy(anchor->svc_saved, slot, 8);
    anchor->svc_slot  = slot;
    anchor->svc_no    = n;
    anchor->svc_taken = 1;
    /* the type first, then the entry point: no interrupt sees the new
    ** entry point under the old type */
    *((unsigned char *)slot + 4) = 0xC0;           /* type 3, APF off */
    slot->svcepa = anchor->svc_epa;

    __prob(savekey, NULL);
    wtof("UFSD167I SVC %u TAKEN, ENTRY WAS %08X %08X, ROUTINE AT %08X",
         n, found0, found1, (unsigned)anchor->svc_epa);
    return 0;
}

/* ============================================================
** ufsd_svc_unload
** ============================================================ */
void
ufsd_svc_unload(UFSD_ANCHOR *anchor)
{
    unsigned char savekey;

    if (!anchor || !anchor->svc_lpa) return;
    if (__super(PSWKEY0, &savekey)) return;

    freemain(anchor->svc_lpa);
    anchor->svc_lpa  = NULL;
    anchor->svc_epa  = NULL;
    anchor->svc_size = 0;

    __prob(savekey, NULL);
}
