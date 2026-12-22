#!/bin/sh
# Regenerate every number in RESULT.md. Needs gcc (host tests), cc370 + as370 +
# ld370 + libc370 (sizes), python3. Usage: ./run-all.sh CORPUS_DIR...
# (the corpora are the directory trees waste.py reads; RESULT.md names them)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
cd "$HERE"
mkdir -p raw
make clean >/dev/null
make test > raw/host-test.txt 2>&1 || { tail -20 raw/host-test.txt; exit 1; }
tail -1 raw/host-test.txt
./build-cc370.sh > raw/build.log 2>&1
gcc -std=gnu99 -Wall -Wextra -Werror -O1 -o ffsgeom ffsgeom.c ffsmkfs.c
./ffsgeom > raw/geometry.tsv
gcc -std=gnu99 -Wall -Wextra -Werror -O1 -o ffslimits ffslimits.c ffsmkfs.c
./ffslimits > raw/group-limits.txt
python3 memsize.py raw raw/geometry.tsv > raw/memsize.md
[ $# -gt 0 ] && python3 waste.py "$@" > raw/waste.md
echo done
