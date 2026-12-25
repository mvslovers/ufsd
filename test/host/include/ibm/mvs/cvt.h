/* Host stand-in for libc370's <ibm/mvs/cvt.h>: the one field src/ufsd#ses.c
** reads.  The function that reads it through address 16 is not called on the
** host; ufsd_sess_reap() takes the ASVT entries as an argument. */
#ifndef HOSTSHIM_CVT_H
#define HOSTSHIM_CVT_H
typedef struct cvt {
    void *cvtasvt;
} CVT;
#endif
