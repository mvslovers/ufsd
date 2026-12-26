/* Host stand-in for libc370's <mvs/osio.h>: the BSAM calls ufsd#cfi.c makes
** and the fields of the DCB, the DECB and the IOB it reads.  The test that
** includes it plays the data set. */
#ifndef HOSTSHIM_MVS_OSIO_H
#define HOSTSHIM_MVS_OSIO_H

typedef struct dcb {
    unsigned char   dcbrecfm;
    unsigned short  dcbblksi;
    unsigned short  dcblrecl;
} DCB;

#define DCBRECF     0x80
#define DCBRECV     0x40
#define DCBRECU     0x80+0x40       /* as in <ibm/mvs/dcbd.h>: no brackets */

typedef struct iob {
    char            iobcsw[7];
} IOB;

typedef struct decb {
    void           *deciobpt;
} DECB;

typedef struct exitlist EXITLIST;

#define OSIO_EOD    4
#define OSIO_IOERR  8

DCB *osbdcb(const char *ddname, EXITLIST *exitlist);
int  osbopen(DCB *dcb, int typej, const char *mode);
void osbclose(DCB *dcb, const char *option, int freedcb, int type_t);
void osread(DECB *decb, DCB *dcb, void *buf, int length);
int  oscheck(DECB *decb);
#endif
