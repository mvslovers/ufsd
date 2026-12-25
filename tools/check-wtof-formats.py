#!/usr/bin/env python3
"""check-wtof-formats: every console message uses a conversion wtof() can do.

Since libc370 2.30.0, wtof() and its relatives format with a small formatter of
their own, not with vsnprintf(). It does %d %i %u %x %X %o %p %c %s %%, the
flags - 0 + space #, a width and a precision (also *), and the length modifiers
h hh l z t. Anything else (%e %f %g %a, %ll, %j, %L, %n) is written to the
console as it stands in the format. The compiler's format check accepts those,
so this script is what refuses them.

Every call in SOURCES is looked at. A format that is not a string literal cannot
be checked and fails too. A message that needs one of the other conversions is
formatted with snprintf() first and passed on with wtof("%s", buf).

Usage: tools/check-wtof-formats.py
Exit 0: clean, 1: a format the console formatter cannot do.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# test/host is left out: its files define wtof() themselves, on the host.
SOURCES = ["src/**/*.[ch]", "client/**/*.[ch]", "include/**/*.h",
           "test/mvs/**/*.[ch]", "test/common/**/*.h"]

# Function -> position of its format argument (include/mvs/wto.h of libc370)
FORMAT_ARG = {"wtof": 0, "vwtof": 0, "wtorf": 2, "vwtorf": 2, "wtodumpf": 2}
CALL = re.compile(r"\b(%s)\s*\(" % "|".join(FORMAT_ARG))

# Comments, and the literals a comment opener may stand in
TOKEN = re.compile(r'/\*.*?\*/|//[^\n]*'
                   r'|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
STRING = re.compile(r'"((?:\\.|[^"\\\n])*)"')

# %[flags][width][.precision][length]conversion
CONVERSION = re.compile(r"%([-+ #0]*)(\*|\d*)(\.(?:\*|\d*))?"
                        r"(hh|h|ll|l|j|z|t|L)?(.?)", re.S)


def blank(text):
    return re.sub(r"[^\n]", " ", text)


def unsupported(fmt):
    """The conversions of one format that wtof() does not do."""
    bad = []
    for m in CONVERSION.finditer(fmt):
        length, conv = m.group(4), m.group(5)
        if m.group(0) == "%%":
            continue
        if conv and conv in "diuxXop" and length not in ("ll", "j", "L"):
            continue
        if conv and conv in "cs" and length is None:
            continue
        bad.append(m.group(0))
    return bad


def arguments(code, masked, start):
    """The arguments of the call whose '(' ends at start. masked is code with
    the insides of the literals blanked, so brackets and commas count."""
    args, depth, begin = [], 0, start
    for i in range(start, len(masked)):
        c = masked[i]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            if depth == 0:
                args.append(code[begin:i])
                return args
            depth -= 1
        elif c == "," and depth == 0:
            args.append(code[begin:i])
            begin = i + 1
    return args


def check(text):
    """(number of calls, [(line, what is wrong)]) for one source text."""
    code = TOKEN.sub(lambda m: m.group(0) if m.group(0)[0] in "\"'"
                     else blank(m.group(0)), text)
    masked = TOKEN.sub(lambda m: m.group(0)[0] + blank(m.group(0)[1:-1])
                       + m.group(0)[-1], code)
    calls, found = 0, []
    for m in CALL.finditer(masked):
        calls += 1
        line = masked.count("\n", 0, m.start()) + 1
        args = arguments(code, masked, m.end())
        n = FORMAT_ARG[m.group(1)]
        arg = args[n].strip() if n < len(args) else ""
        if not arg or STRING.sub("", arg).strip():
            found.append((line, "%s: the format is not a string literal"
                          % m.group(1)))
            continue
        fmt = "".join(STRING.findall(arg))
        for conv in unsupported(fmt):
            found.append((line, "%s: \"%s\" in \"%s\"" % (m.group(1), conv, fmt)))
    return calls, found


# (source text, number of findings): a scanner that stops seeing calls or
# conversions must not report a clean tree.
SELF_TEST = [
    ('wtof("A %d %i %u %x %X %o %p %c %s %% B");', 0),
    ('wtof("%-12.12s %08X %+d %# x %*.*s %hhu %hd %lu %zu %td", a);', 0),
    ('/* wtof("%f") */ // wtof("%f")\nputs("wtof(x)");', 0),
    ('wtof("/* %s, (" "%d) */", s, n);', 0),
    ('wtof("%f %e %g %a %F %E %G %A", x);', 8),
    ('wtof("%lld %llu %llX %jd %Lf %n", x);', 6),
    ('wtof("A %d"\n     " %.2f", n, x);', 1),
    ('wtof("%ls %q 100%", x);', 3),
    ('wtof(msg);', 1),
    ('wtof("A " VERSION);', 1),
    ('wtorf(reply, sizeof(reply), "%f", x);', 1),
    ('wtodumpf(p, f(a, b), "%llu", x);', 1),
]


def main():
    for text, want in SELF_TEST:
        got = len(check(text)[1])
        if got != want:
            print(f"check-wtof-formats: self-test failed, {got} finding(s) "
                  f"instead of {want}: {text!r}")
            return 1

    files = sorted({f for p in SOURCES
                    for f in glob.glob(os.path.join(ROOT, p), recursive=True)})
    calls = bad = 0
    for path in files:
        with open(path, encoding="latin-1") as f:
            n, found = check(f.read())
        calls += n
        for line, what in found:
            print(f"{os.path.relpath(path, ROOT)}:{line}: {what}")
            bad += 1
    if bad:
        print(f"check-wtof-formats: {bad} format(s) wtof() cannot do")
        return 1
    if not calls:
        print("check-wtof-formats: no wtof() call found, nothing was checked")
        return 1
    print(f"check-wtof-formats: {calls} call(s) clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
