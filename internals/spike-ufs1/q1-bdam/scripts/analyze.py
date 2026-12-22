#!/usr/bin/env python3
"""analyze.py [--md] DIR [DIR ...]   (DIRs must lie below the working directory)

Read the "R " lines of every *SYSPRINT.txt below the given directories
(one directory per job: run-1, run-2, ...) and print, per operation and
variant, blocks per second: median of all measurements, minimum and maximum
of the single measurements, and the standard deviation of the job medians.

A measurement is one "R" line: n logical blocks in `us` microseconds, so
blocks/s = n * 1e6 / us.  Measurements with errs != 0 are reported, not used.
"""
import glob, os, re, statistics, sys
from collections import defaultdict

VARS = ["B", "BX", "A1", "A2", "AX"]
OPS = ["R-seq", "R-rnd", "R-hot", "R-trk", "W-seq", "W-rnd", "FR-rnd", "FW-rnd"]
LINE = re.compile(r"^R var=(\S+) op=(\S+) rep=(\d+) n=(\d+) us=(\d+) errs=(\d+)")


def inside_cwd(d):
    """Resolve d and accept it only when it lies below the working directory
    (the script is run from the q1-bdam directory, data is under out/ or data/)."""
    root = os.path.realpath(os.getcwd())
    path = os.path.realpath(d)
    if path != root and not path.startswith(root + os.sep):
        sys.exit("analyze.py: %s is outside the working directory" % d)
    return path


def load(dirs):
    data = defaultdict(list)          # (op, var) -> [(job, rep, rate, us, n)]
    bad = []
    for arg in dirs:
        d = inside_cwd(arg)
        for f in sorted(glob.glob(os.path.join(glob.escape(d), "**", "*SYSPRINT.txt"), recursive=True)):
            job = os.path.basename(os.path.dirname(f)) or d
            for line in open(f, errors="replace"):
                m = LINE.match(line)
                if not m:
                    continue
                var, op, rep, n, us, errs = m.groups()
                n, us, errs = int(n), int(us), int(errs)
                if errs:
                    bad.append((job, var, op, rep, errs))
                    continue
                data[(op, var)].append((job, int(rep), n * 1e6 / us, us, n))
    return data, bad


def ratios(data, ref):
    """Per (op, var): median, min and max over (job, rep) of rate(var)/rate(ref),
    both measured in the same repetition of the same job a few seconds apart,
    so the load of the host cancels to a good part."""
    print("rate relative to %s, paired by job and repetition: median [min .. max]" % ref)
    print("%-7s %s" % ("op", " ".join("%-22s" % v for v in VARS)))
    for op in OPS:
        refr = {(r[0], r[1]): r[2] for r in data.get((op, ref), [])}
        if not refr:
            continue
        cells = []
        for var in VARS:
            if var == ref or not data.get((op, var)):
                cells.append("%-22s" % "-")
                continue
            q = [r[2] / refr[(r[0], r[1])] for r in data[(op, var)] if (r[0], r[1]) in refr]
            cells.append("%-22s" % ("%.2f [%.2f .. %.2f]" % (statistics.median(q), min(q), max(q))))
        print("%-7s %s" % (op, " ".join(cells)))
    print()


def markdown(data):
    """The same numbers as markdown tables, for RESULT.md."""
    print("| op | " + " | ".join(VARS) + " |")
    print("|---|" + "---|" * len(VARS))
    for op in OPS:
        if not any(data.get((op, v)) for v in VARS):
            continue
        cells = []
        for var in VARS:
            rows = data.get((op, var))
            if not rows:
                cells.append("-")
                continue
            r = [x[2] for x in rows]
            cells.append("%.0f (%.0f-%.0f)" % (statistics.median(r), min(r), max(r)))
        print("| %s | %s |" % (op, " | ".join(cells)))
    print()
    for ref in ("B", "BX"):
        print("Rate relative to %s (median of the paired ratios, min-max):\n" % ref)
        print("| op | " + " | ".join(v for v in VARS if v != ref) + " |")
        print("|---|" + "---|" * (len(VARS) - 1))
        for op in OPS:
            refr = {(r[0], r[1]): r[2] for r in data.get((op, ref), [])}
            if not refr:
                continue
            cells = []
            for var in VARS:
                if var == ref:
                    continue
                if not data.get((op, var)):
                    cells.append("-")
                    continue
                q = [r[2] / refr[(r[0], r[1])] for r in data[(op, var)] if (r[0], r[1]) in refr]
                cells.append("%.2f (%.2f-%.2f)" % (statistics.median(q), min(q), max(q)))
            print("| %s | %s |" % (op, " | ".join(cells)))
        print()


def main(dirs):
    md = False
    if dirs and dirs[0] == "--md":
        md, dirs = True, dirs[1:]
    data, bad = load(dirs)
    if md:
        markdown(data)
        return
    print("%-7s %-3s %5s %9s %9s %9s %9s %7s %7s" %
          ("op", "var", "n", "median", "min", "max", "mean", "sd%", "jobsd%"))
    for op in OPS:
        for var in VARS:
            rows = data.get((op, var))
            if not rows:
                continue
            rates = [r[2] for r in rows]
            med = statistics.median(rates)
            mean = statistics.mean(rates)
            sd = statistics.pstdev(rates) if len(rates) > 1 else 0.0
            byjob = defaultdict(list)
            for r in rows:
                byjob[r[0]].append(r[2])
            jm = [statistics.median(v) for v in byjob.values()]
            jsd = statistics.pstdev(jm) if len(jm) > 1 else 0.0
            print("%-7s %-3s %5d %9.1f %9.1f %9.1f %9.1f %6.1f%% %6.1f%%" %
                  (op, var, len(rates), med, min(rates), max(rates), mean,
                   100 * sd / mean, 100 * jsd / statistics.mean(jm)))
        print()
    ratios(data, "B")
    ratios(data, "BX")
    if bad:
        print("measurements with errors (not used):", bad)


if __name__ == "__main__":
    main(sys.argv[1:])
