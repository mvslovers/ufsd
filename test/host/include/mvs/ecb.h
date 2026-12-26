/* Host stand-in for libc370's <mvs/ecb.h>. */
#ifndef HOSTSHIM_MVS_ECB_H
#define HOSTSHIM_MVS_ECB_H
typedef unsigned int ECB;
#define ECB_WAITING_BIT     0x80000000
#define ECB_POSTED_BIT      0x40000000
int ecb_timed_wait(ECB *ecb, unsigned bintvl, unsigned postcode);
int ecb_timed_waitlist(ECB **ecblist, ECB *timeecb, unsigned bintvl,
                       unsigned postcode);
#endif
