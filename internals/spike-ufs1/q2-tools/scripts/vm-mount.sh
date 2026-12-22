#!/bin/sh
# Boot the Debian kernel in QEMU (TCG, no KVM) with the images as virtio disks (read-only),
# serial console on stdout.
# usage: vm-mount.sh KERNEL_ROOT INITRD IMAGE...
KR=$1; INITRD=$2; shift 2
KV=$(ls "$KR/usr/lib/modules")
drives=""
for i in "$@"; do drives="$drives -drive file=$i,if=virtio,format=raw,readonly=on"; done
exec qemu-system-x86_64 -machine accel=tcg -m 512 -nographic -no-reboot \
  -kernel "$KR/boot/vmlinuz-$KV" -initrd "$INITRD" \
  -append "console=ttyS0 panic=-1 quiet loglevel=4" $drives
