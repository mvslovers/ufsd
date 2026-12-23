#!/usr/bin/env python3
"""Measure UFSD's storage and check it against the budget in internals/plan-2.0.md.

What it measures (everything on the host, no MVS needed)
--------------------------------------------------------
Code       Length of every load module, from `ld370 --map`: UFSD, UFSDSVC
           (the SVC routine, loaded into CSA), UFSDCLNP, UFSFMT, UFSFSCK, and the client library
           (client/libufs.o, linked into every consumer).  Split into UFSD's
           own objects and what autocall pulls from libc370.
Control    sizeof() of every control block, as cc370 lays it out: a probe
blocks     file is compiled with `cc370 -S` and the DC constants are read from
           the assembler text.  The host compiler is not used for sizes.
Heap       libc370's malloc() is one GETMAIN of (size + 8) rounded up to a
           multiple of 64 (src/mvs/storage/@@getm.asm, libc370 2.24.1; the
           same rounding is in getmain()).  heap() below applies it, so a
           4,096-byte block is asked for as 4,160.  MVS then hands out whole
           4 KB pages for such a request: measured on MVS 3.8j (see
           --mvs-probe), consecutive malloc(4096) blocks lie 8,192 bytes
           apart, malloc(4088) 4,096.  vsize() is that address-space cost.
Frames     Stack frame of every function (`PDPPRLG ... FRAME=n` in the
           `cc370 -S` output) and every writable or large data area
           (`DS XLn`), per object.
Sites      Every malloc/calloc/realloc/getmain in src/ and client/, with the
           size expression, so a new buffer shows up in a diff of this output.
Peaks      With --peaks: the server's heap high-water mark per request, from a
           host build of the real file layer over a RAM volume, with every
           allocation of the server sources counted as heap() would.

The budget (LIMITS) is the table in "Memory budget" of internals/plan-2.0.md.
`--check` exits 1 when a measured value is over its limit; a step B or step C
PR quotes this output.

Usage: tools/mem-budget.py [--check] [--json] [--peaks]
       tools/mem-budget.py --mvs-probe > tstmbgm.c   print the MVS heap probe (C)
       run from anywhere inside the repository; needs mbt, cc370, ld370 on
       PATH.  --peaks also needs gcc.  It rebuilds build/ (mbt clean first).
"""

import argparse
import glob
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def _max_disks():
    """UFSD_MAX_DISKS, the slots of the table of mounted filesystems."""
    with open(os.path.join(ROOT, "include", "ufsd.h")) as fh:
        m = re.search(r"^#define\s+UFSD_MAX_DISKS\s+(\d+)", fh.read(), re.M)
    return int(m.group(1))


MAX_DISKS = _max_disks()

def heap(n):
    """Bytes libc370 malloc()/calloc()/getmain() takes from MVS for n bytes."""
    return (n + 8 + 63) & ~63


def vsize(n):
    """Address space MVS gives a malloc(n): whole 4 KB pages once the request
    no longer shares a page with another (measured, --mvs-probe); below two
    blocks to a page it is packed, and heap() is the cost."""
    h = heap(n)
    return h if h <= 2048 else -(-h // 4096) * 4096


# Names used in more than one place
K_UFSD = "code.UFSD"
K_SLOT = "sess.slot"
K_UFS = "sess.ufs"
K_DISK = "mount.disk"
K_DCB = "mount.dcb"
K_TABLE = "mount.table"
K_ANCHOR = "csa.anchor"
K_REQPOOL = "csa.reqpool"
K_BUFPOOL = "csa.bufpool"
K_TRACE = "csa.trace"
K_SVC = "code.UFSDSVC"
K_MTOTAL = "mount.total"
H_UFSD = "ufsd.h"
H_LIBUFS = "libufs.h"
H_OSIO = "mvs/osio.h"


# What the plan measured Ist against: one fixed commit of main, the one that
# completes step A (FTRUNCATE, #214, is in) and carries the first code of step
# B (reading format 2, #233).  UFSD 2.0.0 ships steps A, B and C together (ufsd#258), so no
# release tag stands for it.  BASE_UFSD and BASE_LIBUFS are the module lengths
# of this commit, measured on it with this script's own link step
# (ld370 --map), not carried over.  To move the base, build the new commit,
# measure it the same way and change all three lines; the limits below follow.
BASE_COMMIT = "7755f3eb388dd30fd77901db43a560279ea6be93"
BASE_UFSD = 199048
BASE_LIBUFS = 26816

# The absolute code limits.  UFSD: the board's fixed upper bound for 2.0.0
# (2026-12-23), 242,576 bytes: the 172,944 of b6cce58 plus step B at most 57,344
# plus step C at most 12,288.  It is a total, so it does not move with the base
# commit above.  libufs: the plan's allowance of 25,000 + 4,096 at b6cce58,
# moved only by what FTRUNCATE (#214, step A) added: the length at 829b404, the
# commit before its merge, was 26,384, that of BASE_COMMIT is 26,816.
LIMIT_UFSD = 242576
LIMIT_LIBUFS = 29096 + (BASE_LIBUFS - 26384)

# The limits of internals/plan-2.0.md, "Memory budget": a measured figure must
# not exceed its value.  The figure names are the keys of figures().
LIMITS = {
    K_UFSD:              LIMIT_UFSD,           # 242,576
    "code.libufs":       LIMIT_LIBUFS,         # 29,528
    K_SLOT:              556 + 72,             # identity: uid, gid, 16 groups
    K_UFS:               320,
    "sess.client":       320,
    "file.gft":          40,                   # 64-bit position, lock state
    "start.flk.req":     4080,                 # the lock table, one allocation (C.6)
    "file.fd":           8,
    "file.client":       8256,                 # UFSFILE, as asked for
    K_DISK:              768,
    K_DCB:               128,
    K_TABLE:             16,
    "mount.table.all":   64 * 16,              # 64 mounts in UFSD_STC (plan, C.7)
    "start.config.stack": 128,                 # UFSD_CONFIG: not the table of statements
    "start.config.table": 11904,               # 63 x 188 asked for, heap, start-up only
    "mount.total.f2":    912 + 12288,          # format 2, one cached group (as one allocation)
    "dir.client.per_entry": 112,               # "no growth", names apart
    K_ANCHOR:            192,
    # 304 of step B, +8 for the JES job id a session open carries (#228), +8
    # for the ECB and the state the SVC routine needs (C1, #287: the caller's
    # WAIT target cannot be a caller-supplied address), +72 for the identity
    # stamped in a request (C2).  The SVC routine replaces the 28,240 bytes of
    # the SSI router (code.UFSDSVC below).
    K_REQPOOL:           heap(32 * (304 + 8 + 8 + 72)),         # 12,608
    K_SVC:               4096,                 # the SVC routine in CSA (C.8)
    K_BUFPOOL:           65664,
    K_TRACE:             4160,
    "request.peak.max":  8 * 4160,             # eight block buffers
    "request.peak.f2":   8 * 4160,             # the same, measured on a format 2 disk (write path)
    "bc.default.vm":     9 * 4096,             # 8 buffers: nine pages, one allocation
    "bc.max.vm":         65 * 4096,            # 64 buffers: 65 pages
    # Format 2: the fixed part of one mount, and the one cache of all mounts
    "f2.fixed.req":      4088,                 # one allocation, one page
    "f2.fixed.vm":       4096,
    "cgc.default.vm":    10 * 4096,            # 8 group buffers + indirect buffer
    "cgc.max.vm":        66 * 4096,            # 64 group buffers + indirect buffer
    "f2.mounts64.vm":    64 * (4096 + 912) + 10 * 4096,   # nothing grows per mount
    "frame.max":         4096,                 # no stack frame above 4 KB
    "data.max":          4096,                 # no static data area above 4 KB
}


def run(cmd, cwd=ROOT, check=True):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True)
    if check and p.returncode != 0:
        sys.exit("mem-budget: %s failed (rc %d):\n%s"
                 % (" ".join(cmd[:3]), p.returncode, p.stdout[-2000:]))
    return p.stdout


