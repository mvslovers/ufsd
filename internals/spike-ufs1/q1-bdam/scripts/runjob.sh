#!/bin/bash
# runjob.sh JCLFILE OUTDIR
#
# Submit a job to the mvsMF of a throwaway container (MBT_TARGET_MVSMF_*
# from `eval "$(mvsce-target status NAME)"`), wait for it, and write every
# spool file to OUTDIR.  Refuses anything but a loopback address: this spike
# runs in a container of its own and nowhere else.
set -euo pipefail
jcl=$1 out=$2
case "${MBT_TARGET_MVSMF_URL:-}" in
    http://127.0.0.1:*|http://localhost:*) ;;
    *) echo "runjob: MBT_TARGET_MVSMF_URL must be loopback" >&2; exit 2 ;;
esac
mkdir -p "$out"
auth="$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD"
url=$MBT_TARGET_MVSMF_URL/zosmf/restjobs/jobs
h=(-H "X-CSRF-ZOSMF-HEADER: 1")
resp=$(curl -s -u "$auth" "${h[@]}" -H "Content-Type: text/plain" \
       --data-binary @"$jcl" -X PUT "$url")
jobname=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobname"])')
jobid=$(echo "$resp" | python3 -c 'import json,sys; print(json.load(sys.stdin)["jobid"])')
echo "$jobname $jobid" > "$out/job.txt"
echo "submitted $jobname $jobid" >&2
while :; do
    st=$(curl -s -u "$auth" "${h[@]}" "$url/$jobname/$jobid" |
         python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["status"], d.get("retcode"))')
    case "$st" in OUTPUT*) break ;; esac
    sleep 5
done
echo "$st" >> "$out/job.txt"
echo "$jobname $jobid $st" >&2
curl -s -u "$auth" "${h[@]}" "$url/$jobname/$jobid/files" |
  python3 -c 'import json,sys
for f in json.load(sys.stdin): print(f["id"], f["ddname"], f.get("stepname","-"))' |
while read id dd step; do
    curl -s -u "$auth" "${h[@]}" "$url/$jobname/$jobid/files/$id/records" \
        > "$out/$id.$step.$dd.txt"
done
