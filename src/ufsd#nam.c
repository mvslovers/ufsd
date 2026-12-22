/* UFSD#NAM.C - names and links
**
** Scaffold: the requests answer NOTIMPL and an open file does not outlive its
** last name.  The tests of #213 (test/host/tstufsnm.c) fail against it.
*/

#include "ufsd.h"
#include <string.h>

int
ufsd_nam_dispatch(UFSD_STC *stc, UFSD_SESSION *sess, UFSREQ *req,
                  char *resp_data, unsigned *resp_data_len)
{
    (void)stc; (void)sess; (void)req; (void)resp_data; (void)resp_data_len;
    return UFSD_RC_NOTIMPL;
}

unsigned
ufsd_nam_open_count(UFSD_ANCHOR *anchor, int disk_idx, unsigned ino)
{
    (void)anchor; (void)disk_idx; (void)ino;
    return 0;
}

int
ufsd_nam_unlink(UFSD_ANCHOR *anchor, int disk_idx, UFSD_DISK *disk,
                unsigned ino, UFSD_DINODE *dino)
{
    (void)anchor; (void)disk_idx; (void)disk; (void)ino; (void)dino;
    return UFSD_RC_NOTIMPL;
}

int
ufsd_nam_close(UFSD_ANCHOR *anchor, unsigned gidx)
{
    ufsd_gft_release(anchor, gidx);
    return UFSD_RC_OK;
}

int
ufsd_nam_reclaim(UFSD_DISK *disk)
{
    (void)disk;
    return UFSD_RC_OK;
}