# ------------------------------------------------------------------
# Build, and the exact commands mbt uses
# ------------------------------------------------------------------

def build_commands():
    """mbt clean, then mbt build --all -v; return the cc370 and ld370 lines."""
    run(["mbt", "clean"])
    out = run(["mbt", "build", "--all", "-v"])
    cc, ld = [], []
    for line in out.splitlines():
        if line.startswith("cc370 "):
            cc.append(shlex.split(line))
        elif line.startswith("ld370 "):
            ld.append(shlex.split(line))
    if not cc or not ld:
        sys.exit("mem-budget: mbt build -v printed no cc370/ld370 commands")
    return cc, ld


INCLUDES = ["-I", "include", "-I", ".mbt/include", "-I", ".mbt"]


def asm_for(cc, tmp):
    """Compile every source again with -S; return {source: assembler text}."""
    asm = {}
    for cmd in cc:
        src = cmd[cmd.index("-c") + 1]
        args = [a for a in cmd if a not in ("-MMD", "-MP")]
        i = args.index("-c")
        args[i] = "-S"
        o = args.index("-o")
        s = os.path.join(tmp, os.path.basename(src) + ".s")
        args[o + 1] = s
        run(args)
        with open(s) as f:
            asm[src] = f.read()
    return asm, INCLUDES


def link_maps(ld, tmp):
    """Re-run each ld370 with --map; return {module: parsed map}."""
    maps = {}
    for cmd in ld:
        name = cmd[cmd.index("-o") + 1].split("/")[-1]
        args = [a for a in cmd if a != "-iebcopy"]
        o = args.index("-o")
        mp = os.path.join(tmp, name + ".map")
        args[o:o + 2] = ["--map", mp, "-o", os.path.join(tmp, name + ".lm")]
        run(args)
        maps[name] = parse_map(open(mp).read())
    return maps


def parse_map(text):
    m = re.match(r"LD370 MAP\s+(\S+)\s+ENTRY\s+\S+\s+\S+\s+LENGTH\s+([0-9A-F]+)",
                 text)
    own = lib = 0
    members = []
    for line in text.splitlines():
        s = re.match(r"\s+PC\s+([0-9A-F]+)\s+([0-9A-F]+)\s+(.*)", line)
        if not s:
            continue
        n = int(s.group(2), 16)
        src = s.group(3)
        if "(" in src:
            lib += n
        else:
            own += n
        members.append((src.split()[0], n))
    return {"length": int(m.group(2), 16), "own": own, "lib": lib,
            "members": members}


# ------------------------------------------------------------------
# Control block sizes
# ------------------------------------------------------------------

# (label, header, C type).  The last column of the plan table says where each
# is used.
SIZEOF = [
    ("UFSD_DISK",      H_UFSD, "UFSD_DISK"),
    ("UFSD_BCACHE",    H_UFSD, "UFSD_BCACHE"),
    ("UFSD_BCSLOT",    H_UFSD, "UFSD_BCSLOT"),
    ("UFSD_CGCACHE",   H_UFSD, "UFSD_CGCACHE"),
    ("UFSD_CGSLOT",    H_UFSD, "UFSD_CGSLOT"),
    ("UFSD_CGDISK",    H_UFSD, "UFSD_CGDISK"),
    ("UFSD_SB",        H_UFSD, "UFSD_SB"),
    ("UFSD_F2",        H_UFSD, "UFSD_F2"),
    ("UFSD_MOUNTPT",   H_UFSD, "UFSD_MOUNTPT"),
    ("UFSD_MOUNT_CFG", H_UFSD, "UFSD_MOUNT_CFG"),
    ("UFSD_CONFIG",    H_UFSD, "UFSD_CONFIG"),
    ("UFSD_STC",       H_UFSD, "UFSD_STC"),
    ("UFSD_SESSION",   H_UFSD, "UFSD_SESSION"),
    ("UFSD_FD",        H_UFSD, "UFSD_FD"),
    ("UFSD_UFS",       H_UFSD, "UFSD_UFS"),
    ("UFSD_GFILE",     H_UFSD, "UFSD_GFILE"),
    ("UFSD_FLKTAB",    H_UFSD, "UFSD_FLKTAB"),
    ("UFSD_ANCHOR",    H_UFSD, "UFSD_ANCHOR"),
    ("UFSREQ",         H_UFSD, "UFSREQ"),
    ("UFSBUF",         H_UFSD, "UFSBUF"),
    ("UFSD_TRACE",     H_UFSD, "UFSD_TRACE"),
    ("UFS",            H_LIBUFS, "UFS"),
    ("UFSFILE",        H_LIBUFS, "UFSFILE"),
    ("UFSDDESC",       H_LIBUFS, "UFSDDESC"),
    ("UFSDLIST",       H_LIBUFS, "UFSDLIST"),
    ("LIBUFS_DIRCENT", H_LIBUFS, "LIBUFS_DIRCENT"),
    ("DCB",            H_OSIO, "DCB"),
]


