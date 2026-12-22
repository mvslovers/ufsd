#!/bin/sh
# Control: size of format 1's allocation code, built the same way (cc370 -O1,
# the project's own flags, mbt build) and read from the ld370 map of UFSD.
# Run from anywhere; writes raw/format1-map.txt.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
LIB=${CC370_LIB:-$HOME/.local/cc370/lib}
cd "$ROOT"
mbt build --all >/dev/null
OBJS=$(ls build/ufsd*.o | grep -v -e ufsdclnp -e 'ufsd#ssi' | tr '\n' ' ')
ld370 -L"$LIB" -e @@CRT0 $OBJS -lcc370rt -lc -lc --ac 1 --rent --reus \
      --name UFSDX --map /tmp/ufsd-format1.map -o /tmp/UFSDX >/dev/null
{ head -1 /tmp/ufsd-format1.map
  grep -E 'build/ufsd#(sbl|ino|blk)\.o' /tmp/ufsd-format1.map
} | sed "s#$LIB#<cc370>/lib#g" > "$HERE/raw/format1-map.txt"
cat "$HERE/raw/format1-map.txt"
