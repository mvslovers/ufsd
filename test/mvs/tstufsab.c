/* TSTUFSAB.C - make the running UFSD abend, from a client (MVS, destructive)
**
** Used by test/stc/svcslot.sh to measure that the SVC slot is given back
** when the SERVER abends, not only when it is stopped or cancelled.  There
** is no operator command that abends UFSD, and none should be built for a
** test, so this program does what a corrupted CSA would do: it authorizes
** itself (SVC 244 through libc370, as the server does), overwrites the
** pointer to the session table in the anchor with an address nobody
** can read, and asks for a file open.  The server meets the bad pointer in
** its own task while it serves that request and abends; the ESTAE gives the
** slot back first.
**
** The request that was in service when the server abended is the one this
** program is parked on, so the program also shows that the ESTAE wakes it:
** the SVC returns UFSD_RC_CORRUPT ("UFSD is going away") and the job ends
** with return code 0.
**
** PARM='ORPHAN' is the other half: the state a server leaves behind when its
** address space goes WITHOUT running its ESTAE (this system has no FORCE, and
** an abend with no SDWA cannot be provoked): the anchor and the routine still
** in CSA, the SSCT still chained, ACTIVE still set, and the SVC slot still
** ours.  It is made from a UFSD that was cancelled -- the ESTAE gave the slot
** back, this takes it again by hand -- so the reclaim at the next start has
** something to give back.  It writes to the SVC table and the anchor, and is
** only for the container.
**
** PARM='UNHOOK' changes the SVC entry under a running UFSD, as another
** program would that takes the slot over: the entry gets back the eight bytes
** UFSD found in it, so it no longer names the routine.  The ESTAE must then
** say that it did not give the slot back (UFSD097W), and the next start's
** reclaim UFSD175W.  What is written is what the slot held before UFSD, so
** the container is left as it was.
**
** PARM='DELAY n' is a client that holds up the drain of a stop
** (test/stc/stopguard.sh): it counts itself into the calls in flight, waits
** for the stop to close the door, lets n seconds pass and counts itself out
** again.  A woken caller leaves the routine at once, so no real call can be
** made to stay that long on purpose.  With n over the 10 s of the drain the
** stop keeps the CSA (UFSD098W).  It counts itself out only while ACTIVE is
** off: by then a new server may have its anchor at the same address, and a
** count taken off that one would run it below zero.
**
** PARM='IDLE n' does nothing for n seconds and first says which ASCB it runs
** in: started as a task, it is the address space that takes over the ASCB
** block of a UFSD that was cancelled (test/stc/stopguard.sh).  It needs no
** UFSD and no authorization.
**
** Without PARM='KILL', 'ORPHAN', 'UNHOOK', 'DELAY' or 'IDLE' it does nothing, so a plain
** `mbt test --mvs` never takes the server down.  PARM='KILL aaaaaa' names
** the address (hex) the pointer is set to.  Without one the program looks for
** it: the first run of pages above the anchor, 64 KB long, that this
** unauthorized task cannot even read.  That is storage nobody mapped in the
** common area, which the server cannot read either (where CSA ends depends on
** what was loaded before).
*/

#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mvs/apf.h>
#include <mvs/recovery.h>
#include <mvs/subsys.h>
#include <mvs/xmem.h>
#include <s370/atomic.h>
#include <mvs/wto.h>
#include <ibm/mvs/ihascvt.h>

#include "ufsd.h"

static void __attribute__((noinline))
svc_issue(void *plist, unsigned n, unsigned *out)
{
    __asm__ __volatile__(
        "         LR    1,%1\n"
        "         LR    6,%2\n"
        "         EX    6,TABSV0\n"
        "         B     TABSVX\n"
        "TABSV0   SVC   0\n"
        "TABSVX   ST    15,0(,%0)\n"
        :
        : "r"(out), "r"(plist), "r"(n)
        : "0", "1", "6", "15", "memory");
}

/* try() runs this: a fetch of the byte at *where */
static unsigned g_where;

static int
probe(void *unused)
{
    volatile const char *p = (volatile const char *)g_where;
    char                 c = *p;

    (void)unused;
    (void)c;
    return 0;
}

