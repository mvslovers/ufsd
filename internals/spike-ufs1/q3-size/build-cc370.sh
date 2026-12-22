#!/bin/sh
# Build the allocator spike with cc370 and collect the raw size data.
# Usage: ./build-cc370.sh [outdir]      (default: raw/)
# Needs cc370, as370, ld370 on PATH and libc370 in the cc370 prefix.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-$HERE/raw}
LIB=${CC370_LIB:-$HOME/.local/cc370/lib}
FLAGS="-O1 -std=gnu99 -Wall -Wextra -Werror"   # the project's own flags
mkdir -p "$OUT"
cd "$OUT"
cc370 --version | head -1 > toolchain.txt
ld370 --version >> toolchain.txt
echo "flags: $FLAGS" >> toolchain.txt

for m in ffsalloc ffsbal ffscg ffsmkfs ffsdrv ffsfmtdrv ffsbase ffssize; do
    cc370 $FLAGS -I "$HERE" -c "$HERE/$m.c" -o $m.o
    cc370 $FLAGS -I "$HERE" -S "$HERE/$m.c" -o $m.s
    as370 -o $m.as.o --sym=$m.sym $m.s
    cmp $m.o $m.as.o             # -c and -S + as370 give the same object
    rm $m.as.o
done

ld370 -L"$LIB" -e @@CRT0 ffsdrv.o ffsalloc.o ffsbal.o ffscg.o -lcc370rt -lc -lc \
      --rent --reus --map FFSDRV.map -o FFSDRV
# mkfs half
ld370 -L"$LIB" -e @@CRT0 ffsfmtdrv.o ffsmkfs.o -lcc370rt -lc -lc \
      --rent --reus --map FFSFMT.map -o FFSFMT
# baseline: runtime + the libc members only
ld370 -L"$LIB" -e @@CRT0 ffsbase.o -lcc370rt -lc -lc \
      --rent --reus --map FFSBASE.map -o FFSBASE
# the same, with a stub file for the mkfs-only objects, to prove no writable data
ls -l FFSDRV FFSFMT FFSBASE *.o | awk '{print $5, $9}' > file-bytes.txt
python3 "$HERE/sizes.py" "$OUT" > sizes.md

awk '/X-var/ {n=$3} /DS +XL/ {sub("XL","",$2); print n, $2}' ffssize.s > structsizes.txt
cat structsizes.txt

# the same sources at other optimisation levels: section lengths only
: > levels.txt
for L in O0 O1 O2 Os; do
    mkdir -p lv$L
    for m in ffsalloc ffsbal ffscg ffsmkfs ffsdrv ffsfmtdrv; do
        cc370 -$L -std=gnu99 -Wall -Wextra -Werror -I "$HERE" -c "$HERE/$m.c" -o lv$L/$m.o
    done
    ld370 -L"$LIB" -e @@CRT0 lv$L/ffsdrv.o lv$L/ffsalloc.o lv$L/ffsbal.o lv$L/ffscg.o \
          -lcc370rt -lc -lc --rent --reus --map lv$L/FFSDRV.map -o lv$L/FFSDRV
    ld370 -L"$LIB" -e @@CRT0 lv$L/ffsfmtdrv.o lv$L/ffsmkfs.o -lcc370rt -lc -lc \
          --rent --reus --map lv$L/FFSFMT.map -o lv$L/FFSFMT
    for o in ffsalloc ffsbal ffscg; do
        printf '%s %s %d\n' $L $o 0x$(awk -v o="lv$L/$o.o" '$1=="PC" && $4==o {print $3}' lv$L/FFSDRV.map) >> levels.txt
    done
    printf '%s ffsmkfs %d\n' $L 0x$(awk -v o="lv$L/ffsmkfs.o" '$1=="PC" && $4==o {print $3}' lv$L/FFSFMT.map) >> levels.txt
done
cat levels.txt
# keep the toolchain location out of the committed maps
sed -i "s#$LIB#<cc370>/lib#g" ./*.map lv*/*.map
