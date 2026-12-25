/* UFSMGRC.C - UFSMIGR: the walk and the copy
**
** Two passes over the source tree, the same walk both times:
**
**   plan   (mig_plan, the target may be mounted read-only) the target is
**          looked at (empty, or only the /etc that UFSFMT writes), its
**          /etc/passwd and /etc/group join the names of the job, the source
**          is read through (what it holds, which owner and group names), every
**          name must have an id, and the target must have room for it.
**          Nothing is written.  It ends here when a name has no entry.
**   copy   (mig_copy, the target mounted read/write) the directories, files,
**          links and symbolic links are made in the target, in the order of
**          the source's directories, with the owner, group, permission bits,
**          times and code page of the source.
**
** The target is written by the format 2 layer of the server (ufsd_fs_*), the
** code UFSD itself writes with, so what comes out is what the server would
** have made, and UFSFSCK has nothing to say about it.
**
** What is not copied: the link counts.  A directory is 2 plus the
** directories it holds; a file has as many as it has names, hard links
** included.  The source's counts are not enforced on disks before 2.0.0.
** A regular file with a link count above 1 is remembered by its inode, so
** that its next name becomes a link and not a second copy.  A file whose
** count says 1 and a symbolic link are not remembered: the 1.x server kept
** the counts true, and a symbolic link has one name (so a second name of the
** same inode becomes a second, independent copy).  ufsd-utils convert keys on
** every inode it meets twice; that costs a table entry per file.
**
** Storage: the stack of the walk (MIG_MAXDEPTH directories, about 26 KB), the
** name table, the table of the directories seen and the table of the files with
** several names, each one allocation that doubles; one block of the source.
** No recursion.
*/

#include "ufsmigr.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIG_MAXDEPTH    128U        /* directories one inside the other: a path
                                    ** of 255 characters holds 127          */
#define MIG_MAXNAMES    4096U       /* distinct owner and group names       */
#define MIG_ETC_MAX     (1U << 20)  /* the largest passwd or group we read  */
#define MIG_ID_MAX      99999999U   /* what UFSD_DINODE.owner holds as text */
#define MIG_LIST_MAX    10U         /* names a refusal lists                */
#define MIG_PATH_MAX    256U        /* a path as a message shows it         */
#define MIG_LINE_MAX    (MIG_PATH_MAX + 128U)   /* a path and the text      */
#define MIG_INCOMPLETE  \
    "UFSMIG152E THE TARGET IS INCOMPLETE AND NOT CLEAN, FORMAT IT AGAIN"

typedef struct mig_name MIG_NAME;
struct mig_name {
    char          kind;             /* 'O' owner, 'G' group                 */
    char          name[9];
    unsigned char found;            /* the id comes from a file             */
    unsigned      id;
};

typedef struct mig_frame MIG_FRAME;
struct mig_frame {
    MIG_INODE  ino;                 /* the source directory                 */
    MIG_DIRPOS pos;
    unsigned   tino;                /* its inode in the target (copy)       */
    unsigned char is_etc;           /* the /etc that is in the target       */
    char       name[MIGS_NAME_MAX + 1U];
};

typedef struct mig_link MIG_LINK;
struct mig_link {
    unsigned sino;
    unsigned tino;
};

struct mig_ctx {
    MIG_SRC   *src;
    UFSD_DISK *t;
    MIG_IDS   *ids;
    unsigned   opt;
    MIG_SAYFN  say;
    void      *say_arg;
    MIG_RES   *res;

    MIG_NAME  *names;
    unsigned   nnames, capnames;
    unsigned  *dirs;                /* source directories seen, sorted      */
    unsigned   ndirs, capdirs;
    MIG_LINK  *links;               /* files with several names, sorted     */
    unsigned   nlinks, caplinks;
    MIG_FRAME *stack;
    unsigned char *blk;             /* one record of the source             */

    unsigned   etc_ino;             /* /etc of the target, 0 = none         */
    unsigned   conflicts;
    unsigned   need_frags;          /* a lower bound of the space needed    */
    unsigned char planned;
};

/* ============================================================
** The report
** ============================================================ */
static void
msg(MIG_CTX *c, const char *fmt, ...)
{
    char    line[MIG_LINE_MAX];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    c->say(c->say_arg, line);
}

static const char *
src_text(int rc)
{
    switch (rc) {
    case MIGS_IO:     return "A RECORD OF THE SOURCE CANNOT BE READ";
    case MIGS_NOMEM:  return "NO STORAGE";
    case MIGS_BADINO: return "AN INODE NUMBER IS OUTSIDE THE INODE LIST";
    case MIGS_BADBLK: return "A BLOCK POINTER IS OUTSIDE THE VOLUME";
    case MIGS_BADDIR: return "A DIRECTORY ENTRY HAS NO VALID NAME";
    default:          return "UNEXPECTED ERROR";
    }
}

static const char *
tgt_text(int rc)
{
    switch (rc) {
    case UFSD_RC_NOSPACE:  return "NO SPACE LEFT ON THE TARGET";
    case UFSD_RC_NOINODES: return "NO FREE INODE LEFT ON THE TARGET";
    case UFSD_RC_IO:       return "I/O ERROR ON THE TARGET";
    default:               return "ERROR ON THE TARGET";
    }
}

/* The path of the entry `leaf` in the directory at depth `depth` (1 = the
** root), as far as the buffer goes. */
static void
path_of(const MIG_CTX *c, unsigned depth, const char *leaf, char *out,
        unsigned size)
{
    unsigned i;
    unsigned n = 0U;

    out[0] = '\0';
    for (i = 1U; i < depth; i++) {
        n += (unsigned)snprintf(out + n, n < size ? size - n : 0U, "/%s",
                                c->stack[i].name);
        if (n >= size) { n = size - 1U; break; }
    }
    if (leaf && leaf[0])
        snprintf(out + n, n < size ? size - n : 0U, "/%s", leaf);
    else if (n == 0U)
        snprintf(out, size, "/");
}

