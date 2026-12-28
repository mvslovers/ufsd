#!/bin/bash
# refuse.sh [--no-swap]
#
# STC test: a server that does not read format 2 refuses a format 2 (4.4BSD
# UFS1) data set cleanly (plan-2.0 B.3, #236).  It runs on whatever build has
# been deployed, and prints what the console says; the build that matters for
# the claim "a UFSD that does not read format 2 refuses it" is the 1.5.x
# line, and a build that reads format 2 (2.0.0) is not expected to refuse the
# first two images -- use --reads-format-2 for it (see below).
#
# Four images are made, each as its own data set, byte for byte; the first
# three from internals/spike-ufs1/q2-tools/data/ufs1-be.img.gz (makefs,
# big-endian UFS1, 2 MiB):
#
#   zero    the image as makefs wrote it (boot area all zero)
#   data    bytes 0 to 8191 hold data: a boot area that is in use
#   boot1   the first word of the boot area is 0002 FFFD, what format 1 calls
#           its boot block (the one case a format 1 server could mistake)
#   none    64 KiB of zeros: no format at all
#
# For each image:
#   1. MOUNT read-only by operator command, then MODE=RW
#   2. started as the root file system (ROOT DSN() in a PARMLIB member)
#   3. the data set is read back and must equal the image: nothing wrote
#   4. no abend on the console
# A refusal is UFSD044E (UFSD124E when the superblock check fails; UFSD041E for a
# format 1 boot block, which 2.0.0 names and does not mount, #322) for a mount,
# and UFSD061E with the end of the server for the root.
# What the console says is printed so that it can be read.
#
# Throwaway container only.  The environment is the one `mvsce-target up` /
# `mvsce-target status NAME` prints; nothing is read from ~/.mbt/targets.toml.
# From the repository root, after
#
#   eval "$(mvsce-target up NAME)"            # or `status NAME`
#   mbt build --all && mbt deploy --target env    # -> UFSD.DEV.LINKLIB
#   test/stc/refuse.sh
#   mvsce-target down NAME
#
# Unless --no-swap is given, the script stops UFSD, copies the four modules from
# UFSD.DEV.LINKLIB into the library the started task runs from, and starts it
# again.
#
# --reads-format-2   the server under test reads format 2 (2.0.0): the images
#                    "zero" and "data" are then mounted (read-only) and only
#                    checked for "image unchanged" and "no abend"; "boot1" is
#                    still a format 1 boot block; for "none" the text of
#                    UFSD044E must name what was found.
#
# Exit code: 0 all checks passed, 1 a check failed, 2 the setup failed.

set -uo pipefail

swap=1
reads2=0
for a in "$@"; do
    case "$a" in
        --no-swap) swap=0 ;;
        --reads-format-2) reads2=1 ;;
        *) echo "refuse.sh: unknown option $a" >&2; exit 2 ;;
    esac
done

here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../internals/spike-ufs1/q2-tools/data/ufs1-be.img.gz
fail=0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/refuse.XXXXXX")
# shellcheck source=test/stc/stclib.sh
. "$here/stclib.sh"
stc_env
stc_disk_access "IBMUSER.UFS1.*"

[ -f "$src" ] || die "$src is missing"
gzip -dc "$src" > "$tmp/zero.img"
python3 -I - "$tmp" <<'PY' || die "could not make the images"
import random, sys
t = sys.argv[1]
z = open(t + "/zero.img", "rb").read()
assert z[:8192] == bytes(8192), "the source image has no zero boot area"
assert z[9564:9568] == b"\x00\x01\x19\x54"
r = random.Random(236)
boot = bytes(r.randrange(256) for _ in range(8192))
assert boot[:4] != b"\x00\x02\xff\xfd"
open(t + "/data.img", "wb").write(boot + z[8192:])
open(t + "/boot1.img", "wb").write(b"\x00\x02\xff\xfd" + z[4:])
open(t + "/none.img", "wb").write(bytes(65536))
PY

variants="zero data boot1 none"
suffix=$(date +%H%M%S)
declare -A dsn
for v in $variants; do dsn[$v]=IBMUSER.UFS1.${v^^}.T$suffix; done
mem=UFSDPRMR

cleanup() {
    echo "== cleanup"
    for v in $variants; do
        console "/F UFSD,UNMOUNT PATH=/R${v^^}" 1 >/dev/null
    done
    sleep 3
    for v in $variants; do delete_ds "${dsn[$v]}"; done
    curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -X DELETE "$mvsmf/restfiles/ds/SYS2.PARMLIB($mem)" || true
    rm -rf "$tmp"
}
trap cleanup EXIT

if [ "$swap" = 1 ]; then
    swap_in
else
    wait_for "UFSD001I UFSD " 1 5 || die "UFSD is not running"
fi
console "" | grep -a -E "UFSD00[01]I" | tail -2

# f2ok VARIANT   the server reads format 2 and VARIANT is a format 2 disk
f2ok() { [ "$reads2" = 1 ] && { [ "$1" = zero ] || [ "$1" = data ]; }; }

# since TEXT   the console log from the last line that holds TEXT
since() { console "" | awk -v pat="$1" '{ l[NR] = $0; if (index($0, pat)) s = NR } END { for (i = s; i <= NR; i++) print l[i] }'; }
count_re() { console "" | grep -a -c -E -- "$1"; }
bad() { console "" | grep -a -c -E "ABEND|IEF450I|IEA9[0-9][0-9]I|SYSTEM COMPLETION CODE"; }
a0=$(bad)

for v in $variants; do
    put_image "$tmp/$v.img" "${dsn[$v]}"
done

