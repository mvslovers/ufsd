/* Host stand-in for the SVC table entry of libc370's <ibm/mvs/ihascvt.h>.
** Field names follow the IBM header; the pointer is native width, so the
** first eight bytes are the entry point on the host as well. */
#ifndef HOSTSHIM_IHASCVT_H
#define HOSTSHIM_IHASCVT_H
typedef struct svcentry SVCENTRY;
struct svcentry {
    void           *svcepa;         /* 00 entry point                    */
    unsigned char   svctype_etc;    /* 04 type, APF, ...                 */
    unsigned char   svcattribute;   /* 05                                */
    unsigned char   svclock;        /* 06 locks                          */
    unsigned char   unused2;        /* 07                                */
};
#endif
