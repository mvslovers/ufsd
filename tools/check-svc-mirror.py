#!/usr/bin/env python3
"""Check that asm/ufsdsvc.asm and the C structures it mirrors agree.

The SVC routine is assembler and reads three C structures (UFSD_ANCHOR,
UFSREQ, UFSCALL) and one more word (UFSBUF) by offset.  src/ufsd#svc.c asserts
each offset at compile time with cc370 (so the number is the one cc370 lays
out); this script compares the same numbers with the EQUs of the assembler
source, so a layout that moved in one place and not the other fails in CI
instead of in a caller's address space.  Host only, no toolchain needed.

Exit code 0 when every EQU matches, 1 when one does not or is missing.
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


def main():
    asm = read("asm/ufsdsvc.asm")
    equ = {}
    for m in re.finditer(r"^(\w+)\s+EQU\s+(X'[0-9A-Fa-f]+'|\d+)", asm, re.M):
        equ[m.group(1)] = num(m.group(2))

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
    if bad:
        return 1
    print("check-svc-mirror: %d EQUs of asm/ufsdsvc.asm agree with the C "
          "structures" % len(MAP))
    return 0


if __name__ == "__main__":
    sys.exit(main())
