/* FFSBE.H - big-endian export of an allocator image (ufsd#230, spike code) */
#ifndef FFSBE_H
#define FFSBE_H
#include "ffs.h"
/* img: the whole image in host order, as the allocator wrote it. Converted in
** place. Returns 0, or -1 with a text in err. */
int ffs_export_be(u8 *img, u32 bytes, char *err, u32 errsz);
#endif
