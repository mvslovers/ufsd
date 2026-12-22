/* FFSSIZE.C - sizeof of the on-disk and in-core structures as cc370 lays
** them out. Never linked; build-cc370.sh assembles it to read the sizes
** from the DS statements. SPIKE CODE. */
#include "ffs.h"

char szfs[sizeof(struct fs)];
char szcg[sizeof(struct cg)];
char szdino[sizeof(struct dinode)];
char szcsum[sizeof(struct csum)];
char szffs[sizeof(struct ffs)];
char szslot[sizeof(struct ffs_slot)];
char szio[sizeof(struct ffs_io)];
char szmkp[sizeof(struct ffs_mkparm)];