# image_same LABEL VARIANT   read the data set back; it must be what was loaded
image_same() {
    local want got
    want=$(sha256sum < "$tmp/$2.img" | cut -d' ' -f1)
    curl -s -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "X-IBM-Data-Type: binary" \
        "$mvsmf/restfiles/ds/${dsn[$2]}" > "$tmp/back.$2"
    got=$(sha256sum < "$tmp/back.$2" | cut -d' ' -f1)
    check "$1: the image is byte-identical afterwards" "$want" "$got"
}

for v in $variants; do
    d=${dsn[$v]}
    echo
    echo "================ image $v ($d)"
    for mode in RO RW; do
        echo "== MOUNT $mode"
        w0=$(count_re "UFSD041E|UFSD044E|UFSD124E")
        m0=$(count "UFSD060I MOUNTED $d ON /R${v^^}")
        l0=$(count "UFSD068I")
        console "/F UFSD,MOUNT DSN=$d,PATH=/R${v^^},MODE=$mode" 1 >/dev/null
        sleep 12
        since "MOUNT DSN=$d,PATH=/R${v^^},MODE=$mode" | grep -a -E "UFSD|IEF|IEA|ABEND" | sed 's/^/   /'
        if f2ok "$v"; then
            check "$v $mode: mounted" 1 "$(( $(count "UFSD060I MOUNTED $d ON /R${v^^}") - m0 ))"
            console "/F UFSD,UNMOUNT PATH=/R${v^^}" 1 >/dev/null
            sleep 4
        else
            check "$v $mode: mount refused (UFSD041E, UFSD044E or UFSD124E)" 1 "$(( $(count_re "UFSD041E|UFSD044E|UFSD124E") - w0 ))"
            if [ "$reads2" = 1 ] && [ "$v" = none ]; then
                check "$v $mode: UFSD044E names what was found" 1 "$(since "MOUNT DSN=$d,PATH=/R${v^^},MODE=$mode" | grep -a -c -F "NOT A VALID UFS DISK (TYPE=0000 CHECK=0000, NO UFS1 MAGIC: BYTES 9564-9567=00000000)")"
            fi
            check "$v $mode: not mounted" 0 "$(( $(count "UFSD060I MOUNTED $d ON /R${v^^}") - m0 ))"
        fi
        console "/F UFSD,MOUNT LIST" 1 >/dev/null
        sleep 3
        check "$v $mode: UFSD still answers (MOUNT LIST)" 1 "$(( $(count "UFSD068I") - l0 ))"
    done
    image_same "$v mount" "$v"

    echo "== ROOT"
    cat > "$tmp/prm" <<EOF
/* refuse.sh: the image as the root file system */
ROOT     DSN($d)
MOUNT    DSN(UFSD.SCRATCH)       PATH(/tmp)    MODE(RW)
EOF
    curl -s -o /dev/null -u "$mauth" -H "X-CSRF-ZOSMF-HEADER: 1" -H "Content-Type: text/plain" \
        -H "X-IBM-Data-Type: text" --data-binary @"$tmp/prm" -X PUT "$mvsmf/restfiles/ds/SYS2.PARMLIB($mem)" \
        -w "   $mem written, HTTP %{http_code}\n"
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    console "/P UFSD" 1 >/dev/null
    wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 60 || die "UFSD did not stop"
    sleep 3
    n=$(count "UFSD099I UFSD SHUTDOWN COMPLETE")
    r=$(count "UFSD001I UFSD ")
    console "/S UFSD,M=$mem" 1 >/dev/null
    for ((i = 0; i < 60; i++)); do
        [ "$(count "UFSD099I UFSD SHUTDOWN COMPLETE")" -gt "$n" ] && break
        [ "$(count "UFSD001I UFSD ")" -gt "$r" ] && break
        sleep 2
    done
    sleep 3
    since "S UFSD,M=$mem" | tail -n +2 | grep -a -E "UFSD|IEF|IEA|ABEND" | sed 's/^/   /'
    if f2ok "$v"; then
        check "$v root: UFSD came up" 1 "$(( $(count "UFSD001I UFSD ") - r ))"
    else
        if [ "$reads2" = 1 ] && [ "$v" = none ]; then
            check "$v root: UFSD044E names what was found" 1 "$(since "S UFSD,M=$mem" | grep -a -c -F "NOT A VALID UFS DISK (TYPE=0000 CHECK=0000, NO UFS1 MAGIC: BYTES 9564-9567=00000000)")"
        fi
        check "$v root: refused, UFSD061E" 1 "$(since "S UFSD,M=$mem" | grep -a -c "UFSD061E")"
        check "$v root: UFSD ended by itself (UFSD099I)" 1 "$(( $(count "UFSD099I UFSD SHUTDOWN COMPLETE") - n ))"
        check "$v root: UFSD did not come up" 0 "$(( $(count "UFSD001I UFSD ") - r ))"
    fi
    # Back to the normal configuration for the next image.
    if [ "$(count "UFSD099I UFSD SHUTDOWN COMPLETE")" -le "$n" ]; then
        console "/P UFSD" 1 >/dev/null
        wait_for "UFSD099I UFSD SHUTDOWN COMPLETE" $((n + 1)) 60 || die "UFSD did not stop"
        sleep 3
    fi
    r=$(count "UFSD001I UFSD ")
    console "/S UFSD" 1 >/dev/null
    wait_for "UFSD001I UFSD " $((r + 1)) 90 || die "UFSD did not come up again"
    image_same "$v root" "$v"
done

a1=$(bad)
echo
check "no abend on the console" 0 "$((a1 - a0))"

if [ "$fail" = 0 ]; then echo "RESULT refuse: PASSED"; else echo "RESULT refuse: FAILED"; fi
exit "$fail"
