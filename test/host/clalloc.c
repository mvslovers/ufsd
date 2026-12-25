/* CLALLOC - format 2 of TSTUFSCL and TSTUFSLU, with allocations that can fail
**
** ufsd#u1.c, #u1w.c and #u1d.c take a work buffer inside a request.  Their
** malloc() and calloc() go to the test, which decides which one fails.  A
** translation unit of its own, as nbcgc.c.
*/

#include <stdlib.h>

void *cl_malloc(size_t n);
void *cl_calloc(size_t n, size_t size);

#define malloc(n)    cl_malloc(n)
#define calloc(n, s) cl_calloc((n), (s))
#include "../../src/ufsd#u1.c"
#include "../../src/ufsd#u1w.c"
#include "../../src/ufsd#u1d.c"
