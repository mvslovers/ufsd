/* UFSFSCK-HOST.C - UFSFSCK on an image file, on the host
**
** The same checker the batch program UFSFSCK runs on MVS (src/ufsfsckf.c)
** over a file that holds a format 2 disk, for the images the tests keep and
** for a disk copied off a system.  Not part of the product: tools/ and
** test/host/f2check.sh build and run it.
**
**   cc -std=gnu99 -O1 -Iinclude '-Dasm(x)=' tools/ufsfsck-host.c \
**       src/ufsfsckf.c -o ufsfsck-host
**   ufsfsck-host [-r] [-v] [-b BLOCK] [-w WORKBYTES] IMAGE
**
** -r repairs (the file is rewritten), -v prints a line for each pass, -b is
** the record size of the image (4096 or 8192).  The exit code is the one the
** batch step ends with: 0 clean, 4 repaired, 8 findings left, 12 not checked.
*/

#include "ufsfsck.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct img {
    FILE     *fp;
    unsigned  bsz;
} IMG;

static int
img_read(void *arg, unsigned rec, void *buf)
{
    IMG *i = (IMG *)arg;

    if (fseek(i->fp, (long)rec * (long)i->bsz, SEEK_SET) != 0) return 1;
    return fread(buf, 1, i->bsz, i->fp) == i->bsz ? 0 : 1;
}

static int
img_write(void *arg, unsigned rec, void *buf)
{
    IMG *i = (IMG *)arg;

    if (fseek(i->fp, (long)rec * (long)i->bsz, SEEK_SET) != 0) return 1;
    return fwrite(buf, 1, i->bsz, i->fp) == i->bsz ? 0 : 1;
}

static void
show(void *arg, const char *line)
{
    (void)arg;
    printf("%s\n", line);
}

int
main(int argc, char **argv)
{
    UFSFSCK_RES res;
    UFSFSCK_IO  io;
    IMG         img;
    unsigned    flags = 0U, work = 0U, bsz = 4096U;
    long        len;
    int         i, rc;

    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-r") == 0) flags |= UFSFSCK_REPAIR;
        else if (strcmp(argv[i], "-v") == 0) flags |= UFSFSCK_VERBOSE;
        else if (strcmp(argv[i], "-b") == 0 && i + 1 < argc) bsz = (unsigned)atoi(argv[++i]);
        else if (strcmp(argv[i], "-w") == 0 && i + 1 < argc) work = (unsigned)atoi(argv[++i]);
        else { fprintf(stderr, "usage: ufsfsck-host [-r] [-v] [-b BLOCK] [-w WORKBYTES] IMAGE\n"); return 12; }
    }
    if (i != argc - 1) {
        fprintf(stderr, "usage: ufsfsck-host [-r] [-v] [-b BLOCK] [-w WORKBYTES] IMAGE\n");
        return 12;
    }
    img.bsz = bsz;
    img.fp  = fopen(argv[i], (flags & UFSFSCK_REPAIR) ? "r+b" : "rb");
    if (!img.fp) { perror(argv[i]); return 12; }
    fseek(img.fp, 0L, SEEK_END);
    len = ftell(img.fp);
    io.read  = img_read;
    io.write = img_write;
    io.arg   = &img;
    rc = ufsfsck_run(&io, (unsigned)(len / (long)bsz), bsz, flags, work, show,
                     NULL, &res);
    printf("reads %u, writes %u, heap %u, work %u\n", res.reads, res.writes,
           res.heap, res.work);
    fclose(img.fp);
    return rc;
}
