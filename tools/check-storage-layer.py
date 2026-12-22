#!/usr/bin/env python3
"""check-storage-layer: the requests reach the disk only through ufsdfs.h.

The files that handle requests, mount filesystems and answer operator
commands (REQUEST_FILES) must not call a format 1 storage function directly
(ufsd_blk_*, ufsd_sb_*, ufsd_ino_*, ufsd_bmap_*, ufsd_dir_*, ufsd_path_lookup),
read the superblock (->sb.) or parse a directory block (UFSD_DIRENT). They
call ufsd_fs_* instead (include/ufsdfs.h, plan-2.0 B.2).

Usage: tools/check-storage-layer.py
Exit 0: clean, 1: a file reaches around the interface.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REQUEST_FILES = ["src/ufsd#fil.c", "src/ufsd#nam.c", "src/ufsd#sym.c",
                 "src/ufsd#ini.c", "src/ufsd#cmd.c"]
FORBIDDEN = re.compile(
    r"\bufsd_(?:blk|sb|ino|bmap|dir)_\w+|\bufsd_path_lookup\b|->sb\.|\bUFSD_DIRENT\b")


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text,
                  flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def main():
    bad = 0
    for rel in REQUEST_FILES:
        with open(os.path.join(ROOT, rel), encoding="latin-1") as f:
            code = strip_comments(f.read())
        for no, line in enumerate(code.splitlines(), 1):
            m = FORBIDDEN.search(line)
            if m:
                print(f"{rel}:{no}: {m.group(0)} -- go through ufsd_fs_* "
                      f"(include/ufsdfs.h)")
                bad += 1
    if bad:
        print(f"check-storage-layer: {bad} reference(s) around the interface")
        return 1
    print(f"check-storage-layer: {len(REQUEST_FILES)} request files clean")
    return 0


if __name__ == "__main__":
    sys.exit(main())
