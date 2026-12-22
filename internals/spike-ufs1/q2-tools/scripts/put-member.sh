#!/bin/bash
# put-member.sh DSN(MEMBER) FILE   write a text member of a data set in the throwaway container (loopback only)
set -euo pipefail
case "${MBT_TARGET_MVSMF_URL:-}" in
    http://127.0.0.1:*|http://localhost:*) ;;
    *) echo "put-member: MBT_TARGET_MVSMF_URL must be loopback" >&2; exit 2 ;;
esac
curl -s -u "$MBT_TARGET_MVSMF_USER:$MBT_TARGET_MVSMF_PASSWORD" -H "X-CSRF-ZOSMF-HEADER: 1" \
  -H "Content-Type: text/plain" -H "X-IBM-Data-Type: text" --data-binary @"$2" -X PUT \
  -w 'HTTP %{http_code}\n' "$MBT_TARGET_MVSMF_URL/zosmf/restfiles/ds/$1"
