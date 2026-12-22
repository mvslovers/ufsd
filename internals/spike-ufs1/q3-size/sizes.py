#!/usr/bin/env python3
"""Read the cc370 assembler output, the as370 symbol tables and the ld370 load
maps that build-cc370.sh left in raw/ and write the size tables.

Function size = distance between a function's prologue label and the next one
(code, literal pool and page table of that function; the last one runs to the
end of the object's section as ld370 laid it out).  Frame = FRAME= of the
function's PDPPRLG (the DSA it takes on the stack).  Call graph = the
`L 15,=A(label)` / `L 15,=V(name)` loads that precede each BALR 14,15.

Usage: sizes.py RAWDIR   (prints markdown tables, writes RAWDIR/sizes.tsv)
"""
import re
import sys
import os

raw = sys.argv[1]
objs = ["ffsalloc", "ffsbal", "ffscg", "ffsmkfs"]


def mangle_ok(s):
    return s


def read_sym(path):
    labels = {}
    with open(path) as f:
        for ln in f:
            if ln.startswith("#"):
                continue
            c = ln.rstrip("\n").split("\t")
            if len(c) >= 10 and c[8] == "1" and c[3] != "ABS" and c[4] == "1":
                labels[c[0]] = int(c[1])
    return labels


def parse_s(path):
    """-> list of dict(name, label, frame, static, calls[(kind,target)])"""
    funcs = []
    cur = None
    pend = None
    with open(path) as f:
        lines = f.read().split("\n")
    i = 0
    while i < len(lines):
        ln = lines[i]
        m = re.match(r"\* (X-func|Function) (\S+?)(?:,F\d+)? prologue", ln)
        if m:
            static = m.group(1) == "Function"
            lab = lines[i + 1].split()[0]
            fr = re.search(r"FRAME=(\d+)", lines[i + 1])
            cur = dict(name=m.group(2), label=lab, frame=int(fr.group(1)),
                       static=static, calls=[])
            funcs.append(cur)
        m = re.match(r"\s+L\s+15,=([AV])\((\S+)\)", ln)
        if m and cur is not None:
            cur["calls"].append((m.group(1), m.group(2)))
        i += 1
    return funcs


def read_map(path):
    secs = []  # (origin, length, source)
    total = None
    with open(path) as f:
        for ln in f:
            m = re.match(r"LD370 MAP .*ENTRY \S+ \S+\s+LENGTH ([0-9A-F]+)", ln)
            if m:
                total = int(m.group(1), 16)
            m = re.match(r"\s+PC\s+([0-9A-F]{6})\s+([0-9A-F]{6})\s+(.*)$", ln)
            if m:
                secs.append((int(m.group(1), 16), int(m.group(2), 16),
                             m.group(3).strip()))
    return total, secs


rows = []
graph = {}      # label/name -> (frame, callees)
extern_frame = {}
allfuncs = {}
for o in objs:
    sym = read_sym(os.path.join(raw, o + ".sym"))
    fs = parse_s(os.path.join(raw, o + ".s"))
    _, secs = read_map(os.path.join(raw, "FFSDRV.map" if o != "ffsmkfs"
                                    else "FFSFMT.map"))
    seclen = [s for s in secs if os.path.basename(s[2]).startswith(o + ".o")]
    assert len(seclen) == 1, (o, seclen)
    end = seclen[0][1]
    pts = [(sym[fn["label"]], fn) for fn in fs]
    pts.sort(key=lambda x: x[0])
    for k, (v, fn) in enumerate(pts):
        nxt = pts[k + 1][0] if k + 1 < len(pts) else end
        fn["size"] = nxt - v
        fn["obj"] = o
        rows.append(fn)
    allfuncs[o] = fs
    # object-local label -> name
    loc = {fn["label"]: fn["name"] for fn in fs}
    for fn in fs:
        callees = []
        for kind, t in fn["calls"]:
            callees.append(loc.get(t, t))
        fn["callees"] = callees

