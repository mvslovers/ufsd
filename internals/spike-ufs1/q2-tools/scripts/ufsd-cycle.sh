#!/bin/bash
# ufsd-cycle.sh MEMBER OUTFILE
# In the throwaway container: stop a running UFSD, start it with SYS2.PARMLIB(MEMBER),
# wait for READY or a stop, write the console lines of that start to OUTFILE, then list
# the mounts.  Needs MBT_TARGET_* of the container in the environment.
set -euo pipefail
here=$(dirname "$0"); m=$1; out=$2
"$here/console.sh" "/P UFSD" 1 >/dev/null || true; sleep 10
"$here/console.sh" "/S UFSD,M=$m" 1 >/dev/null; sleep 15
"$here/console.sh" "" 600 | sed -n "/S UFSD,M=$m/,\$p" > "$out"
"$here/console.sh" "/F UFSD,MOUNT LIST" 1 >/dev/null; sleep 3
"$here/console.sh" "" 600 | sed -n '/F UFSD,MOUNT LIST/,$p' | tail -8 >> "$out"
cat "$out"
