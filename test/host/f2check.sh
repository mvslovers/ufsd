#!/bin/sh
# f2check.sh -- let fsck_ffs judge UFSFSCK (plan-2.0 step B, #238)
#
# Builds and runs the host test TSTUFSCK with UFSCK_DUMP set, so that the image
# of each kind of damage is kept, before and after UFSFSCK's repair, and runs
# f2check.py over them: fsck_ffs -n must report the same classes of findings
# as UFSFSCK on every damaged image (the differences that are on purpose are
# listed in f2check.py), and must call every repaired image clean.
#
# fsck_ffs comes from FSCK_CMD or from the Docker image FSCK_IMAGE, as in
# f2fsck.sh. The images are 8 MB each, about 400 MB in all.
#
# usage: test/host/f2check.sh [WORKDIR]      (default: a fresh directory in $TMPDIR or /tmp)
set -e
cd "$(dirname "$0")/../.."
W=${1:-$(mktemp -d "${TMPDIR:-/tmp}/f2check.XXXXXX")}
mkdir -p "$W"
mbt test --only TSTUFSCK >/dev/null
UFSCK_DUMP=$W build/host/tstufsck > "$W/test.out" 2>&1 || { tail -20 "$W/test.out"; echo "TSTUFSCK failed"; exit 1; }
python3 -I test/host/f2check.py "$W"
