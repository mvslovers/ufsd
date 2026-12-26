#!/usr/bin/env python3
"""Check that asm/ufsdsvc.asm agrees with what the C side assumes about it.

The SVC routine is assembler and reads three C structures (UFSD_ANCHOR,
UFSREQ, UFSCALL) and one more word (UFSBUF) by offset.  src/ufsd#svc.c asserts
each offset at compile time with cc370 (so the number is the one cc370 lays
out); this script compares the same numbers with the EQUs of the assembler
source, so a layout that moved in one place and not the other fails in CI
instead of in a caller's address space.  Host only, no toolchain needed.

UFSD#SVC copies the loaded module into CSA as it is: it relocates nothing and
enters the copy at its start.  So the module must hold no relocatable address
constant and its entry point must be offset 0 (ufsd#339).  The source is read
for both (no toolchain needed), but the reading knows only the usual forms of
a constant.  What decides is the object deck: the RLD and END records of
build/ufsdsvc.o show every constant, however it is written, also one a macro
generated.  The host test TSTUFSOB runs that with --object, after the build,
so it also runs in CI.

  check-svc-mirror.py              check the source, and the object if built
  check-svc-mirror.py --object     the same, and fail without the object
  check-svc-mirror.py --self-test  the check refuses a bad routine

Exit code 0 when everything agrees, 1 when something does not.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# EQU name -> (struct, member) of an offsetof, or ("sizeof", struct), or
# ("define", macro) for a constant, ("hibyte", macro) for a flag that is the
# first byte of its word, or ("const", None) for one only the
# assembler holds (checked against the value given as the last element).
MAP = {
    "ANCVER":   ("UFSD_ANCHOR", "version"),
    "ANCFLAG":  ("UFSD_ANCHOR", "flags"),
    "ANCSECB":  ("UFSD_ANCHOR", "server_ecb"),
    "ANCRQHD":  ("UFSD_ANCHOR", "req_head"),
    "ANCFREEC": ("UFSD_ANCHOR", "free_count"),
    "ANCBUFC":  ("UFSD_ANCHOR", "buf_count"),
    "ANCPOSTS": ("UFSD_ANCHOR", "stat_posts_saved"),
    "ANCSASCB": ("UFSD_ANCHOR", "server_ascb"),
    "ANCINFL":  ("UFSD_ANCHOR", "inflight"),
    "ANCRQPL":  ("UFSD_ANCHOR", "req_pool"),
    "ANCBFPL":  ("UFSD_ANCHOR", "buf_pool"),
    "REQNEXT":  ("UFSREQ", "next"),
    "REQECBP":  ("UFSREQ", "client_ecb_ptr"),
    "REQASCB":  ("UFSREQ", "client_ascb"),
    "REQFUNC":  ("UFSREQ", "func"),
    "REQTOKEN": ("UFSREQ", "session_token"),
    "REQASID":  ("UFSREQ", "client_asid"),
    "REQJOBID": ("UFSREQ", "client_jobid"),
    "REQRC":    ("UFSREQ", "rc"),
    "REQERRNO": ("UFSREQ", "errno_val"),
    "REQDLEN":  ("UFSREQ", "data_len"),
    "REQBUF":   ("UFSREQ", "buf"),
    "REQDATA":  ("UFSREQ", "data"),
    "REQECB":   ("UFSREQ", "ecb"),
    "REQSTATE": ("UFSREQ", "state"),
    "REQUSER":  ("UFSREQ", "client_user"),
    "REQCFLG":  ("UFSREQ", "client_flags"),
    "REQPDUE":  ("UFSREQ", "post_due"),
    "BUFDATA":  ("UFSBUF", "data"),
    "PLFUNC":   ("UFSCALL", "func"),
    "PLTOKEN":  ("UFSCALL", "token"),
    "PLRC":     ("UFSCALL", "rc"),
    "PLDLEN":   ("UFSCALL", "data_len"),
    "PLDATA":   ("UFSCALL", "data"),
    "PLBUFP":   ("UFSCALL", "buf_ptr"),
    "PLLEN":    ("sizeof", "UFSCALL"),
    "ANCV":     ("define", "UFSD_ANCHOR_VERSION"),
    "CFAUTH":   ("hibyte", "UFSREQ_CF_AUTH"),
    "SPARKED":  ("define", "UFSREQ_S_PARKED"),
    "SDONE":    ("define", "UFSREQ_S_DONE"),
    "SSTOP":    ("define", "UFSREQ_S_STOP"),
    "SABAND":   ("define", "UFSREQ_S_ABANDONED"),
    "SORPHAN":  ("define", "UFSREQ_S_ORPHANED"),
    "FSOPEN":   ("define", "UFSREQ_SESS_OPEN"),
    "FFREAD":   ("define", "UFSREQ_FREAD"),
    "FFWRITE":  ("define", "UFSREQ_FWRITE"),
    "RCNOREQ":  ("define", "UFSD_RC_NOREQ"),
    "RCDOWN":   ("define", "UFSD_RC_CORRUPT"),
    "RCINV":    ("define", "UFSD_RC_INVALID"),
    "DATAMAX":  ("define", "UFSREQ_MAX_INLINE"),
}


def num(text):
    text = text.strip()
    m = re.fullmatch(r"X'([0-9A-Fa-f]+)'", text)
    if m:
        return int(m.group(1), 16)
    return int(text.rstrip("Uu"), 0)


def read(path):
    with open(os.path.join(ROOT, path)) as fh:
        return fh.read()


# An address constant that needs no relocation: a number, or an absolute EQU.
# The one data word of the module, patched by UFSD after the copy.
ANCHOR_WORD = ("SVCANCH", "DC", "A(0)")
ADCON = re.compile(r"(?<![A-Z0-9_$#@])(=?)\d*([AVYQ])(?:L\d+)?\(([^()']*)\)")


def statements(asm):
    """(line number, label, operation, operands) of every statement."""
    for num_, line in enumerate(asm.splitlines(), 1):
        if not line.strip() or line.startswith(("*", ".*")):
            continue
        label = "" if line[0] == " " else line.split()[0]
        rest = line[len(label):].lstrip()
        if not rest:
            continue
        op, _, rest = rest.partition(" ")
        rest = rest.lstrip()
        # the operand field ends at the first blank outside quotes; L' is
        # the length attribute, not a quote
        quoted, end = False, len(rest)
        for i, c in enumerate(rest):
            if c == "'" and not (not quoted and i >= 1 and rest[i - 1] == "L"
                                 and (i < 2 or not rest[i - 2].isalnum())):
                quoted = not quoted
            elif c == " " and not quoted:
                end = i
                break
        yield num_, label, op, rest[:end]


def csect_labels(asm):
    """The labels that stand for a place in a CSECT."""
    labels = set()
    inside = False
    for _, label, op, operands in statements(asm):
        if op in ("CSECT", "START"):
            inside = True
        elif op == "DSECT":
            inside = False
        if inside and label and (op != "EQU" or operands.startswith("*")):
            labels.add(label)
    return labels


def relocatable(asm, equ):
    """What in the source would need relocation or move the entry point."""
    bad = []
    labels = csect_labels(asm)
    sects = []
    entry_named = False
    for num_, label, op, operands in statements(asm):
        if op in ("CSECT", "START"):
            sects.append((num_, label))
        elif op in ("ENTRY", "EXTRN", "WXTRN"):
            bad.append("line %d: %s" % (num_, op))
        elif op == "END":
            entry_named = operands == "UFSDSVC"
        elif not sects and op != "EQU":
            bad.append("line %d: %s before the CSECT" % (num_, op))
        if (label, op, operands) == ANCHOR_WORD:
            continue
        for m in ADCON.finditer(operands):
            literal, kind, value = m.groups()
            value = value.strip()
            if kind == "A" and literal == "=" \
                    and (value in equ or re.fullmatch(r"\d+|X'[0-9A-F]+'",
                                                      value)):
                continue
            # the distance between two places of the one CSECT is a number
            ends = value.split("-")
            if kind == "A" and len(ends) == 2 and set(ends) <= labels:
                continue
            bad.append("line %d: relocatable address constant %s"
                       % (num_, m.group(0)))
    if [name for _, name in sects] != ["UFSDSVC"]:
        bad.append("the one section has to be the CSECT UFSDSVC")
    if not entry_named:
        bad.append("END does not name UFSDSVC: the entry point is not offset 0")
    return bad


def relocatable_object(deck):
    """The same, read from an object deck: its RLD and END records.

    A file that is not a whole deck is a finding too: it shows nothing.
    """
    bad = []
    kinds = []
    if len(deck) % 80:
        bad.append("not an object deck: %d bytes are no number of records"
                   % len(deck))
    for i in range(0, len(deck), 80):
        card = deck[i:i + 80]
        if card[0:1] != b"\x02":
            bad.append("record %d: not an object record" % (i // 80 + 1))
            continue
        kind = card[1:4].decode("cp037")
        kinds.append(kind)
        if kind == "RLD":
            bad.append("record %d: an RLD record (a relocatable address "
                       "constant)" % (i // 80 + 1))
        elif kind == "END" and card[5:8] not in (b"\x00\x00\x00",
                                                 b"\x40\x40\x40"):
            bad.append("END record: the entry point is not offset 0")
    if "TXT" not in kinds or kinds.count("END") != 1 or kinds[-1] != "END":
        bad.append("not an object deck: TXT records and one END at its end "
                   "are expected")
    return bad


def object_findings(path, required):
    """What is wrong with the object; without it, only when it is required."""
    if not os.path.exists(path):
        return ["is missing: run mbt build --all first"] if required else []
    with open(path, "rb") as fh:
        return relocatable_object(fh.read())


def equates(asm):
    equ = {}
    for m in re.finditer(r"^(\w+)\s+EQU\s+(X'[0-9A-Fa-f]+'|\d+)", asm, re.M):
        equ[m.group(1)] = num(m.group(2))
    return equ


def self_test():
    """The check must pass the routine as it is and refuse each of these."""
    asm = read("asm/ufsdsvc.asm")
    after = "SVCGO    DS    0H\n"
    end = "         END   UFSDSVC"
    cases = {
        "DC A(label)": (after, after + "BADCON   DC    A(SVCGO)\n"),
        "DC 2A(label)": (after, after + "         DC    2A(SVCGO)\n"),
        "DC AL3(label)": (after, after + "         DC    AL3(SVCGO)\n"),
        "DC V(name)": (after, after + "         DC    V(OTHER)\n"),
        "DC Y(label)": (after, after + "         DC    Y(SVCGO)\n"),
        "=A(label)": (after, after + "         L     R1,=A(SVCGO)\n"),
        "=V(name)": (after, after + "         L     R15,=V(OTHER)\n"),
        "=A(label+n)": (after, after + "         L     R1,=A(SVCGO+4)\n"),
        "DC A(label-equate)":
            (after, after + "         DC    A(SVCGO-DATAMAX)\n"),
        "a second anchor word": (after, after + "OTHER    DC    A(0,SVCGO)\n"),
        "code before the CSECT":
            ("UFSDSVC  CSECT\n", "         DC    F'0'\nUFSDSVC  CSECT\n"),
        "a second CSECT": (end, "OTHER    CSECT\n" + end),
        "ENTRY": (end, "         ENTRY SVCGO\n" + end),
        "END names a label": (end, "         END   SVCGO"),
        "END names nothing": (end, "         END"),
    }
    bad = 0
    if relocatable(asm, equates(asm)):
        print("check-svc-mirror: self-test: the routine itself is refused")
        bad += 1
    for name, (old, new) in cases.items():
        if asm.count(old) != 1:
            print("check-svc-mirror: self-test: %s: cannot be built" % name)
            bad += 1
            continue
        src = asm.replace(old, new)
        if not relocatable(src, equates(src)):
            print("check-svc-mirror: self-test: %s is not refused" % name)
            bad += 1
    # an object deck: a text record, then an RLD record, then END at 4
    card = lambda kind, rest: (b"\x02" + kind.encode("cp037") + rest) \
        .ljust(80, b"\x40")
    txt, end = card("TXT", b""), card("END", b"\x40" * 4)
    for name, deck, want in (
            ("a clean object", txt + card("END", b"\x40" + b"\0" * 3), 0),
            ("an RLD record", txt + card("RLD", b"") + end, 1),
            ("END at 4", txt + card("END", b"\x40\x00\x00\x04"), 1),
            ("an empty file", b"", 1),
            ("no END", txt, 1),
            ("a cut record", txt + end[:40], 1),
            ("another file", b" " * 80, 2)):
        if len(relocatable_object(deck)) != want:
            print("check-svc-mirror: self-test: %s" % name)
            bad += 1
    nowhere = os.path.join(ROOT, "build", "no-such-object.o")
    if not object_findings(nowhere, True) or object_findings(nowhere, False):
        print("check-svc-mirror: self-test: a missing object")
        bad += 1
    if bad:
        return 1
    print("check-svc-mirror: self-test: %d bad routines refused" % len(cases))
    return 0


def main():
    if "--self-test" in sys.argv[1:]:
        return self_test()

    asm = read("asm/ufsdsvc.asm")
    equ = equates(asm)

    svc = read("src/ufsd#svc.c")
    off = {}
    for m in re.finditer(r"offsetof\((\w+),\s*(\w+)\)\s*==\s*(\d+)", svc):
        off[(m.group(1), m.group(2))] = int(m.group(3))
    size = {}
    for m in re.finditer(r"sizeof\((\w+)\)\s*==\s*(\d+)", svc):
        size[m.group(1)] = int(m.group(2))

    hdr = read("include/ufsd.h") + read("include/ufsdrc.h")
    defs = {}
    for m in re.finditer(r"^#define\s+(\w+)\s+(0x[0-9A-Fa-f]+|[1-9]\d*|0)U?\b", hdr, re.M):
        defs.setdefault(m.group(1), int(m.group(2), 0))

    bad = 0
    for name, (a, b) in sorted(MAP.items()):
        if name not in equ:
            print("check-svc-mirror: %s is not an EQU of asm/ufsdsvc.asm" % name)
            bad += 1
            continue
        if a == "sizeof":
            want = size.get(b)
        elif a == "define":
            want = defs.get(b)
        elif a == "hibyte":
            # a flag the assembler sets with OI on the first byte of the word
            want = defs[b] >> 24 if b in defs and defs[b] & 0x00FFFFFF == 0 \
                else None
        else:
            want = off.get((a, b))
        if want is None:
            print("check-svc-mirror: %s: no compile-time assertion for %s %s "
                  "in src/ufsd#svc.c" % (name, a, b))
            bad += 1
        elif equ[name] != want:
            print("check-svc-mirror: %s is %d in the assembler, %d in C (%s %s)"
                  % (name, equ[name], want, a, b))
            bad += 1
    found = ["asm/ufsdsvc.asm, " + s for s in relocatable(asm, equ)]
    obj = os.path.join(ROOT, "build", "ufsdsvc.o")
    found += ["build/ufsdsvc.o, " + s
              for s in object_findings(obj, "--object" in sys.argv[1:])]
    checked = "source and object" if os.path.exists(obj) else "source"
    for s in found:
        print("check-svc-mirror: %s" % s)
    if bad or found:
        return 1
    print("check-svc-mirror: %d EQUs of asm/ufsdsvc.asm agree with the C "
          "structures" % len(MAP))
    print("check-svc-mirror: nothing to relocate, entry at 0 (%s)" % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
