/* SRVSTUB.H - what src/ufsd.c calls outside itself and ufsd#svr.c, for the
** tests that include ufsd.c whole (TSTUFSST, TSTUFSML): the stand-ins that
** neither of them scripts.  Each does nothing and reports success.  What a
** test watches or steers it defines itself; a test that does so for the key
** window or for ESTAE defines SRVSTUB_OWN_KEY or SRVSTUB_OWN_ESTAE first.
** Include after "../../src/ufsd.c". */
#ifndef SRVSTUB_H
#define SRVSTUB_H

/* ---- the C library ---------------------------------------------- */

#ifndef SRVSTUB_OWN_KEY
int
__super(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey;
    if (savekey) *savekey = 0x80;
    return 0;
}

int
__prob(unsigned char pswkey, unsigned char *savekey)
{
    (void)pswkey; (void)savekey;
    return 0;
}

#endif

int  __issup(void)                              { return 0; }
#ifndef SRVSTUB_OWN_ESTAE
int  __estae(ESTAE_OP op, void *fp, void *udata)
{ (void)op; (void)fp; (void)udata; return 0; }
#endif
void __xmpost(void *ascb, void *ecb, unsigned postcode)
{ (void)ascb; (void)ecb; (void)postcode; }
void *__ascb(unsigned asid)          { (void)asid; return NULL; }
int   __cibset(unsigned count)       { (void)count; return 0; }
int   __cibdel(CIB *cib)             { (void)cib; return 0; }
int   __isauth(void)                 { return 0; }
int   clib_apf_setup(const char *pgm) { (void)pgm; return 0; }
const char *libc370_version(void)    { return ""; }

/* ---- the start of the server ------------------------------------ */

int  ufsd_csa_init(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_ssct_init(UFSD_ANCHOR *a)           { (void)a; return 0; }
int  ufsd_svc_load(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_svc_take(UFSD_ANCHOR *a, unsigned n) { (void)a; (void)n; return 0; }
int  ufsd_sess_init(UFSD_ANCHOR *a)           { (void)a; return 0; }
int  ufsd_gft_init(UFSD_ANCHOR *a)            { (void)a; return 0; }
int  ufsd_ufs_init(UFSD_STC *stc)             { (void)stc; return 0; }
int  ufsd_reclaim(int force)                  { (void)force; return 0; }

int
ufsd_idr_load(UFSD_STC *stc, UFSD_IDTAB **out, UFSD_IDINFO *info)
{
    (void)stc; (void)out; (void)info;
    return 0;
}

/* ---- the main loop ---------------------------------------------- */

int  ufsd_client_alive(const UFSREQ *req)       { (void)req; return 1; }
void ufsd_server_ecb_reset(UFSD_ANCHOR *a)    { (void)a; }
unsigned ufsd_sweep_orphans(UFSD_ANCHOR *a)   { (void)a; return 0; }
unsigned ufsd_sess_cleanup(UFSD_ANCHOR *a)    { (void)a; return 0; }
unsigned ufsd_flk_drop_gone(UFSD_ANCHOR *a)   { (void)a; return 0; }
int  ufsd_sess_alive(UFSD_ANCHOR *a, unsigned token)
{ (void)a; (void)token; return 1; }
void ufsd_flk_post(UFSD_ANCHOR *a, UFSREQ *r, int rc)
{ (void)a; (void)r; (void)rc; }

/* ---- the stop --------------------------------------------------- */

void ufsd_anchor_free(UFSD_ANCHOR *anchor)  { (void)anchor; }
void ufsd_gft_free(UFSD_ANCHOR *anchor)     { (void)anchor; }
void ufsd_sess_free(UFSD_ANCHOR *anchor)    { (void)anchor; }
void ufsd_flk_destroy(UFSD_FLKTAB *tab)     { (void)tab; }
void ufsd_ufs_term(UFSD_STC *stc, int abend) { (void)stc; (void)abend; }

#endif /* SRVSTUB_H */