# map the mangled external names (FFS@CGGE) back to function names
mang = {}
for fn in rows:
    if not fn["static"]:
        mang[fn["label"]] = fn["name"]
byname = {fn["name"]: fn for fn in rows}
for fn in rows:
    fn["callees"] = [mang.get(c, c) for c in fn["callees"]]


# calls through a function pointer cannot be read from the assembler:
# ffs_hashalloc calls its `fn` argument, which is ffs_alloccg or ffs_nodealloccg
# (the target depends on who called ffs_hashalloc: ffs_valloc passes
# ffs_nodealloccg, every block allocation passes ffs_alloccg)


def depth(name, seen=()):
    fn = byname.get(name)
    if fn is None or name in seen:
        return 0, [name]
    best = (0, [])
    callees = set(fn["callees"])
    if name == "ffs_hashalloc":
        callees.add("ffs_nodealloccg" if "ffs_valloc" in seen else "ffs_alloccg")
    for c in sorted(callees):
        d, p = depth(c, seen + (name,))
        if d > best[0] or (d == best[0] and len(p) > len(best[1])):
            best = (d, p)
    return fn["frame"] + best[0], [name] + best[1]


out = []
tsv = open(os.path.join(raw, "sizes.tsv"), "w")
tsv.write("object\tfunction\tstatic\tbytes\tframe\n")
for o in objs:
    tot = 0
    out.append("\n### %s.o\n" % o)
    out.append("| function | scope | bytes | stack frame |")
    out.append("|---|---|---:|---:|")
    for fn in [r for r in rows if r["obj"] == o]:
        out.append("| `%s` | %s | %d | %d |" % (
            fn["name"], "static" if fn["static"] else "public", fn["size"],
            fn["frame"]))
        tsv.write("%s\t%s\t%d\t%d\t%d\n" % (o, fn["name"], fn["static"],
                                            fn["size"], fn["frame"]))
        tot += fn["size"]
    out.append("| **section total** | | **%d** | |" % tot)
groups = [
    ("Cylinder group choice", ["ffs_hashalloc", "ffs_blkpref", "ffs_dirpref"]),
    ("Block and fragment allocation", ["ffs_alloc", "ffs_alloccg",
     "ffs_alloccgblk", "ffs_fragextend", "ffs_mapsearch", "ffs_realloccg"]),
    ("Free, bitmap and run helpers", ["ffs_blkfree", "ffs_fragacct",
     "blkbits", "runmask", "isblock", "setblock", "clrblock", "count_blk",
     "count_frag", "count_cyl"]),
    ("Inode allocation", ["ffs_valloc", "ffs_vfree", "ffs_nodealloccg"]),
]
out.append("\n### Grouped by task\n")
out.append("| task | bytes |")
out.append("|---|---:|")
sub = 0
for title, names in groups:
    s = sum(byname[n]["size"] for n in names)
    sub += s
    out.append("| %s | %d |" % (title, s))
out.append("| **allocation part (ffsalloc.o)** | **%d** |" % sub)
for o, title in (("ffsbal", "File block mapping and free (ffsbal.o)"),
                 ("ffscg", "Mount, group cache, sync (ffscg.o)")):
    out.append("| %s | %d |" % (title, sum(r["size"] for r in rows if r["obj"] == o)))
out.append("| **allocator + mapping + cache** | **%d** |" % sum(
    r["size"] for r in rows if r["obj"] in ("ffsalloc", "ffsbal", "ffscg")))
out.append("\n### Deepest call chains (frames summed; calls through the I/O "
           "callbacks and into libc are not followed)\n")
out.append("| entry | stack bytes | chain |")
out.append("|---|---:|---|")
for e in ["ffs_alloc", "ffs_realloccg", "ffs_blkfree", "ffs_valloc",
          "ffs_vfree", "ffs_balloc", "ffs_free_all", "ffs_mount",
          "ffs_sync", "ffs_mkfs"]:
    d, p = depth(e)
    out.append("| `%s` | %d | %s |" % (e, d, " > ".join(p)))
print("\n".join(out))
