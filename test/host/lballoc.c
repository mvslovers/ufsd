/* LBALLOC - libufs of TSTUFSBA: its calloc() and its free() go to the test
**
** The test fails the allocation of a file handle and counts what the library
** holds.  A translation unit of its own, as baalloc.c.
*/

#include <stdlib.h>

void *lb_calloc(size_t n, size_t size);
void  lb_free(void *p);

#define calloc(n, s) lb_calloc((n), (s))
#define free(p)      lb_free(p)
#include "../../client/libufs.c"
