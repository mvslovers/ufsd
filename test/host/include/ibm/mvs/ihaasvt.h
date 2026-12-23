/* Host stand-in for libc370's <ibm/mvs/ihaasvt.h>: the fields ufsd#ses.c reads. */
#ifndef HOSTSHIM_IHAASVT_H
#define HOSTSHIM_IHAASVT_H
typedef struct asvt ASVT;
struct asvt {
    unsigned        asvtmaxu;       /* maximum number of address spaces     */
    void           *asvtenty[1];    /* entry for each possible ASID         */
};
#endif
