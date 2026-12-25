/* Host stand-in for libc370's <ibm/mvs/ihaasvt.h>: the two fields
** src/ufsd#ses.c reads. */
#ifndef HOSTSHIM_IHAASVT_H
#define HOSTSHIM_IHAASVT_H
typedef struct asvt {
    unsigned asvtmaxu;
    unsigned asvtenty[1];
} ASVT;
#endif