def struct_sizes(incl, tmp):
    res = {}
    for hdr in (H_UFSD, H_LIBUFS, H_OSIO):
        items = [x for x in SIZEOF if x[1] == hdr]
        src = os.path.join(tmp, "sz_%s.c" % hdr.replace("/", "_").replace(".", "_"))
        with open(src, "w") as f:
            f.write('#include "%s"\n' % hdr if hdr != H_OSIO
                    else "#include <%s>\n" % hdr)
            f.write("const unsigned szs[] = {%s};\n"
                    % ", ".join("sizeof(%s)" % x[2] for x in items))
        out = os.path.join(tmp, os.path.basename(src) + ".s")
        run(["cc370", "-O1", "-std=gnu99"] + incl + ["-S", src, "-o", out])
        vals = [int(v) for v in re.findall(r"DC\s+F'(\d+)'", open(out).read())]
        if len(vals) != len(items):
            sys.exit("mem-budget: sizeof probe for %s gave %d values, wanted %d"
                     % (hdr, len(vals), len(items)))
        for x, v in zip(items, vals):
            res[x[0]] = v
    return res


# ------------------------------------------------------------------
# Frames, data areas, allocation sites
# ------------------------------------------------------------------

FUNC_RE = re.compile(r"\* (?:Function (\S+?),|X-func (\S+) prologue)")
FRAME_RE = re.compile(r"PDPPRLG .*FRAME=(\d+)")
XVAR_RE = re.compile(r"\* X-var (\S+)")
LABEL_RE = re.compile(r"(\S+)\s+EQU\s+\*")
DS_RE = re.compile(r"\s+DS\s+XL(\d+)")


def scan_asm(src, text, frames, data):
    """One assembler file: every frame size with its function, every `DS XLn`
    with the label before it."""
    func, label = "?", None
    for line in text.splitlines():
        m = FUNC_RE.match(line)
        if m:
            func = m.group(1) or m.group(2)
        m = FRAME_RE.search(line)
        if m:
            frames.append((int(m.group(1)), src, func))
        m = XVAR_RE.match(line)
        if m:
            label = m.group(1)
        m = LABEL_RE.match(line)
        if m and not m.group(1).startswith("@@"):
            label = m.group(1)
        m = DS_RE.match(line)
        if m:
            data.append((int(m.group(1)), src, label or "?"))


def frames_and_data(asm):
    frames, data = [], []
    for src, text in asm.items():
        scan_asm(src, text, frames, data)
    frames.sort(reverse=True)
    data.sort(reverse=True)
    return frames, data


SITE = re.compile(r"\b(malloc|calloc|realloc|getmain)\s*\(")


def alloc_sites():
    sites = []
    for path in sorted(glob.glob(os.path.join(ROOT, "src", "*.c")) +
                       glob.glob(os.path.join(ROOT, "client", "libufs.c"))):
        rel = os.path.relpath(path, ROOT)
        with open(path, errors="replace") as f:
            for n, line in enumerate(f, 1):
                s = line.strip()
                if s.startswith(("/*", "*", "**", "//")):
                    continue
                m = SITE.search(line)
                if m:
                    sites.append((rel, n, s))
    return sites


# ------------------------------------------------------------------
# Per-request heap peaks (host build over the real file layer)
# ------------------------------------------------------------------

SHIM_C = r"""
/* Counts the server's heap use inside one ufsd_fil_dispatch() call, as
** libc370 would hand it out: every request is rounded to (n + 8) up to 64. */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "ufsd.h"

#define MAGIC 0x4D42554CU
typedef struct hdr { unsigned magic, size, counted, pad; } HDR;   /* 16 bytes */

extern void *__real_malloc(size_t);
extern void *__real_calloc(size_t, size_t);
extern void *__real_realloc(void *, size_t);
extern void  __real_free(void *);
extern int   __real_ufsd_fil_dispatch(UFSD_ANCHOR *, UFSD_SESSION *, UFSREQ *,
                                      char *, unsigned *);

static int      armed;
static unsigned live, peak, nlive, npeak, vlive, vpeak;
static struct { unsigned calls, peak, npeak, vpeak; } tab[256];

static unsigned heap(size_t n) { return (unsigned)((n + 8 + 63) & ~(size_t)63); }
static unsigned vsize(size_t n)
{
    unsigned h = heap(n);
    return h <= 2048 ? h : (h + 4095) / 4096 * 4096;
}

static void *grab(size_t n, int zero)
{
    HDR *h = (HDR *)(zero ? __real_calloc(1, n + sizeof(HDR))
                          : __real_malloc(n + sizeof(HDR)));
    if (!h) return NULL;
    h->magic = MAGIC; h->size = (unsigned)n; h->counted = (unsigned)armed;
    if (armed) {
        live += heap(n); nlive++; vlive += vsize(n);
        if (vlive > vpeak) vpeak = vlive;
        if (live > peak) peak = live;
        if (nlive > npeak) npeak = nlive;
    }
    return h + 1;
}

void *__wrap_malloc(size_t n)  { return grab(n, 0); }
void *__wrap_calloc(size_t a, size_t b) { return grab(a * b, 1); }

void __wrap_free(void *p)
{
    HDR *h;
    if (!p) return;
    h = (HDR *)p - 1;
    if (h->magic != MAGIC) { __real_free(p); return; }
    if (h->counted) { live -= heap(h->size); nlive--; vlive -= vsize(h->size); }
    h->magic = 0;
    __real_free(h);
}

void *__wrap_realloc(void *p, size_t n)
{
    void *q;
    HDR *h;
    if (!p) return grab(n, 0);
    h = (HDR *)p - 1;
    q = grab(n, 0);
    if (q) memcpy(q, p, h->size < n ? h->size : n);
    __wrap_free(p);
    return q;
}

int __wrap_ufsd_fil_dispatch(UFSD_ANCHOR *a, UFSD_SESSION *s, UFSREQ *req,
                             char *resp, unsigned *rlen)
{
    unsigned f = req->func & 0xFF;
    int rc;
    live = peak = nlive = npeak = vlive = vpeak = 0;
    armed = 1;
    rc = __real_ufsd_fil_dispatch(a, s, req, resp, rlen);
    armed = 0;
    tab[f].calls++;
    if (peak > tab[f].peak) tab[f].peak = peak;
    if (npeak > tab[f].npeak) tab[f].npeak = npeak;
    if (vpeak > tab[f].vpeak) tab[f].vpeak = vpeak;
    return rc;
}

void mb_report(const char *label)
{
    unsigned f;
    for (f = 0; f < 256; f++)
        if (tab[f].calls)
            printf("PEAK %s 0x%04X %u %u %u %u\n", label, f, tab[f].calls,
                   tab[f].peak, tab[f].npeak, tab[f].vpeak);
    memset(tab, 0, sizeof tab);
}
"""