/* The first page above `from` that starts a run of 16 pages, none of which
** can be read; 0 when there is none below 16 MB. */
static unsigned
find_hole(unsigned from)
{
    unsigned addr = (from & ~0xFFFU) + 0x1000U;
    unsigned run  = 0, start = 0;

    for (; addr < 0x00FFF000U; addr += 0x1000U) {
        g_where = addr;
        if (try(probe, NULL) == 0x000C4000) {
            if (run == 0) start = addr;
            if (++run == 16U) return start;
        } else {
            run = 0;
        }
    }
    return 0;
}

/* ORPHAN: take the slot again, by hand, in a UFSD that was cancelled */
static int
orphan(const char *prog)
{
    SSCT          *ssct = ssct_find(UFSD_SSNAME);
    UFSD_ANCHOR   *a    = ssct ? (UFSD_ANCHOR *)ssct->ssctsuse : NULL;
    unsigned char  savekey;
    SVCENTRY      *slot;
    int            rc;

    if (!a || memcmp(a->eye, "UFSDANCR", 8) != 0 || a->svc_taken
        || !a->svc_slot || !a->svc_epa) {
        printf("TSTUFSAB ORPHAN: there is no cancelled UFSD with a retained anchor\n");
        return 8;
    }
    rc = clib_apf_setup(prog);
    if (rc || __super(PSWKEY0, &savekey)) {
        printf("TSTUFSAB ORPHAN: cannot authorize (RC %d)\n", rc);
        return 8;
    }
    slot = (SVCENTRY *)a->svc_slot;
    slot->svcepa = a->svc_epa;
    *((unsigned char *)slot + 4) = 0xC0;
    a->svc_taken = 1;
    a->flags    |= UFSD_ANCHOR_ACTIVE;
    __prob(savekey, NULL);
    printf("TSTUFSAB ORPHAN: SVC %u is the routine's again (%08X), ACTIVE is set, "
           "the server is gone\n", a->svc_no, (unsigned)a->svc_epa);
    return 0;
}

/* UNHOOK: the entry of a running UFSD stops naming its routine */
static int
unhook(const char *prog)
{
    SSCT          *ssct = ssct_find(UFSD_SSNAME);
    UFSD_ANCHOR   *a    = ssct ? (UFSD_ANCHOR *)ssct->ssctsuse : NULL;
    unsigned char  savekey;
    int            rc;

    if (!a || memcmp(a->eye, "UFSDANCR", 8) != 0 || !a->svc_taken
        || !a->svc_slot) {
        printf("TSTUFSAB UNHOOK: UFSD is not there\n");
        return 8;
    }
    rc = clib_apf_setup(prog);
    if (rc || __super(PSWKEY0, &savekey)) {
        printf("TSTUFSAB UNHOOK: cannot authorize (RC %d)\n", rc);
        return 8;
    }
    memcpy(a->svc_slot, a->svc_saved, 8);
    __prob(savekey, NULL);
    printf("TSTUFSAB UNHOOK: SVC %u no longer names the routine of UFSD\n",
           a->svc_no);
    return 0;
}

/* DELAY: be one call in flight until `seconds` after the stop has begun */
static int
delay(const char *prog, unsigned seconds)
{
    SSCT          *ssct = ssct_find(UFSD_SSNAME);
    UFSD_ANCHOR   *a    = ssct ? (UFSD_ANCHOR *)ssct->ssctsuse : NULL;
    volatile unsigned *flags;
    unsigned char  savekey;
    unsigned       i;
    int            rc, counted = 0;

    if (!a || memcmp(a->eye, "UFSDANCR", 8) != 0
        || !(a->flags & UFSD_ANCHOR_ACTIVE)) {
        printf("TSTUFSAB DELAY: UFSD is not there\n");
        return 8;
    }
    rc = clib_apf_setup(prog);
    if (rc || __super(PSWKEY0, &savekey)) {
        printf("TSTUFSAB DELAY: cannot authorize (RC %d)\n", rc);
        return 8;
    }
    __uinc(&a->inflight);
    __prob(savekey, NULL);
    wtof("TSTUFSAB DELAY ARMED, %u S, SERVER ASCB %08X", seconds,
         (unsigned)a->server_ascb);

    flags = (volatile unsigned *)&a->flags;
    for (i = 0; i < 600U && (*flags & UFSD_ANCHOR_ACTIVE); i++)
        sleep(1);
    sleep(seconds);

    if (__super(PSWKEY0, &savekey) == 0) {
        if (memcmp(a->eye, "UFSDANCR", 8) == 0
            && !(a->flags & UFSD_ANCHOR_ACTIVE)) {
            __udec(&a->inflight);
            counted = 1;
        }
        __prob(savekey, NULL);
    }
    wtof("TSTUFSAB DELAY RELEASED, %s",
         counted ? "COUNTED OUT" : "ITS ANCHOR IS GONE");
    return 0;
}

