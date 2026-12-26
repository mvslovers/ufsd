/* Host stand-in for libc370's <mvs/subsys.h>: opaque SSCT/SSVT and the one
** call libufs makes.  The test supplies iefssreq(); that is the seam. */
#ifndef HOSTSHIM_MVS_SUBSYS_H
#define HOSTSHIM_MVS_SUBSYS_H
#include <ibm/mvs/iefssobh.h>
typedef struct ssct SSCT;
typedef struct ssvt SSVT;
/* the one field the reclaim (ufsd#rcl.c) reads; the test supplies the calls */
struct ssct { void *ssctsuse; };
extern int iefssreq(SSOB *ssob);
SSCT *ssct_find(const char *name);
int   ssct_remove(SSCT *ssct);
void  ssct_free(SSCT *ssct);
#endif