/* ============================================================
** Tables
** ============================================================ */
static int
grow(void **p, unsigned *cap, unsigned n, size_t esz, unsigned limit)
{
    void    *q;
    unsigned ncap;

    if (n < *cap) return 0;
    ncap = *cap ? *cap * 2U : 64U;
    if (ncap > limit) ncap = limit;
    if (ncap <= n) return -1;
    q = realloc(*p, (size_t)ncap * esz);
    if (!q) return -1;
    *p   = q;
    *cap = ncap;
    return 0;
}

/* Position of x in the sorted array a of n, or where it would go. */
static unsigned
find_u(const unsigned *a, unsigned n, unsigned x, int *hit)
{
    unsigned lo = 0U;
    unsigned hi = n;

    while (lo < hi) {
        unsigned mid = (lo + hi) / 2U;

        if (a[mid] < x) lo = mid + 1U;
        else            hi = mid;
    }
    *hit = lo < n && a[lo] == x;
    return lo;
}

/* The directory has been seen: 1.  Else it is entered: 0; -1 for no storage. */
static int
dir_seen(MIG_CTX *c, unsigned sino)
{
    int      hit;
    unsigned at = find_u(c->dirs, c->ndirs, sino, &hit);

    if (hit) return 1;
    if (grow((void **)&c->dirs, &c->capdirs, c->ndirs, sizeof *c->dirs, 0x7FFFFFFFU))
        return -1;
    memmove(c->dirs + at + 1U, c->dirs + at, (c->ndirs - at) * sizeof *c->dirs);
    c->dirs[at] = sino;
    c->ndirs++;
    return 0;
}

static MIG_LINK *
link_find(const MIG_CTX *c, unsigned sino, unsigned *at)
{
    unsigned lo = 0U;
    unsigned hi = c->nlinks;

    while (lo < hi) {
        unsigned mid = (lo + hi) / 2U;

        if (c->links[mid].sino < sino) lo = mid + 1U;
        else                           hi = mid;
    }
    *at = lo;
    return (lo < c->nlinks && c->links[lo].sino == sino) ? &c->links[lo] : NULL;
}

static int
link_add(MIG_CTX *c, unsigned at, unsigned sino, unsigned tino)
{
    if (grow((void **)&c->links, &c->caplinks, c->nlinks, sizeof *c->links, 0x7FFFFFFFU))
        return -1;
    memmove(c->links + at + 1U, c->links + at, (c->nlinks - at) * sizeof *c->links);
    c->links[at].sino = sino;
    c->links[at].tino = tino;
    c->nlinks++;
    return 0;
}

/* The name of an owner or group is noted once. */
static int
name_note(MIG_CTX *c, char kind, const char *name)
{
    unsigned i;

    if (name[0] == '\0') return 0;
    for (i = 0U; i < c->nnames; i++)
        if (c->names[i].kind == kind && strcmp(c->names[i].name, name) == 0)
            return 0;
    if (grow((void **)&c->names, &c->capnames, c->nnames, sizeof *c->names, MIG_MAXNAMES))
        return -1;
    c->names[c->nnames].kind  = kind;
    c->names[c->nnames].found = 0;
    c->names[c->nnames].id    = 0U;
    strcpy(c->names[c->nnames].name, name);
    c->nnames++;
    return 0;
}

static unsigned
name_id(const MIG_CTX *c, char kind, const char *name)
{
    unsigned i;

    if (name[0] == '\0') return 0U;
    for (i = 0U; i < c->nnames; i++)
        if (c->names[i].kind == kind && strcmp(c->names[i].name, name) == 0)
            return c->names[i].id;
    return 0U;
}

/* ============================================================
** The target: empty, or only the /etc that UFSFMT writes
** ============================================================ */
static void
list_item(MIG_CTX *c, unsigned *n, const char *where, const char *name)
{
    if (*n < MIG_LIST_MAX)
        msg(c, "UFSMIG101E THE TARGET HOLDS %s%s", where, name);
    (*n)++;
}

/* Is the entry of the target's root what UFSFMT leaves there: "etc", a
** directory (its inode number is kept)?  1 yes, 0 something else, -1 an inode
** that cannot be read. */
static int
root_entry_ok(MIG_CTX *c, const UFSD_DIRITEM *item)
{
    UFSD_DINODE d;

    if (strcmp(item->name, "etc") != 0) return 0;
    if (ufsd_fs_ino_read(c->t, item->ino, &d) != UFSD_RC_OK) return -1;
    if ((d.mode & UFSD_IFMT) != UFSD_IFDIR) return 0;
    c->etc_ino = item->ino;
    return 1;
}

/* ... and in /etc: passwd and group, regular files. */
static int
etc_entry_ok(MIG_CTX *c, const UFSD_DIRITEM *item)
{
    UFSD_DINODE d;

    if (strcmp(item->name, "passwd") != 0 && strcmp(item->name, "group") != 0)
        return 0;
    if (ufsd_fs_ino_read(c->t, item->ino, &d) != UFSD_RC_OK) return -1;
    return (d.mode & UFSD_IFMT) == UFSD_IFREG;
}

