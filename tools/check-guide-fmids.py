#!/usr/bin/env python3
"""check-guide-fmids: the guides name every FMID that the release deletes.

`[smp] delete` in mbt.toml is the list of releases that this one replaces.
The removal jobs and the APPLY report in the guides repeat it by hand. An id
that is missing there stays in the SMP inventory after the removal, and no
return code says so. This check compares, for every id of the list:

  - each ++VER ... DELETE( ) statement of a job in the removal guides
  - each UCLIN step (DEL SYSMOD) and each LIST step (CDS and ACDS) there
  - the status report of a first install in the installation guides

The list itself is checked against the version: it must name the release right
before this one, and not the FMID of this release. SMP installs nothing over a
release that the list does not name, and ends with return code 0 (ufsd#641).

It also refuses a card of these jobs that is longer than 71 columns, and a
removal job in which it does not find the statements that belong there.

Usage: tools/check-guide-fmids.py [ROOT]
Exit 0: clean, 1: a guide does not match mbt.toml, or the list is wrong.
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
# Statements in each removal job. A job in which the patterns no longer find
# them must not pass as clean.
JOBS = {"UFSDDEL": {"++VER DELETE": 1}, "UFSDUCL": {"UCLIN": 2, "LIST": 1}}


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def jobs(text):
    """(line number, job name, cards) of the jobs in fenced blocks."""
    for block in re.finditer(r"```[a-z]*\n(.*?)```", text, re.S):
        job = re.match(r"//(\w+) +JOB ", block.group(1))
        if job:
            line = text.count("\n", 0, block.start(1)) + 1
            yield line, job.group(1), block.group(1).splitlines()


def steps(line, cards):
    """(line number, step name, cards) of the steps of one job."""
    found = []
    for n, card in enumerate(cards, line):
        step = re.match(r"//(\w+) +EXEC ", card)
        if step:
            found.append((n, step.group(1), []))
        if found:
            found[-1][2].append(card)
    return found


def statements(cards):
    """(kind, statement, ids that it names) of the SMP statements of a step."""
    text = "\n".join(cards)
    found = [("++VER DELETE", "++VER DELETE", re.findall(r"\w+", ids))
             for ids in re.findall(r"^\+\+VER\(\w+\) DELETE\(([^)]*)\)", text,
                                   re.M)]
    dels = re.findall(r"^ *DEL SYSMOD\((\w+)\) \.", text, re.M)
    if dels:
        found.append(("UCLIN", "UCLIN", dels))
    lists = re.findall(r"^ *LIST +(CDS|ACDS) +SYSMOD\((\w+)\)", text, re.M)
    if lists:
        # One LIST step names every id twice, once for each zone.
        found.append(("LIST", "LIST CDS", [i for z, i in lists if z == "CDS"]))
        found.append((None, "LIST ACDS", [i for z, i in lists if z == "ACDS"]))
    return found


def missing(want, where, what, ids):
    """The error for the ids that a statement or report does not name."""
    absent = [i for i in want if i not in ids]
    return [f"{where}: {what} without {', '.join(absent)}"] if absent else []


def check_job(want, rel, line, job, cards):
    errors = []
    seen = []
    for n, name, step in steps(line, cards):
        where = f"{rel}:{n}: step {name}"
        found = statements(step)
        for kind, what, ids in found:
            seen.append(kind)
            errors += missing(want, where, what, ids)
        if found:
            errors += [f"{where}: card longer than {MAXCOL} columns: {card}"
                       for card in step if len(card) > MAXCOL]
    for kind, count in JOBS.get(job, {}).items():
        if seen.count(kind) != count:
            errors.append(f"{rel}:{line}: job {job}: {seen.count(kind)} "
                          f"{kind} statement(s) recognized, {count} expected")
    return errors


def check_removal(want, rel):
    errors = []
    names = set()
    for line, job, cards in jobs(read(rel)):
        names.add(job)
        errors += check_job(want, rel, line, job, cards)
    return errors + [f"{rel}: no job {job} found"
                     for job in JOBS if job not in names]


def check_list(version, smp):
    """The delete list against the version, by the FMID rule of mbt.

    The FMID of x.y.0 is the prefix, x, y and 0. A patch follows its own minor
    release, x.y.0 follows x.(y-1).0. The release before x.0.0 does not follow
    from the version, so there only the FMID of the release itself is checked.
    """
    major, minor, patch = map(int, version.split("-")[0].split("."))
    prefix = smp["prefix"]
    own = smp.get("fmid", f"{prefix}{major}{minor}{patch}")
    errors = []
    if own in smp["delete"]:
        errors.append(f"mbt.toml: [smp] delete names {own}, the FMID of "
                      f"{version} itself")
    if patch or minor:
        before = f"{prefix}{major}{minor if patch else minor - 1}0"
        errors += missing([before], "mbt.toml",
                          f"[smp] delete of {version}", smp["delete"])
    return errors


def main():
    with open(os.path.join(ROOT, "mbt.toml"), "rb") as f:
        conf = tomllib.load(f)
    want = conf["smp"]["delete"]
    errors = check_list(conf["project"]["version"], conf["smp"])
    for rel in REMOVAL:
        errors += check_removal(want, rel)
    for rel in REPORTS:
        errors += missing(want, rel, "status report (DELETED FUNCTION)",
                          re.findall(r"^(\w+) +DELETED +FUNCTION", read(rel),
                                     re.M))
    for e in errors:
        print(e)
    if errors:
        print(f"check-guide-fmids: {len(errors)} error(s) in or against "
              "[smp] delete in mbt.toml")
        return 1
    print(f"check-guide-fmids: {len(REMOVAL) + len(REPORTS)} files name all "
          f"{len(want)} deleted FMIDs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