PROBE_C = r"""
#include "ufsvol.h"
#include <stdio.h>

extern void mb_report(const char *);

#define BIG   (4600U * 1024U)      /* past the single indirect range at 4 KB */

static void
battery(UFS *ufs, unsigned blksize)
{
    unsigned char *buf = (unsigned char *)malloc(4096U);
    UFSFILE  *fp;
    UFSDDESC *dd;
    UFSDLIST  st;
    UFSSTATFS sf;
    char      tgt[64];
    unsigned  off, n;

    (void)blksize;
    fill(buf, 4096U, 1, 1);
    ufs_mkdir(ufs, "/w/a");
    ufs_mkdir(ufs, "/w/b");

    /* a file that reaches the double indirect block, written 4096 at a time */
    fp = ufs_fopen(ufs, "/w/a/big", "w");
    if (fp) {
        for (off = 0; off < BIG; off += 4096U)
            if (ufs_fwrite(buf, 1, 4096U, fp) < 4096U) break;
        ufs_fclose(&fp);
    }
    fp = ufs_fopen(ufs, "/w/a/big", "r");
    if (fp) {
        while ((n = ufs_fread(buf, 1, 4096U, fp)) > 0) {}
        ufs_fclose(&fp);
    }
    /* small writes and reads, below the request buffer */
    fp = ufs_fopen(ufs, "/w/a/small", "w");
    if (fp) {
        ufs_fwrite(buf, 1, 100U, fp);
        ufs_fclose(&fp);
    }
    fp = ufs_fopen(ufs, "/w/a/small", "r");
    if (fp) {
        ufs_fread(buf, 1, 100U, fp);
        ufs_fclose(&fp);
    }
    ufs_stat(ufs, "/w/a/small", &st);
    ufs_stat(ufs, "/w/a/big", &st);
    dd = ufs_diropen(ufs, "/w/a", NULL);
    if (dd) {
        while (ufs_dirread(dd) != NULL) {}
        ufs_dirclose(&dd);
    }
    ufs_link(ufs, "/w/a/small", "/w/a/hard");
    ufs_symlink(ufs, "/w/a/small", "/w/a/soft");
    ufs_readlink(ufs, "/w/a/soft", tgt, sizeof tgt);
    ufs_lstat(ufs, "/w/a/soft", &st);
    ufs_stat(ufs, "/w/a/soft", &st);
    ufs_utime(ufs, "/w/a/small", NULL, NULL);
    ufs_statfs(ufs, "/w", &sf);
    ufs_chgdir(ufs, "/w/a");
    ufs_chgdir(ufs, "/");
    ufs_rename(ufs, "/w/a/small", "/w/b/small");
    ufs_rename(ufs, "/w/a", "/w/c");
    ufs_remove(ufs, "/w/b/small");
    ufs_remove(ufs, "/w/c/hard");
    ufs_remove(ufs, "/w/c/soft");
    ufs_remove(ufs, "/w/c/big");
    ufs_rmdir(ufs, "/w/b");
    ufs_rmdir(ufs, "/w/c");
    free(buf);
}

int
main(void)
{
    UFS *ufs;

    /* chain != 0: the V7 free chain UFSFMT writes; 0: every refill is a scan */
    format(4096U, 8192U, 1, 50.0);
    ufs = ufsnew();
    if (!ufs || ufs_mkdir(ufs, "/w") != UFSD_RC_OK) return 2;
    battery(ufs, 4096U);
    ufsfree(&ufs);
    mb_report("chain");

    /* no chain: the first allocation that finds the cache empty scans the
    ** volume for free blocks (UFSD070I) */
    format(4096U, 8192U, 0, 50.0);
    ufs = ufsnew();
    if (!ufs || ufs_mkdir(ufs, "/w") != UFSD_RC_OK) return 2;
    battery(ufs, 4096U);
    ufsfree(&ufs);
    mb_report("scan");
    printf("SCANS %u\n", g_scans);
    return 0;
}
"""