/* Every entry of a directory of the target but "." and ".." goes to ok();
** those it does not accept are listed and counted in *others. */
static int
target_each(MIG_CTX *c, const UFSD_DINODE *dir, const char *where,
            int (*ok)(MIG_CTX *, const UFSD_DIRITEM *), unsigned *others)
{
    UFSD_DIRITEM item;
    unsigned     pos = 0U;
    int          rc;

    while ((rc = ufsd_fs_dir_next(c->t, dir, &pos, &item)) == UFSD_RC_OK) {
        int fine;

        if (strcmp(item.name, ".") == 0 || strcmp(item.name, "..") == 0)
            continue;
        fine = ok(c, &item);
        if (fine < 0) return UFSD_RC_IO;
        if (!fine) list_item(c, others, where, item.name);
    }
    return rc == UFSD_FS_END ? UFSD_RC_OK : UFSD_RC_IO;
}

/* The target holds nothing but what UFSFMT leaves: /etc, a directory with
** passwd and group.  *others counts the objects that are something else. */
static int
target_check(MIG_CTX *c, unsigned *others)
{
    UFSD_DINODE root;
    UFSD_DINODE etc;
    int         rc;

    *others = 0U;
    c->etc_ino = 0U;
    if (ufsd_fs_ino_read(c->t, UFSD_ROOT_INO, &root) != UFSD_RC_OK
        || (root.mode & UFSD_IFMT) != UFSD_IFDIR)
        return UFSD_RC_IO;
    rc = target_each(c, &root, "/", root_entry_ok, others);
    if (rc != UFSD_RC_OK || c->etc_ino == 0U) return rc;
    if (ufsd_fs_ino_read(c->t, c->etc_ino, &etc) != UFSD_RC_OK) return UFSD_RC_IO;
    return target_each(c, &etc, "/etc/", etc_entry_ok, others);
}

/* The bytes of a small file of the target, NUL-terminated.  0 and *out
** (to be freed) for a file that is there; 1 for none; -1 for no storage or a
** read that failed. */
static int
target_file(MIG_CTX *c, unsigned dir, const char *name, char **out,
            unsigned *len)
{
    UFSD_DINODE dino;
    UFSD_BMWALK w;
    unsigned    ino;
    unsigned    bsz = (unsigned)c->t->blksize;
    unsigned    lbn;
    unsigned    phys;
    unsigned    n;
    unsigned    done = 0U;
    char       *buf;
    char       *rec;
    int         rc = 0;

    *out = NULL;
    *len = 0U;
    if (ufsd_fs_dir_lookup(c->t, dir, name, &ino) != UFSD_RC_OK) return -1;
    if (ino == 0U) return 1;
    if (ufsd_fs_ino_read(c->t, ino, &dino) != UFSD_RC_OK) return -1;
    if ((dino.mode & UFSD_IFMT) != UFSD_IFREG) return 1;
    if (dino.filesize > MIG_ETC_MAX) return -1;

    buf = (char *)malloc((size_t)dino.filesize + 1U);
    rec = (char *)malloc(bsz);
    if (!buf || !rec) { free(buf); free(rec); return -1; }

    ufsd_fs_bmap_init(&w, c->t, &dino);
    for (lbn = 0U; done < dino.filesize; lbn++) {
        n = dino.filesize - done;
        if (n > bsz) n = bsz;
        if (ufsd_fs_bmap_get(&w, lbn, &phys) != UFSD_RC_OK) { rc = -1; break; }
        if (phys == 0U) {
            memset(buf + done, 0, n);
        } else {
            if (ufsd_fs_data_read(c->t, phys, rec) != UFSD_RC_OK) { rc = -1; break; }
            memcpy(buf + done, rec, n);
        }
        done += n;
    }
    ufsd_fs_bmap_end(&w);
    free(rec);
    if (rc != 0) { free(buf); return -1; }
    buf[dino.filesize] = '\0';
    *out = buf;
    *len = dino.filesize;
    return 0;
}

typedef struct bad_arg BAD_ARG;
struct bad_arg {
    MIG_CTX    *c;
    const char *file;
};

static void
bad_line(void *arg, unsigned lineno)
{
    const BAD_ARG *a = (const BAD_ARG *)arg;

    msg(a->c, "UFSMIG103W LINE %u OF %s ON THE TARGET IS NOT AN ENTRY AND IS SKIPPED",
        lineno, a->file);
}

/* /etc/passwd and /etc/group of the target, behind the job's own names. */
static int
target_ids(MIG_CTX *c)
{
    static const char *const file[2] = { "passwd", "group" };
    unsigned  k;
    char     *text;
    unsigned  len;
    int       rc;

    if (c->etc_ino == 0U) return 0;
    for (k = 0U; k < 2U; k++) {
        BAD_ARG a;

        rc = target_file(c, c->etc_ino, file[k], &text, &len);
        if (rc < 0) {
            msg(c, "UFSMIG104W /etc/%s OF THE TARGET CANNOT BE READ", file[k]);
            continue;
        }
        if (rc > 0) continue;
        a.c    = c;
        a.file = k == 0U ? "/etc/passwd" : "/etc/group";
        rc = mig_ids_text(c->ids, k == 0U ? MIG_PASSWD : MIG_GROUP, text, len,
                          bad_line, &a);
        free(text);
        if (rc < 0) return UFSD_RC_IO;
    }
    return 0;
}

/* ============================================================
** The walk
** ============================================================ */
static void
fill_attrs(const MIG_CTX *c, const MIG_INODE *mi, UFSD_DINODE *d)
{
    d->mode     = mi->mode;
    d->codepage = mi->codepage;
    snprintf(d->owner, sizeof d->owner, "%u", name_id(c, 'O', mi->owner));
    snprintf(d->group, sizeof d->group, "%u", name_id(c, 'G', mi->group));
    d->ctime.v1.seconds  = mi->sec[MIG_T_CTIME];
    d->ctime.v1.useconds = mi->usec[MIG_T_CTIME];
    d->mtime.v1.seconds  = mi->sec[MIG_T_MTIME];
    d->mtime.v1.useconds = mi->usec[MIG_T_MTIME];
    d->atime.v1.seconds  = mi->sec[MIG_T_ATIME];
    d->atime.v1.useconds = mi->usec[MIG_T_ATIME];
}

