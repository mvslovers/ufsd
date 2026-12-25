/* NBCGC - the group cache of TSTUFSNB, with an allocation that can fail
**
** A translation unit of its own: the block buffer, which tstufsnb.c includes,
** has static functions of the same names.
*/

#include <stdlib.h>

unsigned g_no_cg_storage;               /* non-zero: the cache gets none */

static void *
cg_malloc(size_t n)
{
    return g_no_cg_storage ? NULL : malloc(n);
}

#define malloc(n) cg_malloc(n)
#include "../../src/ufsd#cgc.c"