PROBE2_C = r"""
/* The same for a format 2 disk: the image of TSTUFSW2 (4 KB blocks, 1 KB
** fragments, 8 MB) mounted read/write with the real allocator, block buffer
** and group cache (8 and 8 slots, the defaults).  The buffers of the two
** caches are taken at the mount, outside any request. */
#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libufs.h"
#include "ufsd.h"
#include "ufsfmt.h"
#include <ibm/mvs/iefssobh.h>
#include <mvs/subsys.h>

#define TOKEN 1U
#define BSZ   4096U
#include "ufsrig.h"

extern void mb_report(const char *);

static unsigned char *g_img;
static unsigned       g_nrec;
static UFSD_DISK      g_disk;

int ufsd_blk_read(UFSD_DISK *d, unsigned s, void *b)
{ (void)d; if (s >= g_nrec) return UFSD_RC_IO; memcpy(b, g_img + (size_t)s * BSZ, BSZ); return UFSD_RC_OK; }
int ufsd_blk_write(UFSD_DISK *d, unsigned s, void *b)
{ (void)d; if (s >= g_nrec) return UFSD_RC_IO; memcpy(g_img + (size_t)s * BSZ, b, BSZ); return UFSD_RC_OK; }
void wtof(const char *t, ...) { (void)t; }

static int
load(const char *name)
{
    char cmd[256]; FILE *fp; size_t cap = 0, len = 0, n;
    snprintf(cmd, sizeof cmd, "gzip -dc test/host/data/%s", name);
    fp = popen(cmd, "r");
    if (!fp) return 0;
    for (;;) {
        if (len + 65536U > cap) { cap = cap ? cap * 2U : 1U << 20; g_img = (unsigned char *)realloc(g_img, cap); }
        n = fread(g_img + len, 1, 65536U, fp);
        if (n == 0) break;
        len += n;
    }
    pclose(fp);
    g_nrec = (unsigned)(len / BSZ);
    return len != 0;
}

#define BIG   (4600U * 1024U)      /* past the single indirect range at 4 KB */

int
main(void)
{
    UFS *ufs;
    UFSFILE *fp;
    UFSDDESC *dd;
    UFSDLIST st;
    unsigned char *buf = (unsigned char *)malloc(4096U);
    char path[80], tgt[64];
    unsigned off, i;

    (void)rig_superblock;
    if (!load("ufs1-wtest.img.gz")) return 2;
    memset(&g_disk, 0, sizeof g_disk);
    g_disk.blksize = BSZ; g_disk.flags = UFSD_DISK_OPEN; g_disk.format = (unsigned char)UFSD_FMT_2;
    g_disk.mount_mode = UFSD_MOUNT_RW;
    strcpy(g_disk.mountpath, "/");
    if (ufsd_fs_mount(&g_disk) != UFSD_RC_OK) return 3;
    memset(&g_stc, 0, sizeof g_stc);
    g_stc.ndisks = 1; g_stc.disks[0] = &g_disk;
    g_stc.mountpt[0].pdisk = UFSD_MNT_NOPARENT;
    if (ufsd_fs_attach(&g_stc, &g_disk) != UFSD_RC_OK) return 4;
    rig_session();
    strcpy(g_sess.owner, "1000"); strcpy(g_sess.group, "100");
    ufs = ufsnew();
    if (!ufs) return 5;
    memset(buf, 0x5A, 4096U);

    ufs_remove(ufs, "/huge.bin");                    /* room */
    for (i = 0; i < 300U; i++) {
        snprintf(path, sizeof path, "/many/entry-%03u-xxxxxxxxxx", i);
        ufs_remove(ufs, path);
    }
    ufs_rmdir(ufs, "/many");
    ufs_mkdir(ufs, "/w");
    ufs_mkdir(ufs, "/w/a");
    ufs_mkdir(ufs, "/w/b");
    /* a file that reaches the double indirect block, written 4096 at a time */
    fp = ufs_fopen(ufs, "/w/a/big", "w");
    if (fp) {
        for (off = 0; off < BIG; off += 4096U)
            if (ufs_fwrite(buf, 1, 4096U, fp) < 4096U) break;
        ufs_fclose(&fp);
    }
    /* small appends: the tail of a file moves */
    fp = ufs_fopen(ufs, "/w/a/tail", "w");
    for (i = 0; fp && i < 40U; i++) { ufs_fwrite(buf, 1, 300U, fp); ufs_fsync(fp); }
    if (fp) {
        ufs_ftruncate(fp, 5000U);
        ufs_ftruncate(fp, 90000U);
        ufs_fclose(&fp);
    }
    /* a directory that grows past its first block: every entry is a FOPEN */
    for (i = 0; i < 120U; i++) {
        snprintf(path, sizeof path, "/w/b/entry-%04u-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", i);
        fp = ufs_fopen(ufs, path, "w");
        if (fp) { ufs_fwrite(buf, 1, 100U, fp); ufs_fclose(&fp); }
    }
    ufs_link(ufs, "/w/a/tail", "/w/a/hard");
    ufs_symlink(ufs, "tail", "/w/a/fast");
    memset(tgt, 'q', 63); tgt[63] = 0;
    ufs_symlink(ufs, tgt, "/w/a/slow");
    ufs_utime(ufs, "/w/a/tail", NULL, NULL);
    ufs_stat(ufs, "/w/a/big", &st);
    dd = ufs_diropen(ufs, "/w/b", NULL);
    if (dd) { while (ufs_dirread(dd) != NULL) {} ufs_dirclose(&dd); }
    fp = ufs_fopen(ufs, "/w/a/big", "r");
    if (fp) { while (ufs_fread(buf, 1, 4096U, fp) > 0) {} ufs_fclose(&fp); }
    ufs_rename(ufs, "/w/a/tail", "/w/b/tail");
    ufs_rename(ufs, "/w/a", "/w/c");
    ufs_remove(ufs, "/w/c/big");                    /* the double indirect tree */
    ufs_remove(ufs, "/w/c/hard");
    ufs_remove(ufs, "/w/c/fast");
    ufs_remove(ufs, "/w/c/slow");
    for (i = 0; i < 120U; i++) {
        snprintf(path, sizeof path, "/w/b/entry-%04u-xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", i);
        ufs_remove(ufs, path);
    }
    ufs_remove(ufs, "/w/b/tail");
    ufs_rmdir(ufs, "/w/b");
    ufs_rmdir(ufs, "/w/c");
    ufsfree(&ufs);
    mb_report("f2");
    return 0;
}
"""


def peaks(tmp):
    """Heap high-water mark per request code, from a host build of the real
    file layer (the sources of test TSTUFSBA) over a RAM volume."""
    import tomllib
    with open(os.path.join(ROOT, "mbt.toml"), "rb") as f:
        srcs = tomllib.load(f)["test"]["TSTUFSBA"]["sources"]
    srcs = [s for s in srcs if not s.startswith("test/")]
    probe = os.path.join(tmp, "mbprobe.c")
    shim = os.path.join(tmp, "mbshim.c")
    open(probe, "w").write(PROBE_C)
    open(shim, "w").write(SHIM_C)
    exe = os.path.join(tmp, "mbprobe")
    wraps = ["-Wl,--wrap=%s" % n for n in
             ("malloc", "calloc", "realloc", "free", "ufsd_fil_dispatch")]
    run(["gcc", "-std=gnu99", "-O1", "-w"] + INCLUDES +
        ["-Dasm(x)=", "-I", "test/host/include", "-I", "test/host",
         probe, shim] + srcs + wraps + ["-o", exe])
    out = run([exe])
    # format 2: the real write path of ufsd#u1*.c over an image (TSTUFSW2)
    with open(os.path.join(ROOT, "mbt.toml"), "rb") as f:
        srcs2 = tomllib.load(f)["test"]["TSTUFSW2"]["sources"]
    srcs2 = [x for x in srcs2 if not x.startswith("test/")]
    probe2 = os.path.join(tmp, "mbprobe2.c")
    open(probe2, "w").write(PROBE2_C)
    exe2 = os.path.join(tmp, "mbprobe2")
    run(["gcc", "-std=gnu99", "-O1", "-w"] + INCLUDES +
        ["-Dasm(x)=", "-I", "test/host/include", "-I", "test/host",
         probe2, shim] + srcs2 + wraps + ["-o", exe2])
    out += run([exe2])
    names = {}
    for m in re.finditer(r"#define\s+UFSREQ_(\w+)\s+0x([0-9A-Fa-f]+)U",
                         open(os.path.join(ROOT, "include", H_UFSD)).read()):
        names[int(m.group(2), 16)] = m.group(1)
    res = {}
    for line in out.splitlines():
        m = re.match(r"PEAK (\w+) 0x([0-9A-F]+) (\d+) (\d+) (\d+) (\d+)", line)
        if m:
            code = int(m.group(2), 16)
            nm = names.get(code, "0x%02X" % code)
            if m.group(1) == "scan":
                nm += "+scan"
            elif m.group(1) == "f2":
                nm += "+f2"
            res[nm] = {"calls": int(m.group(3)), "peak": int(m.group(4)),
                       "allocs": int(m.group(5)), "pages": int(m.group(6))}
    return res


# ------------------------------------------------------------------
# The numbers of the plan table
# ------------------------------------------------------------------

