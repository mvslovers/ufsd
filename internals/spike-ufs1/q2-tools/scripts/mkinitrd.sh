#!/bin/sh
# Build a tiny initramfs: busybox + the modules needed to read an image on a virtio disk.
# usage: mkinitrd.sh KERNEL_ROOT(dpkg -x dir) OUT.cpio.gz
set -e
KR=$1; OUT=$2
KV=$(ls "$KR/usr/lib/modules")
W=$(mktemp -d)
mkdir -p "$W"/bin "$W"/proc "$W"/sys "$W"/dev "$W"/mnt "$W"/lib/modules
cp /usr/bin/busybox "$W/bin/busybox"
for m in kernel/drivers/block/virtio_blk kernel/fs/ufs/ufs; do
  xz -dc "$KR/usr/lib/modules/$KV/$m.ko.xz" > "$W/lib/modules/$(basename $m).ko"
  echo "module $(basename $m): $(modinfo -F depends "$W/lib/modules/$(basename $m).ko")"
done
cp "$(dirname "$0")/vm-init.sh" "$W/init"; chmod +x "$W/init"
(cd "$W" && find . | cpio -o -H newc 2>/dev/null | gzip -9) > "$OUT"
rm -rf "$W"
