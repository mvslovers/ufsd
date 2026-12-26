/* LBALLOC - libufs of TSTUFSOF: its calloc(), its free() and its way to the
** server go to the test
**
** The test fails the allocation of a file handle, counts what the library
** holds and sees every request that leaves it.  A translation unit of its own,
** as clalloc.c.
*/

#include <stdlib.h>

#include "libufs.h"

void *lb_calloc(size_t n, size_t size);
void  lb_free(void *p);

#define calloc(n, s)     lb_calloc((n), (s))
#define free(p)          lb_free(p)
#define libufs_transport lb_transport
#include "../../client/libufs.c"
