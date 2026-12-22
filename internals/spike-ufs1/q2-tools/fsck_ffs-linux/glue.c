/* Linux glue for fsck_ffs: the pieces of NetBSD's libutil, partutil,
 * progress bar and snapshot code that an image check does not need. */
#include <sys/disk.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>
const char *getfsspecname(char *buf, size_t n, const char *name) { return name; }
int getdiskinfo(const char *a, int fd, const char *b, struct disk_geom *g, struct dkwedge_info *w) { return -1; }
int getdisksize(const char *name, unsigned *secsize, off_t *size) { struct stat st; if (stat(name,&st)) return -1; *secsize = 512; *size = st.st_size; return 0; }
const char *findspecial(const char *a, int b) { return a; }
void progress_init(void) {}
void progress_setrange(int a, int b) {}
void progress_sethighlim(int a) {}
void progress_switch(int a) {}
void progress_ttywidth(int a) {}
void progress_bar(const char *a, const char *b, off_t c, off_t d) {}
void progress_done(void) {}
int snap_open(char *a, char *b, time_t *c, char **d) { return -1; }
const char *getdiskrawname(char *b, size_t n, const char *s) { return s; }
const char *getdiskcookedname(char *b, size_t n, const char *s) { return s; }