/* The link count of an inode of the target, by delta. */
static int
bump_nlink(MIG_CTX *c, unsigned ino, int delta)
{
    UFSD_DINODE d;

    if (ufsd_fs_ino_read(c->t, ino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    d.nlink = (unsigned short)((int)d.nlink + delta);
    return ufsd_fs_ino_write(c->t, ino, &d);
}

static int
make_dir(MIG_CTX *c, unsigned parent, const char *name, const MIG_INODE *mi,
         unsigned *tino)
{
    UFSD_DINODE d;
    unsigned    ino;
    int         rc;

    memset(&d, 0, sizeof d);
    fill_attrs(c, mi, &d);
    rc = ufsd_fs_ino_alloc(c->t, parent, 1, &ino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fs_dir_make(c->t, ino, parent, &d);
    if (rc != UFSD_RC_OK) return rc;
    d.nlink = 2U;
    rc = ufsd_fs_ino_write(c->t, ino, &d);
    if (rc != UFSD_RC_OK) return rc;
    rc = bump_nlink(c, parent, 1);          /* its ".." counts for the parent */
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fs_dir_add(c->t, parent, name, ino);
    if (rc != UFSD_RC_OK) return rc;
    *tino = ino;
    return UFSD_RC_OK;
}

static int
make_symlink(MIG_CTX *c, unsigned parent, const char *name,
             const MIG_INODE *mi, const char *target, unsigned tlen)
{
    UFSD_DINODE d;
    unsigned    ino;
    int         rc;

    if (tlen > ufsd_fs_link_max(c->t)) return UFSD_RC_NAMETOOLONG;
    memset(&d, 0, sizeof d);
    fill_attrs(c, mi, &d);
    rc = ufsd_fs_ino_alloc(c->t, parent, 0, &ino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fs_link_make(c->t, target, tlen, &d);
    if (rc != UFSD_RC_OK) return rc;
    d.nlink = 1U;
    rc = ufsd_fs_ino_write(c->t, ino, &d);
    if (rc != UFSD_RC_OK) return rc;
    return ufsd_fs_dir_add(c->t, parent, name, ino);
}

/* A file: the inode, the blocks that are not holes, the size (a hole at the
** end is made by the size), then the name.  *src_rc is the failure of the
** source, when that is what failed. */
static int
make_file(MIG_CTX *c, unsigned parent, const char *name, const MIG_INODE *mi,
          unsigned *tino, int *src_rc)
{
    UFSD_DINODE d;
    unsigned    ino;
    unsigned    sbs = migs_blksize(c->src);
    unsigned    nblk = mi->size / sbs + (mi->size % sbs != 0U);
    unsigned    lbn;
    unsigned    phys;
    unsigned    pos;
    unsigned    count;
    unsigned    written;
    int         dirty = 0;
    int         rc;

    *src_rc = MIGS_OK;
    memset(&d, 0, sizeof d);
    fill_attrs(c, mi, &d);
    d.nlink = 1U;
    rc = ufsd_fs_ino_alloc(c->t, parent, 0, &ino);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fs_ino_write(c->t, ino, &d);
    if (rc != UFSD_RC_OK) return rc;

    for (lbn = 0U; lbn < nblk; lbn++) {
        int sr = migs_bmap(c->src, mi, lbn, &phys);

        if (sr == MIGS_OK && phys != 0U) sr = migs_data(c->src, phys, c->blk);
        if (sr != MIGS_OK) { *src_rc = sr; return UFSD_RC_IO; }
        if (phys == 0U) continue;                       /* a hole */
        pos   = lbn * sbs;
        count = mi->size - pos;
        if (count > sbs) count = sbs;
        rc = ufsd_fs_file_write(c->t, ino, &d, &pos, (const char *)c->blk, count,
                                &written, &dirty);
        if (rc != UFSD_RC_OK) return rc;
        if (written != count) return UFSD_RC_NOSPACE;
    }
    if (d.filesize < mi->size) {
        rc = ufsd_f2_trunc(c->t, ino, &d, mi->size);
        if (rc != UFSD_RC_OK) return rc;
    }
    rc = ufsd_fs_ino_write(c->t, ino, &d);
    if (rc != UFSD_RC_OK) return rc;
    rc = ufsd_fs_dir_add(c->t, parent, name, ino);
    if (rc != UFSD_RC_OK) return rc;
    *tino = ino;
    return UFSD_RC_OK;
}

/* A directory is done: its own mode, owner, group, times, now that nothing
** is entered into it any more. */
static int
finish_dir(MIG_CTX *c, const MIG_FRAME *f)
{
    UFSD_DINODE d;

    if (ufsd_fs_ino_read(c->t, f->tino, &d) != UFSD_RC_OK) return UFSD_RC_IO;
    fill_attrs(c, &f->ino, &d);
    return ufsd_fs_ino_write(c->t, f->tino, &d);
}

static unsigned
frags_of(const MIG_CTX *c, unsigned bytes)
{
    unsigned fs = c->t ? c->t->f2->fsize : 1024U;

    return bytes / fs + (bytes % fs != 0U);
}

static void
add_frags(MIG_CTX *c, unsigned n)
{
    c->need_frags = (c->need_frags > 0xFFFFFFFFU - n) ? 0xFFFFFFFFU
                                                      : c->need_frags + n;
}

/* One entry of a directory of the source, as the walk meets it. */
typedef struct mig_ent MIG_ENT;
struct mig_ent {
    MIG_INODE mi;
    unsigned  ino;                  /* its number in the source             */
    unsigned  type;                 /* mode and UFSD_IFMT                   */
    char      name[MIGS_NAME_MAX + 1U];
    char      path[256];
};

#define WALK_NOMEM   (-1)           /* the tables could not grow            */
#define WALK_SKIP    (-2)           /* the entry is dealt with: go on       */
#define WALK_PUSH    (-3)           /* a directory: walk into it            */
#define NEXT_END     (-4)           /* next_entry: no further entry         */
#define NEXT_DOT     (-5)           /* next_entry: "." or "..": not one     */

static int
nomem(MIG_CTX *c)
{
    msg(c, "UFSMIG110E NO STORAGE FOR THE TABLES, OR MORE THAN %u OWNER AND GROUP NAMES",
        MIG_MAXNAMES);
    return MIG_RC_FAILED;
}

static int
fail_tgt(MIG_CTX *c, const MIG_ENT *e, int rc)
{
    msg(c, "UFSMIG150E %s: %s", e->path, tgt_text(rc));
    return MIG_RC_FAILED;
}

/* The source has a file where the /etc of the target holds one UFSFMT wrote,
** or an /etc that is not a directory. */
static int
etc_collides(MIG_CTX *c, unsigned depth, const MIG_FRAME *f, const MIG_ENT *e)
{
    if (depth > 1U && f->is_etc
        && (strcmp(e->name, "passwd") == 0 || strcmp(e->name, "group") == 0)) {
        msg(c, "UFSMIG112E %s OF THE SOURCE COLLIDES WITH THE FILE UFSFMT WROTE", e->path);
        return 1;
    }
    if (depth == 1U && c->etc_ino != 0U && strcmp(e->name, "etc") == 0
        && e->type != UFSD_IFDIR) {
        msg(c, "UFSMIG112E /etc OF THE SOURCE IS NOT A DIRECTORY, THE TARGET HAS ONE");
        return 1;
    }
    return 0;
}

/* The plan counts a name once for each object, a time that does not fit once. */
static int
note_object(MIG_CTX *c, const MIG_INODE *mi)
{
    if (name_note(c, 'O', mi->owner) || name_note(c, 'G', mi->group)) return -1;
    c->res->clamped += mi->clamped;
    return 0;
}

/* A directory: plan, or make it.  The frame to walk into is n. */
static int
entry_dir(MIG_CTX *c, int copy, unsigned depth, const MIG_FRAME *f,
          const MIG_ENT *e, MIG_FRAME *n)
{
    int etc = depth == 1U && c->etc_ino != 0U && strcmp(e->name, "etc") == 0;
    int rc;

    if (depth >= MIG_MAXDEPTH) {
        msg(c, "UFSMIG111E %s: DIRECTORIES ARE NESTED MORE THAN %u DEEP",
            e->path, MIG_MAXDEPTH - 1U);    /* below the root */
        return MIG_RC_FAILED;
    }
    n->ino = e->mi;
    memset(&n->pos, 0, sizeof n->pos);
    n->is_etc = (unsigned char)etc;
    strcpy(n->name, e->name);

    if (!copy) {
        rc = dir_seen(c, e->ino);
        if (rc < 0) return WALK_NOMEM;
        if (rc > 0) {
            msg(c, "UFSMIG111E %s: DIRECTORY INODE %u HAS ANOTHER NAME ALREADY",
                e->path, e->ino);
            return MIG_RC_FAILED;
        }
        if (note_object(c, &e->mi)) return WALK_NOMEM;
        if (!etc) { c->res->dirs++; c->res->inodes++; add_frags(c, 1U); }
        return WALK_PUSH;
    }
    if (c->opt & MIG_VERBOSE) msg(c, "UFSMIG151I DIRECTORY %s", e->path);
    if (etc) {
        n->tino = c->etc_ino;
        return WALK_PUSH;
    }
    rc = make_dir(c, f->tino, e->name, &e->mi, &n->tino);
    if (rc != UFSD_RC_OK) return fail_tgt(c, e, rc);
    c->res->dirs++;
    return WALK_PUSH;
}

/* A further name of a file that has been seen: a link in the target, no copy. */
static int
entry_link(MIG_CTX *c, int copy, const MIG_FRAME *f, const MIG_ENT *e,
           const MIG_LINK *hl)
{
    int rc;

    if (copy) {
        rc = ufsd_fs_dir_add(c->t, f->tino, e->name, hl->tino);
        if (rc == UFSD_RC_OK) rc = bump_nlink(c, hl->tino, 1);
        if (rc != UFSD_RC_OK) return fail_tgt(c, e, rc);
    }
    c->res->hardlinks++;
    return WALK_SKIP;
}

/* A file or a link, in the plan: what it needs, the names it brings. */
static int
leaf_plan(MIG_CTX *c, const MIG_ENT *e, unsigned at, int first_of_many)
{
    const MIG_INODE *mi = &e->mi;

    if (note_object(c, mi)) return WALK_NOMEM;
    if (first_of_many && link_add(c, at, e->ino, 0U)) return WALK_NOMEM;
    c->res->inodes++;
    if (e->type == UFSD_IFLNK) {
        c->res->symlinks++;
        return WALK_SKIP;
    }
    c->res->files++;
    c->res->kbytes += mi->size / 1024U + (mi->size % 1024U != 0U);
    add_frags(c, frags_of(c, mi->size));
    return WALK_SKIP;
}

/* ... and in the copy. */
static int
leaf_copy(MIG_CTX *c, const MIG_FRAME *f, const MIG_ENT *e, unsigned at,
          const char *target, unsigned tlen)
{
    const MIG_INODE *mi = &e->mi;
    unsigned tino = 0U;
    int      srcrc = MIGS_OK;
    int      rc;

    if (e->type == UFSD_IFLNK) {
        rc = make_symlink(c, f->tino, e->name, mi, target, tlen);
        if (rc != UFSD_RC_OK) return fail_tgt(c, e, rc);
        c->res->symlinks++;
        return WALK_SKIP;
    }
    rc = make_file(c, f->tino, e->name, mi, &tino, &srcrc);
    if (rc != UFSD_RC_OK) {
        if (srcrc == MIGS_OK) return fail_tgt(c, e, rc);
        msg(c, "UFSMIG111E %s: %s", e->path, src_text(srcrc));
        return MIG_RC_FAILED;
    }
    c->res->files++;
    c->res->kbytes += mi->size / 1024U + (mi->size % 1024U != 0U);
    if (mi->nlink > 1U && link_add(c, at, e->ino, tino)) return WALK_NOMEM;
    return WALK_SKIP;
}

/* A regular file or a symbolic link, in the plan or in the copy. */
static int
entry_leaf(MIG_CTX *c, int copy, const MIG_FRAME *f, const MIG_ENT *e)
{
    const MIG_LINK *hl = NULL;
    unsigned at = 0U;
    char     target[256];
    unsigned tlen = 0U;
    int      many = e->type == UFSD_IFREG && e->mi.nlink > 1U;

    if (many) {
        hl = link_find(c, e->ino, &at);
        if (hl) return entry_link(c, copy, f, e, hl);
    }
    if (e->type == UFSD_IFLNK
        && migs_link(c->src, &e->mi, target, sizeof target, &tlen) != MIGS_OK) {
        if (!copy) {
            msg(c, "UFSMIG113W %s: THE SYMBOLIC LINK HAS NO USABLE TARGET AND IS NOT CONVERTED",
                e->path);
            c->res->skipped++;
        }
        return WALK_SKIP;
    }
    return copy ? leaf_copy(c, f, e, at, target, tlen) : leaf_plan(c, e, at, many);
}

/* The next entry of the directory in hand: 0 for an entry, NEXT_END, NEXT_DOT,
** else the return code of the step. */
static int
next_entry(MIG_CTX *c, unsigned depth, MIG_FRAME *f, MIG_ENT *e)
{
    char path[256];
    int  rc;

    rc = migs_dir_next(c->src, &f->ino, &f->pos, &e->ino, e->name);
    if (rc == MIGS_END) return NEXT_END;
    if (rc != MIGS_OK) {
        path_of(c, depth, NULL, path, sizeof path);
        msg(c, "UFSMIG111E %s: %s", path, src_text(rc));
        return MIG_RC_FAILED;
    }
    if (strcmp(e->name, ".") == 0 || strcmp(e->name, "..") == 0) return NEXT_DOT;

    path_of(c, depth, e->name, e->path, sizeof e->path);
    rc = migs_inode(c->src, e->ino, &e->mi);
    if (rc != MIGS_OK) {
        msg(c, "UFSMIG111E %s: INODE %u: %s", e->path, e->ino, src_text(rc));
        return MIG_RC_FAILED;
    }
    if (e->mi.mode == 0U || e->mi.mode == 0xFFFFU) {
        msg(c, "UFSMIG111E %s: THE ENTRY NAMES INODE %u, WHICH IS FREE",
            e->path, e->ino);
        return MIG_RC_FAILED;
    }
    e->type = e->mi.mode & UFSD_IFMT;
    return 0;
}

/* The root of the source is the first frame. */
static int
walk_start(MIG_CTX *c, int copy)
{
    MIG_FRAME *r = &c->stack[0];
    int        rc = migs_inode(c->src, UFSD_ROOT_INO, &r->ino);

    if (rc != MIGS_OK) {
        msg(c, "UFSMIG111E THE ROOT OF THE SOURCE CANNOT BE READ: %s", src_text(rc));
        return MIG_RC_FAILED;
    }
    if ((r->ino.mode & UFSD_IFMT) != UFSD_IFDIR) {
        msg(c, "UFSMIG111E THE ROOT OF THE SOURCE IS NOT A DIRECTORY");
        return MIG_RC_FAILED;
    }
    memset(&r->pos, 0, sizeof r->pos);
    r->tino    = UFSD_ROOT_INO;
    r->is_etc  = 0U;
    r->name[0] = '\0';
    if (!copy && (dir_seen(c, UFSD_ROOT_INO) < 0 || note_object(c, &r->ino)))
        return WALK_NOMEM;
    return MIG_RC_OK;
}

/* The directory at the top of the stack is done: in the copy its own mode,
** owner and times now go onto it; then the walk is one directory up. */
static int
dir_done(MIG_CTX *c, int copy, unsigned *depth, MIG_ENT *e)
{
    int rc = copy ? finish_dir(c, &c->stack[*depth - 1U]) : UFSD_RC_OK;

    if (rc != UFSD_RC_OK) {
        path_of(c, *depth, NULL, e->path, sizeof e->path);
        return fail_tgt(c, e, rc);
    }
    (*depth)--;
    return MIG_RC_OK;
}

/* What the entry is decides what is done with it. */
static int
dispatch_entry(MIG_CTX *c, int copy, unsigned depth, const MIG_FRAME *f,
               const MIG_ENT *e, MIG_FRAME *n)
{
    if (e->type == UFSD_IFDIR) return entry_dir(c, copy, depth, f, e, n);
    if (e->type == UFSD_IFREG || e->type == UFSD_IFLNK)
        return entry_leaf(c, copy, f, e);
    if (!copy) {                        /* a device, a pipe, a socket */
        msg(c, "UFSMIG113W %s (TYPE %04X) IS NOT A DIRECTORY, A FILE OR A SYMBOLIC LINK AND IS NOT CONVERTED",
            e->path, e->type);
        c->res->skipped++;
    }
    return WALK_SKIP;
}

/* One step of the walk: the next entry of the directory at the top of the
** stack.  MIG_RC_OK to go on (depth says where the walk is), else the end. */
static int
walk_step(MIG_CTX *c, int copy, unsigned *depth, MIG_ENT *e)
{
    MIG_FRAME *f = &c->stack[*depth - 1U];
    int        rc = next_entry(c, *depth, f, e);

    if (rc == NEXT_END) return dir_done(c, copy, depth, e);
    if (rc == NEXT_DOT) return MIG_RC_OK;
    if (rc != 0) return rc;
    if (!copy && etc_collides(c, *depth, f, e)) {
        c->conflicts++;
        return MIG_RC_OK;
    }
    rc = dispatch_entry(c, copy, *depth, f, e, &c->stack[*depth]);
    if (rc == WALK_PUSH) {
        (*depth)++;
        return MIG_RC_OK;
    }
    return rc == WALK_SKIP ? MIG_RC_OK : rc;
}

/* One pass over the source tree.  copy 0: look, count, collect the names.
** copy 1: make everything in the target.  Returns MIG_RC_OK, MIG_RC_REFUSED
** (nothing could be written, the report says why) or MIG_RC_FAILED. */
static int
walk(MIG_CTX *c, int copy)
{
    MIG_ENT *e = (MIG_ENT *)malloc(sizeof *e);
    unsigned depth = 1U;
    int      rc;

    if (!e) return nomem(c);
    rc = walk_start(c, copy);
    while (rc == MIG_RC_OK && depth > 0U)
        rc = walk_step(c, copy, &depth, e);
    free(e);
    return rc == WALK_NOMEM ? nomem(c) : rc;
}

/* ============================================================
** The names
** ============================================================ */
static int
name_cmp(const void *a, const void *b)
{
    const MIG_NAME *x = (const MIG_NAME *)a;
    const MIG_NAME *y = (const MIG_NAME *)b;

    if (x->kind != y->kind) return x->kind == 'O' ? -1 : 1;
    return strcmp(x->name, y->name);
}

/* The id of one name: from the files, else 65534 with NOBODY, else the name
** is missing and said so.  *toobig counts the ids UFSD_DINODE cannot carry. */
static void
resolve_one(MIG_CTX *c, MIG_NAME *n, unsigned *toobig)
{
    const char *what = n->kind == 'O' ? "OWNER" : "GROUP";
    unsigned    id = 0U;
    int         ok = n->kind == 'O' ? mig_ids_uid(c->ids, n->name, &id)
                                    : mig_ids_gid(c->ids, n->name, &id);

    n->found = (unsigned char)ok;
    if (ok) {
        n->id = id;
        if (id > MIG_ID_MAX) {
            msg(c, "UFSMIG124E %s %s HAS THE ID %u, THE LARGEST UFSMIGR CAN CARRY IS %u",
                what, n->name, id, MIG_ID_MAX);
            (*toobig)++;
        }
        return;
    }
    if (c->opt & MIG_NOBODY) {
        n->id = MIG_NOBODY_ID;
        c->res->mapped++;
        return;
    }
    c->res->missing++;
    if (n->kind == 'O') msg(c, "UFSMIG120E NO UID FOR OWNER %s", n->name);
    else                msg(c, "UFSMIG121E NO GID FOR GROUP %s", n->name);
}

/* Every name an id, or the list of those that have none. */
static int
resolve_names(MIG_CTX *c)
{
    unsigned i;
    unsigned toobig = 0U;

    qsort(c->names, c->nnames, sizeof *c->names, name_cmp);
    c->res->names = c->nnames;
    for (i = 0U; i < c->nnames; i++)
        resolve_one(c, &c->names[i], &toobig);
    if (c->res->missing != 0U) {
        msg(c, "UFSMIG122E %u NAMES HAVE NO ENTRY IN PASSWD OR GROUP, NOTHING WAS WRITTEN; ADD THEM, OR GIVE NOBODY",
            c->res->missing);
        return MIG_RC_REFUSED;
    }
    if (toobig != 0U) return MIG_RC_REFUSED;
    for (i = 0U; i < c->nnames; i++)
        if (!c->names[i].found)
            msg(c, "UFSMIG123I %s %s HAS NO ENTRY AND BECOMES %u",
                c->names[i].kind == 'O' ? "OWNER" : "GROUP",
                c->names[i].name, MIG_NOBODY_ID);
    return MIG_RC_OK;
}

/* ============================================================
** Does it fit
** ============================================================ */
static int
check_room(MIG_CTX *c)
{
    UFSD_FSSTAT st;
    unsigned    free_frags;
    int         rc = MIG_RC_OK;

    ufsd_fs_stat(c->t, &st);
    if (c->res->inodes > st.ifree) {
        msg(c, "UFSMIG130E THE TARGET HAS %u FREE INODES, THE SOURCE NEEDS %u; FORMAT THE TARGET WITH MORE (INODES)",
            st.ifree, c->res->inodes);
        rc = MIG_RC_REFUSED;
    }
    free_frags = st.bfree * c->t->f2->frag + c->t->f2->nffree;
    if (c->need_frags > free_frags) {
        msg(c, "UFSMIG131E THE TARGET HAS ROOM FOR %u FRAGMENTS OF %u BYTES, THE DATA OF THE SOURCE NEEDS AT LEAST %u; FORMAT A LARGER TARGET",
            free_frags, c->t->f2->fsize, c->need_frags);
        rc = MIG_RC_REFUSED;
    }
    return rc;
}

/* ============================================================
** The two calls
** ============================================================ */
MIG_CTX *
mig_new(MIG_SRC *src, MIG_IDS *ids, unsigned opt, MIG_SAYFN say, void *say_arg,
        MIG_RES *res)
{
    MIG_CTX *c = (MIG_CTX *)calloc(1U, sizeof *c);

    if (!c) return NULL;
    c->src     = src;
    c->ids     = ids;
    c->opt     = opt;
    c->say     = say;
    c->say_arg = say_arg;
    c->res     = res;
    memset(res, 0, sizeof *res);
    c->stack = (MIG_FRAME *)calloc(MIG_MAXDEPTH, sizeof *c->stack);
    c->blk   = (unsigned char *)malloc(migs_blksize(src));
    if (!c->stack || !c->blk) {
        mig_free(c);
        return NULL;
    }
    return c;
}

void
mig_free(MIG_CTX *c)
{
    if (!c) return;
    free(c->names);
    free(c->dirs);
    free(c->links);
    free(c->stack);
    free(c->blk);
    free(c);
}

int
mig_plan(MIG_CTX *c, UFSD_DISK *t)
{
    unsigned others;
    int      rc;

    c->t = t;
    rc = target_check(c, &others);
    if (rc != UFSD_RC_OK) {
        msg(c, "UFSMIG100E THE ROOT DIRECTORY OF THE TARGET CANNOT BE READ");
        return MIG_RC_FAILED;
    }
    if (others != 0U) {
        msg(c, "UFSMIG102E THE TARGET IS NOT EMPTY (%u OBJECTS BESIDES THE /etc OF UFSFMT), NOTHING WAS WRITTEN; FORMAT IT AGAIN",
            others);
        return MIG_RC_REFUSED;
    }
    if (target_ids(c)) {
        msg(c, "UFSMIG110E NO STORAGE FOR THE NAMES");
        return MIG_RC_FAILED;
    }

    rc = walk(c, 0);
    if (rc != MIG_RC_OK) return rc;
    if (c->conflicts != 0U) {
        msg(c, "UFSMIG114E THE SOURCE HOLDS %u OBJECTS THAT COLLIDE WITH THE TARGET, NOTHING WAS WRITTEN",
            c->conflicts);
        return MIG_RC_REFUSED;
    }
    msg(c, "UFSMIG115I SOURCE: %u DIRECTORIES, %u FILES (%u KB), %u SYMBOLIC LINKS, %u FURTHER NAMES OF FILES",
        c->res->dirs, c->res->files, c->res->kbytes, c->res->symlinks,
        c->res->hardlinks);

    rc = resolve_names(c);
    if (rc != MIG_RC_OK) return rc;
    rc = check_room(c);
    if (rc != MIG_RC_OK) return rc;
    if (c->res->clamped != 0U)
        msg(c, "UFSMIG116W %u TIMES AFTER JANUARY 2038 BECOME 2038-01-19 03:14:07 UTC",
            c->res->clamped);
    c->planned = 1U;
    return (c->res->skipped != 0U || c->res->clamped != 0U) ? MIG_RC_WARN
                                                            : MIG_RC_OK;
}

int
mig_copy(MIG_CTX *c, UFSD_DISK *t)
{
    unsigned dirs;
    unsigned files;
    unsigned symlinks;
    unsigned hardlinks;
    unsigned kbytes;
    int      rc;

    if (!c->planned) return MIG_RC_REFUSED;
    c->t = t;
    dirs      = c->res->dirs;
    files     = c->res->files;
    symlinks  = c->res->symlinks;
    hardlinks = c->res->hardlinks;
    kbytes    = c->res->kbytes;
    c->res->dirs      = 0U;
    c->res->files     = 0U;
    c->res->symlinks  = 0U;
    c->res->hardlinks = 0U;
    c->res->kbytes    = 0U;
    c->ndirs = 0U;
    c->nlinks = 0U;

    c->res->written = 1U;                /* from here on the target changes */
    rc = walk(c, 1);
    if (rc == MIG_RC_OK)
        rc = ufsd_fs_sync(t) == UFSD_RC_OK ? MIG_RC_OK : MIG_RC_FAILED;
    if (rc != MIG_RC_OK) {
        msg(c, MIG_INCOMPLETE);
        return MIG_RC_FAILED;
    }
    if (c->res->dirs != dirs || c->res->files != files
        || c->res->symlinks != symlinks || c->res->hardlinks != hardlinks
        || c->res->kbytes != kbytes) {
        msg(c, "UFSMIG153E THE COPY DID NOT MAKE WHAT THE SOURCE HELD: %u DIRECTORIES, %u FILES, %u SYMBOLIC LINKS, %u FURTHER NAMES, EXPECTED %u, %u, %u, %u",
            c->res->dirs, c->res->files, c->res->symlinks, c->res->hardlinks,
            dirs, files, symlinks, hardlinks);
        return MIG_RC_FAILED;
    }
    return (c->res->skipped != 0U || c->res->clamped != 0U) ? MIG_RC_WARN
                                                            : MIG_RC_OK;
}

/* ============================================================
** The step around the conversion
** ============================================================ */
int
mig_statements(int stmt_rc, int help)
{
    if (stmt_rc) return MIG_RC_REFUSED;
    return help ? MIG_RC_WARN : MIG_RC_OK;
}

int
mig_close(MIG_CTX *c, UFSD_DISK *t, int rc)
{
    if (rc != MIG_RC_OK && rc != MIG_RC_WARN) {
        (void)ufsd_fs_abort(t, 1);
        return rc;
    }
    if (ufsd_fs_close(t) == UFSD_RC_OK) return rc;
    /* The target is not marked clean: a write failed, at the close or before
    ** it.  What the caches still hold is dropped, the target is formatted
    ** again. */
    (void)ufsd_fs_abort(t, 1);
    msg(c, MIG_INCOMPLETE);
    return MIG_RC_FAILED;
}
