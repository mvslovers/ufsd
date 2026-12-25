/* NAMSTUB.H - what the file layer calls in ufsd#nam.c, for the tests that
** include ufsd#fil.c whole and do not test the naming layer (TSTUFSFR,
** TSTUFSFW).  The remove stand-in fails: those tests never remove a file.
** Include after "ufsd.h". */
#ifndef NAMSTUB_H
#define NAMSTUB_H

int  ufsd_nam_dir_nlink(UFSD_DISK *d, unsigned i, int delta)
{ (void)d; (void)i; (void)delta; return UFSD_RC_OK; }
int  ufsd_nam_unlink(UFSD_ANCHOR *a, int di, UFSD_DISK *d, unsigned i,
                     UFSD_DINODE *n)
{ (void)a; (void)di; (void)d; (void)i; (void)n; return UFSD_RC_IO; }
int  ufsd_nam_close(UFSD_ANCHOR *a, unsigned i)
{ (void)a; (void)i; return UFSD_RC_OK; }
void ufsd_nam_dir_gone(const UFSD_ANCHOR *a, int di, unsigned i)
{ (void)a; (void)di; (void)i; }
int  ufsd_nam_dispatch(UFSD_ANCHOR *a, UFSD_STC *s, UFSD_SESSION *e,
                       const UFSREQ *r, char *o, unsigned *l)
{ (void)a; (void)s; (void)e; (void)r; (void)o; (void)l; return UFSD_RC_NOTIMPL; }

#endif /* NAMSTUB_H */
