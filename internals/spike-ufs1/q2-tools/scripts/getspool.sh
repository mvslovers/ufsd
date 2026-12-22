#!/bin/bash
# getspool.sh JOBNAME JOBID OUTDIR   fetch all spool files of a job of the throwaway container (loopback only)
set -euo pipefail
case "${MBT_TARGET_MVSMF_URL:-}" in
    http://127.0.0.1:*|http://localhost:*) ;;
    *) echo "getspool: MBT_TARGET_MVSMF_URL must be loopback" >&2; exit 2 ;;
esac
jobname=$1 jobid=$2 out=$3
auth="$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD"
url=$MBT_TARGET_MVSMF_URL/zosmf/restjobs/jobs
h=(-H "X-CSRF-ZOSMF-HEADER: 1")
mkdir -p "$out"
echo "$jobname $jobid" > "$out/job.txt"
curl -s -u "$auth" "${h[@]}" "$url/$jobname/$jobid" | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))' >> "$out/job.txt"
curl -s -u "$auth" "${h[@]}" "$url/$jobname/$jobid/files" |
  python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"], f.get("stepname","-"))' |
while read id dd step; do
    curl -s -u "$auth" "${h[@]}" "$url/$jobname/$jobid/files/$id/records" > "$out/$id.$step.$dd.txt"
done
