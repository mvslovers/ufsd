#!/usr/bin/env python3
"""check-book-codes: the books give each return code the number it has.

include/ufsdrc.h defines the return codes of the requests. The books repeat
the numbers by hand. This check compares the places in docs/books that name a
number together with a code, in these forms:

  - "88 (MLINK)", "76, (LOOP)", "4 (NOREQ, too many open files)" and
    "28, NOFILE" in the text, also with #cmd("UFSD_RC_MLINK") as the name
  - "UFSD_RC_PERM (84)", also inside #cmd("...")
  - the rows of the table of return codes, "[88], [0058], [MLINK]", with the
    hexadecimal value; every code that a client can get needs its row

A number that stands without the name of its code is not checked. "The user 0
(UFSD_RC_PERM)" names a user, not a return code, and is left out.

Usage: tools/check-book-codes.py [ROOT]
Exit 0: clean, 1: a book does not match include/ufsdrc.h.
"""
import os
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(
    os.path.dirname(os.path.abspath(__file__)))
HEADER = "include/ufsdrc.h"
BOOKS = "docs/books"
TABLE = "docs/books/ref/ref-lim.typ"
# Answers inside the server; no client gets them, so the table has no row.
INTERNAL = {"PARKED", "NOSTOR"}

TEXT = re.compile(r'(?<!\buser\s)\b(\d+)(?:,?\s+\(|,\s+)'
                  r'(?:#cmd\(")?(?:UFSD_RC_)?([A-Z]+)\b')
SYMBOL = re.compile(r'\bUFSD_RC_([A-Z]+)(?:"\))?\s+\((\d+)\)')
ROW = re.compile(r"\[(\d+)\],\s*\[([0-9A-F]{4})\],\s*\[([A-Z]+)\]")


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def sources():
    """The typst files of the books, without the bookmaster submodule."""
    for path, dirs, files in os.walk(os.path.join(ROOT, BOOKS)):
        dirs[:] = sorted(d for d in dirs if d != "bookmaster")
        for name in sorted(files):
            if name.endswith(".typ"):
                yield os.path.relpath(os.path.join(path, name), ROOT)


def places(text):
    """(offset, code name, number) of each number that is given with a code."""
    for m in TEXT.finditer(text):
        yield m.start(), m.group(2), int(m.group(1))
    for m in SYMBOL.finditer(text):
        yield m.start(), m.group(1), int(m.group(2))
    for m in ROW.finditer(text):
        yield m.start(), m.group(3), int(m.group(1))
        yield m.start(), m.group(3), int(m.group(2), 16)


def main():
    codes = {name: int(num) for name, num in re.findall(
        r"^#define\s+UFSD_RC_(\w+)\s+(\d+)", read(HEADER), re.M)}
    if not codes:
        print(f"{HEADER}: no return code found")
        return 1
    errors = []
    count = 0
    for rel in sources():
        text = read(rel)
        for pos, name, num in places(text):
            if name not in codes:
                continue
            count += 1
            if num != codes[name]:
                line = text.count("\n", 0, pos) + 1
                errors.append(f"{rel}:{line}: {name} is {codes[name]}, "
                              f"the book says {num}")
    rows = {m.group(3) for m in ROW.finditer(read(TABLE))}
    errors += [f"{TABLE}: no row for {name} in the table of return codes"
               for name in codes if name not in rows | INTERNAL]
    for e in errors:
        print(e)
    if errors:
        print(f"check-book-codes: {len(errors)} difference(s) from {HEADER}")
        return 1
    print(f"check-book-codes: {count} numbers in the books agree with {HEADER}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
