#!/bin/bash
# upload-image.sh IMAGE DSN
#
# Load an image, byte for byte, into a RECFM=U BLKSIZE=4096 data set of a
# throwaway container through its mvsMF (the REST calls ufsd-utils upload makes).
# Needs MBT_TARGET_MVSMF_* of the container in the environment; refuses any
# address that is not loopback.
set -euo pipefail
img=$1 dsn=$2
case "${MBT_TARGET_MVSMF_URL:-}" in
    http://127.0.0.1:*|http://localhost:*) ;;
    *) echo "upload-image: MBT_TARGET_MVSMF_URL must be loopback" >&2; exit 2 ;;
esac
size=$(stat -c %s "$img")
[ $((size % 4096)) -eq 0 ] || { echo "image size $size is not a multiple of 4096" >&2; exit 2; }
blocks=$((size / 4096))
tracks=$(( (blocks + 3) / 4 + 4 ))         # 4 blocks of 4096 per 3350 track, plus slack
auth="$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD"
base=$MBT_TARGET_MVSMF_URL/zosmf/restfiles/ds/$dsn
h=(-H "X-CSRF-ZOSMF-HEADER: 1")
curl -s -o /dev/null -u "$auth" "${h[@]}" -X DELETE "$base" || true
echo "allocate $dsn: $tracks tracks, RECFM=U, BLKSIZE=4096"
curl -s -u "$auth" "${h[@]}" -H "Content-Type: application/json" -X POST \
     -d "{\"dsorg\":\"PS\",\"alcunit\":\"TRK\",\"primary\":$tracks,\"secondary\":0,\"recfm\":\"U\",\"lrecl\":4096,\"blksize\":4096}" \
     -w ' HTTP %{http_code}\n' "$base"
echo "upload $size bytes ($blocks blocks) in binary"
curl -s -u "$auth" "${h[@]}" -H "Content-Type: application/octet-stream" -H "X-IBM-Data-Type: binary" \
     --data-binary @"$img" -X PUT -w ' HTTP %{http_code}\n' "$base"
