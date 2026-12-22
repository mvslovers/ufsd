#!/bin/sh
# Runs inside the tools container. Checks the images of one run directory.
#   - every snapshot (snap-*.img): fsck_ffs -n -f
#   - ufs1-be.img: fsck_ffs -n -f; then fsck_ffs -y -f twice on a copy, with the
#     SHA-256 of the copy before and after each run (nothing may change)
#   - with VM=1: mount ufs1-be.img read-only under Linux (QEMU, no root on the
#     host) and compare the tree with the model
# usage: check-in-container.sh DIR [VM]
DIR=$1; VM=${2:-0}
FSCK=/work/build/fsck_ffs
HERE=/repo/internals/spike-ufs1/q4-allocator-check/scripts
cd "$DIR" || exit 2
for i in snap-*.img; do
    [ -f "$i" ] || continue
    $FSCK -n -f "$i" > "${i%.img}.fsck" 2>&1; echo "exit $?" >> "${i%.img}.fsck"
done
$FSCK -n -f ufs1-be.img > fsck-n.txt 2>&1; echo "exit $?" >> fsck-n.txt
cp ufs1-be.img work.img
sha256sum work.img | sed 's/work.img/before/' > sha-fsck.txt
$FSCK -y -f work.img > fsck-y1.txt 2>&1; echo "exit $?" >> fsck-y1.txt
sha256sum work.img | sed 's/work.img/after-first-y/' >> sha-fsck.txt
$FSCK -y -f work.img > fsck-y2.txt 2>&1; echo "exit $?" >> fsck-y2.txt
sha256sum work.img | sed 's/work.img/after-second-y/' >> sha-fsck.txt
rm -f work.img
sha256sum ufs1-be.img > sha-image.txt
if [ "$VM" = 1 ]; then
    rm -f vm.txt
    sh $HERE/vm-run.sh /work/kernel/x /work/initrd4.gz ufs1-be.img vm.txt
    python3 -I $HERE/compare.py model.manifest vm.txt > compare.txt 2>&1; echo "exit $?" >> compare.txt
fi
