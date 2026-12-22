#!/bin/bash
# measure.sh CONTAINER JCLFILE OUTDIR
#
# runjob.sh plus what the host and Hercules were doing around the job:
# load average of the Docker host, the container's CPU shares, and the
# cckd statistics of Hercules (track cache hits and misses) before and after.
# Needs MBT_TARGET_* of the container in the environment.
set -euo pipefail
c=$1 jcl=$2 out=$3
here=$(dirname "$0")
mkdir -p "$out"

snap() {
    {
        echo "date $(date -u +%FT%TZ)"
        echo "loadavg $(cat /proc/loadavg)"
        echo "cpus $(nproc)"
        echo "cpushares $(docker inspect "mvsce-$c" --format '{{.HostConfig.CpuShares}}')"
        curl -s -u "$MBT_TARGET_HERCULES_USER:$MBT_TARGET_HERCULES_PASSWORD" \
            "$MBT_TARGET_HERCULES_URL/cgi-bin/tasks/syslog?command=cckd+stats&msgcount=14" |
            sed 's/<[^>]*>//g' | grep 'HHC00347I' | sed 's/^HHC00347I *//'
    } > "$out/$1"
}

snap host-before.txt
"$here/runjob.sh" "$jcl" "$out"
snap host-after.txt
