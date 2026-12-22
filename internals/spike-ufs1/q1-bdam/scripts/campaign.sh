#!/bin/bash
# campaign.sh CONTAINER OUTDIR FRAG NB NA BLOCKS M REPS SEEDS...
#
# One job per seed, each: RUN, then VERIFY of both data sets.  The data sets
# of `mkjobs.sh setup` must exist.  Results land in OUTDIR/run-<seed>/.
set -euo pipefail
c=$1 out=$2 frag=$3 nb=$4 na=$5 blocks=$6 m=$7 reps=$8
shift 8
here=$(dirname "$0")
for seed in "$@"; do
    stmt="RUN BLOCKS=$blocks M=$m REPS=$reps SEED=$seed FRAG=$frag NB=$nb NA=$na
VERIFY DD=DISKB RECSZ=4096 BLOCKS=$blocks FRAG=$frag N=$nb
VERIFY DD=DISKA RECSZ=$frag BLOCKS=$blocks FRAG=$frag N=$na"
    "$here/mkjobs.sh" run "$stmt" > "$out.run-$seed.jcl"
    "$here/measure.sh" "$c" "$out.run-$seed.jcl" "$out/run-$seed"
done
echo campaign done
