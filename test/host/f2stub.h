/* F2STUB.H - what the file layer calls in the format 2 modules (ufsd#u1*.c),
** for the tests that include ufsd#fil.c whole and script the layer below it
** (TSTUFSFR, TSTUFSFW).  Every function fails, as a disk that holds nothing.
** A test that scripts one defines it itself and says so first:
** #define F2STUB_OWN_ufsd_f2_ino_read.  Include after "ufsd.h". */
#ifndef F2STUB_H
#define F2STUB_H

#ifndef F2STUB_OWN_ufsd_f2_ino_read
int
ufsd_f2_ino_read(UFSD_DISK *d, unsigned i, UFSD_DINODE *o)
{ (void)d; (void)i; (void)o; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_ino_write
int
ufsd_f2_ino_write(UFSD_DISK *d, unsigned i, const UFSD_DINODE *n)
{ (void)d; (void)i; (void)n; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_ino_alloc
int
ufsd_f2_ino_alloc(UFSD_DISK *d, unsigned p, int dir, unsigned *i)
{ (void)d; (void)p; (void)dir; (void)i; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_ino_free
int
ufsd_f2_ino_free(UFSD_DISK *d, unsigned i, int dir)
{ (void)d; (void)i; (void)dir; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_ino_release
int
ufsd_f2_ino_release(UFSD_DISK *d, unsigned i)
{ (void)d; (void)i; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_bmap_get
int
ufsd_f2_bmap_get(UFSD_BMWALK *w, unsigned lbn, unsigned *phys)
{ (void)w; (void)lbn; (void)phys; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_bmap_free_all
int
ufsd_f2_bmap_free_all(UFSD_DISK *d, UFSD_DINODE *n)
{ (void)d; (void)n; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_bmap_free_from
int
ufsd_f2_bmap_free_from(UFSD_DISK *d, UFSD_DINODE *n, unsigned f)
{ (void)d; (void)n; (void)f; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_data_read
int
ufsd_f2_data_read(UFSD_DISK *d, unsigned f, void *b)
{ (void)d; (void)f; (void)b; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_file_write
int
ufsd_f2_file_write(UFSD_DISK *d, unsigned i, UFSD_DINODE *n, unsigned *p,
                   const char *s, unsigned c, unsigned *w)
{ (void)d; (void)i; (void)n; (void)p; (void)s; (void)c; *w = 0; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_trunc
int
ufsd_f2_trunc(UFSD_DISK *d, unsigned i, UFSD_DINODE *n, unsigned l)
{ (void)d; (void)i; (void)n; (void)l; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_dir_lookup
int
ufsd_f2_dir_lookup(UFSD_DISK *d, unsigned dir, const char *name, unsigned *ino)
{ (void)d; (void)dir; (void)name; *ino = 0; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_dir_add
int
ufsd_f2_dir_add(UFSD_DISK *d, unsigned i, const char *n, unsigned o)
{ (void)d; (void)i; (void)n; (void)o; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_dir_remove
int
ufsd_f2_dir_remove(UFSD_DISK *d, unsigned i, const char *n)
{ (void)d; (void)i; (void)n; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_dir_make
int
ufsd_f2_dir_make(UFSD_DISK *d, unsigned s, unsigned p, UFSD_DINODE *n)
{ (void)d; (void)s; (void)p; (void)n; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_dir_next
int
ufsd_f2_dir_next(UFSD_DISK *d, const UFSD_DINODE *dir, unsigned *pos,
                 UFSD_DIRITEM *o)
{ (void)d; (void)dir; (void)pos; (void)o; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_link_make
int
ufsd_f2_link_make(UFSD_DISK *d, const char *t, unsigned l, UFSD_DINODE *n)
{ (void)d; (void)t; (void)l; (void)n; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_link_read
int
ufsd_f2_link_read(UFSD_DISK *d, const UFSD_DINODE *n, char *b, unsigned s,
                  unsigned *l)
{ (void)d; (void)n; (void)b; (void)s; (void)l; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_f2_sync
int
ufsd_f2_sync(UFSD_DISK *d)
{ (void)d; return UFSD_RC_IO; }
#endif

#ifndef F2STUB_OWN_ufsd_blk_read
int
ufsd_blk_read(UFSD_DISK *d, unsigned s, void *b)
{ (void)d; (void)s; (void)b; return UFSD_RC_IO; }
#endif
#ifndef F2STUB_OWN_ufsd_blk_write
int
ufsd_blk_write(UFSD_DISK *d, unsigned s, void *b)
{ (void)d; (void)s; (void)b; return UFSD_RC_IO; }
#endif

#endif /* F2STUB_H */
