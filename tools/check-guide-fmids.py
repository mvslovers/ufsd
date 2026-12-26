#!/usr/bin/env python3
"""check-guide-fmids: the guides name every FMID that the release deletes.

`[smp] delete` in mbt.toml is the list of releases that this one replaces.
The removal jobs and the APPLY report in the guides repeat it by hand. An id
that is missing there stays in the SMP inventory after the removal, and no
return code says so. This check compares, for every id of the list:

  - each ++VER ... DELETE( ) statement of a job in the removal guides
  - each UCLIN step (DEL SYSMOD) and each LIST step (CDS and ACDS) there
  - the status report of a first install in the installation guides

It also refuses a card of these jobs that is longer than 71 columns.

Usage: tools/check-guide-fmids.py [ROOT]
Exit 0: clean, 1: a guide does not match mbt.toml.
"""
import os
import re
import sys
import tomllib

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(
    os.path.dirname(os.path.abspath(__file__)))
REMOVAL = ["docs/uninstall.md", "docs/books/guide/ug-remove.typ"]
REPORTS = ["docs/installation.md", "docs/books/ex/ug-install/apply-new.txt"]
MAXCOL = 71


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def job_steps(text):
    """(line number, step name, step text) of the jobs in fenced blocks."""
    for block in re.finditer(r"```[a-z]*\n(.*?)```", text, re.S):
        body = block.group(1)
        if not re.match(r"//\w+ +JOB ", body):
            continue
        for step in re.finditer(r"^//(\w+) +EXEC .*?(?=^//\w+ +EXEC |\Z)",
                                body, re.S | re.M):
            line = text.count("\n", 0, block.start(1) + step.start()) + 1
            yield line, step.group(1), step.group(0)


def main():
    with open(os.path.join(ROOT, "mbt.toml"), "rb") as f:
        want = tomllib.load(f)["smp"]["delete"]
    errors = []

    def compare(where, what, found):
        missing = [i for i in want if i not in found]
        if missing:
            errors.append(f"{where}: {what} without {', '.join(missing)}")

    for rel in REMOVAL:
        seen = {"DELETE": 0, "DEL": 0, "LIST": 0}
        for line, name, step in job_steps(read(rel)):
            where = f"{rel}:{line}: step {name}"
            smp = False
            for m in re.finditer(r"^\+\+VER\(\w+\) DELETE\((.*?)\)", step,
                                 re.S | re.M):
                compare(where, "++VER DELETE", re.findall(r"\w+", m.group(1)))
                seen["DELETE"] += 1
                smp = True
            dels = re.findall(r"^ *DEL SYSMOD\((\w+)\) \.", step, re.M)
            if dels:
                compare(where, "UCLIN", dels)
                seen["DEL"] += 1
                smp = True
            lists = re.findall(r"^ *LIST +(CDS|ACDS) +SYSMOD\((\w+)\)", step,
                               re.M)
            if lists:
                for zone in ("CDS", "ACDS"):
                    compare(where, f"LIST {zone}",
                            [i for z, i in lists if z == zone])
                seen["LIST"] += 1
                smp = True
            if smp:
                for card in step.splitlines():
                    if len(card) > MAXCOL:
                        errors.append(f"{where}: card longer than {MAXCOL} "
                                      f"columns: {card}")
        # A job the patterns no longer recognize must not pass as clean.
        for what, count in seen.items():
            if not count:
                errors.append(f"{rel}: no {what} statement found in any job")

    for rel in REPORTS:
        compare(rel, "status report (DELETED FUNCTION)",
                re.findall(r"^(\w+) +DELETED +FUNCTION", read(rel), re.M))

    for e in errors:
        print(e)
    if errors:
        print(f"check-guide-fmids: {len(errors)} difference(s) from "
              "[smp] delete in mbt.toml")
        return 1
    print(f"check-guide-fmids: {len(REMOVAL) + len(REPORTS)} files name all "
          f"{len(want)} deleted FMIDs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
