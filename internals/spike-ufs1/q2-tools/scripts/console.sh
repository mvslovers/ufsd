#!/bin/bash
# console.sh "COMMAND" [LINES]   send an MVS operator command to the throwaway container
# through the Hercules HTTP console, print the last LINES (default 40) log lines.
# console.sh "" LINES            only show the log.  Loopback only.
set -euo pipefail
case "${MBT_TARGET_HERCULES_URL:-}" in
    http://127.0.0.1:*|http://localhost:*) ;;
    *) echo "console: MBT_TARGET_HERCULES_URL must be loopback" >&2; exit 2 ;;
esac
cmd=$(python3 -c 'import sys,urllib.parse; print(urllib.parse.quote(sys.argv[1]))' "${1:-}")
n=${2:-40}
curl -s -u "$MBT_TARGET_HERCULES_USER:$MBT_TARGET_HERCULES_PASSWORD" \
  "$MBT_TARGET_HERCULES_URL/cgi-bin/tasks/syslog?command=$cmd&msgcount=$n" |
  sed 's/<[^>]*>//g' | grep -a -v '^\s*$' | grep -a -v -E '^(Hercules|<!--|document.cookie|//-->|Hercules System Log|Command:|Refresh Interval:|Only show last)'