def figures(mod, sz):
    """Every value the plan's table quotes, computed from the measurements.
    ".req" is what UFSD asks malloc/getmain for (heap()); ".vm" the address
    space MVS gives for it (vsize())."""
    f = {}
    f[K_UFSD] = mod["UFSD"]["length"]
    f["code.UFSD.own"] = mod["UFSD"]["own"]
    f["code.UFSD.libc"] = mod["UFSD"]["lib"]
    f[K_SVC] = mod["UFSDSVC"]["length"]
    f["code.UFSDCLNP"] = mod["UFSDCLNP"]["length"]
    f["code.UFSFMT"] = mod["UFSFMT"]["length"]
    f["code.UFSFSCK"] = mod["UFSFSCK"]["length"]
    f["code.libufs"] = mod["libufs"]["length"]

    # Start-up allocations (UFSD private region)
    f["start.sessions.req"] = heap(64 * sz["UFSD_SESSION"])
    f["start.sessions.vm"] = vsize(64 * sz["UFSD_SESSION"])
    f["start.gft.req"] = heap(256 * sz["UFSD_GFILE"])
    f["start.gft.vm"] = vsize(256 * sz["UFSD_GFILE"])
    f["start.flk.req"] = heap(sz["UFSD_FLKTAB"])        # FLOCK: 16 parked waiters
    f["start.flk.vm"] = vsize(sz["UFSD_FLKTAB"])
    # CSA, subpool 241 (page granularity there is not measured)
    f[K_ANCHOR] = heap(sz["UFSD_ANCHOR"])
    f[K_REQPOOL] = heap(32 * sz["UFSREQ"])
    f[K_BUFPOOL] = heap(16 * sz["UFSBUF"])
    f[K_TRACE] = heap(256 * sz["UFSD_TRACE"])
    f["csa.total"] = (f[K_ANCHOR] + f[K_REQPOOL] + f[K_BUFPOOL]
                      + f[K_TRACE] + f[K_SVC])

    # The block buffer (ufsdbc.h): one for all mounts, format 2 only.  One
    # allocation: header + slots + 8 bytes of alignment + n records.
    f["bc.header"] = sz["UFSD_BCACHE"] - sz["UFSD_BCSLOT"]
    f["bc.slot"] = sz["UFSD_BCSLOT"]
    for tag, n in (("default", 8), ("max", 64)):
        req = f["bc.header"] + n * (sz["UFSD_BCSLOT"] + 4096) + 8
        f["bc.%s.req" % tag] = heap(req)
        f["bc.%s.vm" % tag] = vsize(req)

    # Format 2: the fixed part of a mount (worst case: 128 groups, 2 GB) and the
    # one cache of all mounts
    f["f2.fixed.req"], f["f2.fixed.vm"] = fmt2_fixed(128)
    f["cgc.header"] = (sz["UFSD_CGCACHE"] - sz["UFSD_CGSLOT"]
                       - CG_MAXDISK * sz["UFSD_CGDISK"])
    f["cgc.disks"] = CG_MAXDISK * sz["UFSD_CGDISK"]
    f["cgc.slot"] = sz["UFSD_CGSLOT"]
    for tag, n in (("default", CG_DEFBUF), ("max", CG_MAXBUF), ("min", 1)):
        f["cgc.%s.req" % tag], f["cgc.%s.vm" % tag] = cg_cache(n, sz)

    # One mounted filesystem, format 1
    f[K_DISK] = heap(sz["UFSD_DISK"])
    f[K_DCB] = heap(sz["DCB"])
    f[K_TABLE] = 4 + sz["UFSD_MOUNTPT"]          # disks[] + mountpt[]
    f[K_MTOTAL] = f[K_DISK] + f[K_DCB] + f[K_TABLE]
    # format 2 (read only, step B): the geometry of the superblock, one
    # allocation, on top of the above.  No cylinder group data is held.
    f["mount.f2"] = heap(sz["UFSD_F2"])
    f["mount.total.f2"] = f[K_MTOTAL] + f["mount.f2"]
    f["f2.mounts64.vm"] = 64 * (f["f2.fixed.vm"] + f[K_MTOTAL]) + f["cgc.default.vm"]
    # the table of mounted filesystems inside UFSD_STC (a local of main()):
    # disks[] and mountpt[], one entry each for every slot
    f["mount.table.all"] = MAX_DISKS * f[K_TABLE]
    # the start-up read of UFSDPRM: UFSD_CONFIG is a stack local of
    # ufsd_ufs_init, the MOUNT statements are one heap table (grown 8, 16, 32,
    # at most UFSD_MAX_DISKS - 1 entries) that is freed before the first request
    f["start.config.stack"] = sz["UFSD_CONFIG"]
    f["start.config.table"] = heap((MAX_DISKS - 1) * sz["UFSD_MOUNT_CFG"])
    f["start.config.table.vm"] = vsize((MAX_DISKS - 1) * sz["UFSD_MOUNT_CFG"])

    # One session
    f[K_SLOT] = sz["UFSD_SESSION"]                 # preallocated, 64 slots
    f[K_UFS] = heap(sz["UFSD_UFS"])
    f["sess.server"] = f[K_SLOT] + f[K_UFS]
    f["sess.client"] = heap(sz["UFS"])

    # One open file
    f["file.gft"] = sz["UFSD_GFILE"]                    # preallocated, 256
    f["file.fd"] = sz["UFSD_FD"]                        # preallocated, 64/sess
    f["file.client"] = heap(sz["UFSFILE"])
    f["file.client.vm"] = vsize(sz["UFSFILE"])
    # what ufs_diropen keeps of an entry, without its name (the names are one
    # buffer, strlen + 1 each); ufs_dirread builds one UFSDLIST in the handle
    f["dir.client.per_entry"] = sz["LIBUFS_DIRCENT"]
    f["dir.client.handle"] = heap(sz["UFSDDESC"])
    return f


# Format 2 (internals/spike-ufs1/q3-size/RESULT.md, section 5): the in-core
# state of one mounted filesystem is struct ffs without its group buffers and
# indirect buffer, 1,416 bytes (the in-core superblock is 1,380 of them), plus
# 16 bytes per cylinder group, rounded up to a fragment.  The group buffers and
# the one indirect buffer are not per mount: they live in the cache of all
# mounts (plan-2.0.md, "The group cache"), whose sizes are cc370's sizeof of
# include/ufsdcg.h.  The fixed part is not measured on production code, which
# does not exist yet.
F2_STATE = 1416
CG_DATA = 4096           # one group buffer = one block (fs_cgsize <= fs_bsize)
CG_DEFBUF = 8            # default of CGBUF()
CG_MAXBUF = 64           # hard bound of CGBUF()
CG_MAXDISK = 64          # mounts the cache has a table entry for


