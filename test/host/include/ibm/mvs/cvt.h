/* Host stand-in for libc370's <ibm/mvs/cvt.h>: the one field ufsd#ses.c reads.
** A test that includes it never dereferences the address the CVT is read from. */
#ifndef HOSTSHIM_CVT_H
#define HOSTSHIM_CVT_H
typedef struct cvt CVT;
struct cvt {
    void           *cvtasvt;        /* pointer to the ASVT                  */
};
#endif
