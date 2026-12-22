#!/bin/bash
# mkjobs.sh setup BLOCKS FRAG NB NA UNIT VOL  > setup.jcl
# mkjobs.sh probe UNIT VOL                    > probe.jcl
# mkjobs.sh run   "RUN statement"             > run.jcl
# Fills in the templates in ../jcl.  NB, NA: records per track of the 4096-byte
# and the fragment-size data set (from the PROBE lines of an earlier job).
set -euo pipefail
d=$(dirname "$0")/../jcl
case $1 in
setup)
    blocks=$2 frag=$3 nb=$4 na=$5 unit=$6 vol=$7
    k=$((4096 / frag))
    trkb=$(( (blocks + nb - 1) / nb ))
    bpt=$(( na / k ))
    trka=$(( (blocks + bpt - 1) / bpt ))
    sed -e "s/@BLOCKS@/$blocks/g" -e "s/@FRAG@/$frag/g" -e "s/@TRKB@/$trkb/g" \
        -e "s/@TRKA@/$trka/g" -e "s/@UNIT@/$unit/g" -e "s/@VOL@/$vol/g" "$d/setup.jcl.in" ;;
probe)
    # $2 unit, $3 volume
    sed -e "s/@UNIT@/$2/g" -e "s/@VOL@/$3/g" "$d/probe.jcl.in" ;;
run)
    # $2: one or more statements, separated by newlines
    awk -v stmt="$2" '/@RUNSTMT@/ { print stmt; next } { print }' "$d/run.jcl.in" ;;
esac
