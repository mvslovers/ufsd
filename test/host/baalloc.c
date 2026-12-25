/* BAALLOC - the file, directory and inode layers of TSTUFSBA, with
** allocations that can fail
**
** ufsd#fil.c, #dir.c and #ino.c take work buffers inside a request.  Their
** malloc() and calloc() go to the test, which decides which one fails.  A
** translation unit of its own, so that the test and libufs keep the real ones.
*/

#include <stdlib.h>

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

#define malloc(n)    cl_malloc(n)
#define calloc(n, s) cl_calloc((n), (s))
#include "../../src/ufsd#fil.c"
#include "../../src/ufsd#dir.c"
#include "../../src/ufsd#ino.c"
