/* BAALLOC - the file, directory, inode and superblock layers of TSTUFSBA,
** with allocations that can fail
**
** ufsd#fil.c, #dir.c, #ino.c and #sbl.c take work buffers inside a request.
** Their malloc() and calloc() go to the test, which decides which one fails.
** The superblock layer has its own pair, so that a test can leave it out of
** the count.  A translation unit of its own, so that the test and libufs keep
** the real ones.
*/

#include <stdlib.h>

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);
void *cl_sb_malloc(size_t n);
void *cl_sb_calloc(size_t n, size_t size);

#define malloc(n)    cl_malloc(n)
#define calloc(n, s) cl_calloc((n), (s))
#include "../../src/ufsd#fil.c"
#include "../../src/ufsd#dir.c"
#include "../../src/ufsd#ino.c"

#undef malloc
#undef calloc
#define malloc(n)    cl_sb_malloc(n)
#define calloc(n, s) cl_sb_calloc((n), (s))
#include "../../src/ufsd#sbl.c"