def fmt2_fixed(groups, fsize=1024):
    """The fixed part of one format 2 mount: (asked for, address space)."""
    cssize = -(-16 * groups // fsize) * fsize
    req = F2_STATE + cssize
    return req, vsize(req)


def cg_cache(n, sz):
    """The group cache of all mounts, one allocation: header, the table of
    mounts, n slots (the first is in sizeof(UFSD_CGCACHE)), 8 bytes of
    alignment, n group buffers and the one indirect buffer, as
    ufsd_cg_size() asks for it.  (asked for, address space)"""
    req = (sz["UFSD_CGCACHE"] + (n - 1) * sz["UFSD_CGSLOT"] + 8
           + (n + 1) * CG_DATA)
    return req, vsize(req)


def profile(f, mounts=6, sessions=8):
    """What a small site pays, in address space (private region), as UFSD
    stands and as the limits allow.  CSA and client storage are separate."""
    now = {
        "UFSD load module": f[K_UFSD],
        "session and file tables": f["start.sessions.vm"] + f["start.gft.vm"],
        "%d mounts (format 1)" % mounts: mounts * f[K_MTOTAL],
        "%d sessions" % sessions: sessions * f[K_UFS],
        "one write request in flight (6 block buffers)": 6 * vsize(4096),
        "block buffer, shared (format 2 only)": 0,
        "group cache, shared (format 2 only)": 0,
    }
    lim = {
        "UFSD load module": LIMITS[K_UFSD],
        "session and file tables": vsize(64 * 628) + vsize(256 * 40)
                                   + vsize(4080) + vsize(36856),
        "%d mounts (format 2, fixed part)" % mounts:
            mounts * (f["f2.fixed.vm"] + f[K_MTOTAL]),
        "%d sessions" % sessions: sessions * f[K_UFS],
        "one write request in flight (8 block buffers)": 8 * vsize(4096),
        "block buffer, shared (format 2 only)": f["bc.default.vm"],
        "group cache, shared (format 2 only)": f["cgc.default.vm"],
    }
    return now, lim


# ------------------------------------------------------------------
# Report
# ------------------------------------------------------------------

def report(mod, sz, f, frames, data, sites):
    out = []
    p = out.append
    p("== Code (bytes, ld370 --map) ==")
    for n in ("UFSD", "UFSDSVC", "UFSDCLNP", "UFSFMT", "UFSFSCK", "libufs"):
        m = mod[n]
        p("  %-9s %8d  (own objects %d, libc370 %d)"
          % (n, m["length"], m["own"], m["lib"]))
    p("  UFSD, own objects, largest:")
    for n, src in sorted(((n, s) for s, n in mod["UFSD"]["members"]
                         if "libc" not in s), reverse=True)[:8]:
        p("    %7d  %s" % (n, src))
    p("")
    p("== Control blocks (bytes, cc370; heap = asked for, vm = address space) ==")
    for label, _, _ in SIZEOF:
        p("  %-15s %6d   heap %6d   vm %6d"
          % (label, sz[label], heap(sz[label]), vsize(sz[label])))
    p("")
    p("== Derived figures ==")
    for k in sorted(f):
        p("  %-24s %8d" % (k, f[k]))
    p("")
    p("== Format 2 mount, fixed part (one allocation; no group buffer, no indirect buffer) ==")
    p("  volume groups   asked for   address space")
    for g in (17, 33, 96, 128):
        req, vm = fmt2_fixed(g)
        p("  %6d          %6d        %6d" % (g, req, vm))
    p("")
    p("== Group cache of all mounts (one allocation, CGBUF(n); %d header + %d table of mounts"
      % (f["cgc.header"], f["cgc.disks"]))
    p("   + n x %d + %d indirect buffer + 8) =="
      % (f["cgc.slot"] + CG_DATA, CG_DATA))
    p("  group buffers   asked for   address space")
    for n in (1, 2, 4, CG_DEFBUF, 16, CG_MAXBUF):
        req, vm = cg_cache(n, sz)
        p("  %6d%s         %7d       %7d" % (n, "*" if n == CG_DEFBUF else " ", req, vm))
    p("  * the default")
    p("")
    p("== Format 2 mounts, fixed part + format 1 part + the one cache (address space) ==")
    p("  mounts   shared cache   (one cache of 2 groups per mount, before 2026-12-22)")
    for m in (1, 6, 16, 64):
        shared = m * (f["f2.fixed.vm"] + f[K_MTOTAL]) + f["cgc.default.vm"]
        # the per-mount design: the spike's formula at 17 groups, the 4,096-byte
        # indirect buffer and 2 cached groups of 3,084 in one allocation
        old = m * (vsize(F2_STATE + 4096 + 1024 + 2 * (3072 + 12))
                   + f[K_MTOTAL])
        p("  %6d   %12d   %12d" % (m, shared, old))
    p("")
    p("== Free block scan bitmap on format 1 (calloc, one bit per block) ==")
    for name, blocks in (("3350, 260 MB", 16650 * 4), ("3380, 518 MB", 13275 * 10),
                         ("3390 limit, 1535 MB", 32767 * 12)):
        p("  %-22s %7d blocks: %6d bytes, address space %6d"
          % (name, blocks, heap(-(-blocks // 8)), vsize(-(-blocks // 8))))
    p("")
    now, lim = profile(f)
    p("== Profile: 6 mounts, 8 sessions, one write in flight (address space) ==")
    p("  %-46s %9s %9s" % ("", "as built", "limit"))
    for (kn, vn), (kl, vl) in zip(now.items(), lim.items()):
        p("  %-46s %9d %9d  %s" % (kn, vn, vl, kl if kl != kn else ""))
    p("  %-46s %9d %9d" % ("sum", sum(now.values()), sum(lim.values())))
    p("")
    p("== Stack frames >= 512 bytes ==")
    for n, src, fn in frames:
        if n < 512:
            break
        p("  %6d  %-22s %s" % (n, os.path.basename(src), fn))
    p("  ufsd_ufs_init reads UFSDPRM into a stack local UFSD_CONFIG: %d bytes;"
      % f["start.config.stack"])
    p("  its %d MOUNT statements are one heap table: %d bytes asked for, %d address space,"
      % (MAX_DISKS - 1, f["start.config.table"], f["start.config.table.vm"]))
    p("  freed before the first request")
    p("  the table of mounts in UFSD_STC (a main() local): %d bytes for %d mounts"
      % (f["mount.table.all"], MAX_DISKS))
    p("")
    p("== Data areas >= 256 bytes (DS XLn in the assembler output) ==")
    big = [d for d in data if d[0] >= 256]
    for n, src, lab in big:
        p("  %6d  %-22s %s" % (n, os.path.basename(src), lab))
    if not big:
        p("  none")
    p("")
    p("== Allocation sites ==")
    for rel, n, s in sites:
        p("  %s:%d  %s" % (rel, n, s))
    return "\n".join(out)


def check(f, quiet=False):
    """Compare every figure that has a limit; return the names that are over."""
    over = []
    say = (lambda *a: None) if quiet else print
    say("")
    say("== Limits (internals/plan-2.0.md, Memory budget) ==")
    say("  base commit %s; code limits: UFSD %d, libufs %d"
        % (BASE_COMMIT[:12], LIMIT_UFSD, LIMIT_LIBUFS))
    for key in sorted(LIMITS):
        lim = LIMITS[key]
        val = f.get(key)
        if val is None:
            say("  skip %-24s not measured in this run" % key)
            continue
        ok = val <= lim
        if not ok:
            over.append(key)
        say("  %-4s %-24s %8d  (limit %d)" % ("OK" if ok else "OVER", key, val, lim))
    return over


def dirty_tree():
    """UFSD includes the build stamp; with uncommitted tracked changes it also
    carries the UFSD006W text, which adds to the module length."""
    out = run(["git", "status", "--porcelain", "--untracked-files=no"],
              check=False)
    return bool(out.strip())


MVS_PROBE_C = r"""/* Heap probe for MVS: what do consecutive malloc() blocks cost in address
** space?  Prints the commonest distance between consecutive blocks of one
** size.  Run as a batch program in a throwaway container:
**   copy to test/mvs/tstmbgm.c, add to mbt.toml
**     [test.TSTMBGM]
**     rent = false
**     host = false
**     sources = ["test/mvs/tstmbgm.c"]
**   mbt test --mvs --only TSTMBGM --target env
**   and read SYSPRINT of the batch step (lines MBGM ...). */
#include <mbtcheck.h>
#include <stdio.h>
#include <stdlib.h>

#define K 24

static void group(unsigned n)
{
    void *p[K];
    int d[K], cnt[K], nd = 0, i, j, best = 0;

    for (i = 0; i < K; i++) p[i] = malloc(n);
    for (i = 0; i + 1 < K; i++) {
        int delta = (int)((unsigned)p[i + 1] - (unsigned)p[i]);
        for (j = 0; j < nd && d[j] != delta; j++) {}
        if (j == nd) { d[nd] = delta; cnt[nd++] = 0; }
        cnt[j]++;
    }
    for (j = 1; j < nd; j++) if (cnt[j] > cnt[best]) best = j;
    printf("MBGM n=%6u first=%08X commonest step=%d (%d of %d)\n",
           n, (unsigned)p[0], d[best], cnt[best], K - 1);
    for (i = 0; i < K; i++) free(p[i]);
}

int main(void)
{
    static const unsigned sz[] = {2048, 3000, 4000, 4024, 4025, 4056, 4057,
        4088, 4089, 4096, 8184, 8185, 8192, 8228, 12280, 12288, 16376, 16384,
        32760, 32768, 35584, 0};
    unsigned i;

    for (i = 0; sz[i]; i++) group(sz[i]);
    return mbt_test_summary("TSTMBGM");
}
"""


def measure(tmp, with_peaks):
    """Build, measure, and return everything the report and the check need."""
    cc, ld = build_commands()
    asm, incl = asm_for(cc, tmp)
    mod = link_maps(ld, tmp)
    # The client library is an archive, not a module: link it alone to get
    # the length of its code.
    libdir = [x for x in ld[0] if x.startswith("-L")][0]
    mp = os.path.join(tmp, "libufs.map")
    run(["ld370", libdir, "-e", "UFSNEW", "build/libufs.o", "-lcc370rt", "-lc",
         "--map", mp, "-o", os.path.join(tmp, "libufs.lm")])
    with open(mp) as fh:
        mod["libufs"] = parse_map(fh.read())

    sz = struct_sizes(incl, tmp)
    f = figures(mod, sz)
    frames, data = frames_and_data(asm)
    f["frame.max"] = frames[0][0]
    f["data.max"] = data[0][0] if data else 0
    pk = peaks(tmp) if with_peaks else {}
    if pk:
        f["request.peak.max"] = max(v["peak"] for k, v in pk.items()
                                    if "+scan" not in k)
        f2 = [v["peak"] for k, v in pk.items() if k.endswith("+f2")]
        if f2:
            f["request.peak.f2"] = max(f2)
    return {"mod": mod, "sz": sz, "f": f, "frames": frames, "data": data,
            "sites": alloc_sites(), "pk": pk}


def print_peaks(pk):
    print("")
    print("== Server heap peak per request (host build, real file layer) ==")
    print("  asked for = heap(); pages = address space (vsize()); "
          "+scan: the volume had no free chain")
    for name, v in sorted(pk.items(), key=lambda kv: -kv[1]["peak"]):
        if v["peak"] > 4160 or name in ("FOPEN", "MKDIR", "STAT") or name.endswith("+f2"):
            print("  %-12s calls %5d  asked %6d in %d allocation(s), pages %6d"
                  % (name, v["calls"], v["peak"], v["allocs"], v["pages"]))
    print("  every other request: one block buffer, 4160 asked, 8192 pages")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true",
                    help="exit 1 when a figure is over its limit")
    ap.add_argument("--json", action="store_true", help="print the figures as JSON")
    ap.add_argument("--peaks", action="store_true",
                    help="also measure the server heap peak per request")
    ap.add_argument("--mvs-probe", action="store_true",
                    help="print the MVS heap probe (C) and exit")
    a = ap.parse_args()

    if a.mvs_probe:
        sys.stdout.write(MVS_PROBE_C)
        return 0

    for tool in ("mbt", "cc370", "ld370"):
        if subprocess.run(["which", tool], stdout=subprocess.DEVNULL).returncode:
            sys.exit("mem-budget: %s is not on PATH" % tool)

    tmp = tempfile.mkdtemp(prefix="mem-budget.")
    try:
        m = measure(tmp, a.peaks)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    f = m["f"]
    dirty = dirty_tree()
    over = check(f, quiet=True)
    if a.json:
        print(json.dumps({"sizeof": m["sz"], "figures": f, "peaks": m["pk"],
                          "frames": m["frames"][:20], "data": m["data"][:20],
                          "dirty_tree": dirty, "over": over}, indent=1))
        return 1 if (a.check and over) else 0
    if dirty:
        print("NOTE: the tree has uncommitted tracked changes; UFSD then "
              "carries the UFSD006W text and is about 72 bytes longer than "
              "the commit it is built from.\n")
    print(report(m["mod"], m["sz"], f, m["frames"], m["data"], m["sites"]))
    if m["pk"]:
        print_peaks(m["pk"])
    check(f)
    return 1 if (a.check and over) else 0


if __name__ == "__main__":
    sys.exit(main())