/* IDLE: occupy an ASCB block and say which one */
static int
idle(unsigned seconds)
{
    wtof("TSTUFSAB IDLE IN ASCB %08X", (unsigned)__ascb(0));
    sleep(seconds);
    return 0;
}

int
main(int argc, char **argv)
{
    SSCT        *ssct;
    UFSD_ANCHOR *a;
    UFSCALL      u;
    unsigned     r15 = 0xDEADBEEFU, token;
    unsigned     bad;
    unsigned char savekey;
    int          rc;

    if (argc >= 2 && strcmp(argv[1], "ORPHAN") == 0)
        return orphan(argv[0]);
    if (argc >= 2 && strcmp(argv[1], "UNHOOK") == 0)
        return unhook(argv[0]);
    if (argc >= 3 && strcmp(argv[1], "DELAY") == 0)
        return delay(argv[0], (unsigned)strtoul(argv[2], NULL, 10));
    if (argc >= 3 && strcmp(argv[1], "IDLE") == 0)
        return idle((unsigned)strtoul(argv[2], NULL, 10));

    if (argc < 2 || strcmp(argv[1], "KILL") != 0) {
        printf("TSTUFSAB: needs PARM='KILL' (abends the running UFSD), "
               "'ORPHAN' or 'UNHOOK'. See test/stc/svcslot.sh.\n");
        CHECK(1, "nothing done without a PARM");
        return mbt_test_summary("TSTUFSAB");
    }

    ssct = ssct_find(UFSD_SSNAME);
    a = ssct ? (UFSD_ANCHOR *)ssct->ssctsuse : NULL;
    if (!a || memcmp(a->eye, "UFSDANCR", 8) != 0 || !a->svc_taken) {
        printf("TSTUFSAB: UFSD is not there\n");
        return 8;
    }

    if (argc > 2) {
        bad = (unsigned)strtoul(argv[2], NULL, 16);
    } else {
        bad = find_hole((unsigned)a);
        if (bad == 0) {
            printf("TSTUFSAB: no unmapped storage found above the anchor\n");
            return 8;
        }
    }

    /* a session, through the SVC, as any client */
    memset(&u, 0, sizeof u);
    memcpy(u.eye, UFSCALL_EYE, 4);
    u.func = UFSREQ_SESS_OPEN;
    svc_issue(&u, a->svc_no, &r15);
    if (r15 != 0 || u.rc != UFSD_RC_OK || u.data_len != 4U) {
        printf("TSTUFSAB: no session (R15 %u, rc %d)\n", r15, u.rc);
        return 8;
    }
    token = *(unsigned *)u.data;

    rc = clib_apf_setup(argv[0]);
    if (rc) {
        printf("TSTUFSAB: cannot authorize (RC %d)\n", rc);
        return 8;
    }
    if (__super(PSWKEY0, &savekey)) {
        printf("TSTUFSAB: no supervisor state\n");
        return 8;
    }
    a->sessions = (UFSD_SESSION *)bad;            /* what a stray store would do */
    __prob(savekey, NULL);
    printf("TSTUFSAB: the session table pointer is now %08X; FOPEN follows\n",
           (unsigned)a->sessions);

    memset(&u, 0, sizeof u);
    memcpy(u.eye, UFSCALL_EYE, 4);
    u.func  = UFSREQ_FOPEN;
    u.token = token;
    *(unsigned *)u.data = UFSD_OPEN_READ;
    strcpy(u.data + 4, "/tmp/NOSUCH");
    u.data_len = 4U + 12U;
    r15 = 0xDEADBEEFU;
    svc_issue(&u, a->svc_no, &r15);

    printf("TSTUFSAB: the call returned, R15=%u rc=%d\n", r15, u.rc);
    CHECK_EQ((int)r15, UFSD_RC_CORRUPT,
             "the caller parked on the request in service is told UFSD is going away");
    return mbt_test_summary("TSTUFSAB");
}
