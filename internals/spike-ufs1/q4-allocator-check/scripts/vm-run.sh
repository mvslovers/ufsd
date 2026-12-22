#!/bin/sh
# Boot the Debian kernel in QEMU (TCG, no KVM) with one image as a read-only
# virtio disk, serial console to the file given as the third argument.
# usage: vm-run.sh KERNEL_ROOT INITRD IMAGE OUT.txt
KR=$1; INITRD=$2; IMG=$3; OUT=$4
KV=$(ls "$KR/usr/lib/modules")
exec qemu-system-x86_64 -machine accel=tcg -m 768 -nographic -no-reboot \
  -kernel "$KR/boot/vmlinuz-$KV" -initrd "$INITRD" \
  -append "console=ttyS0 panic=-1 quiet loglevel=4" \
  -drive "file=$IMG,if=virtio,format=raw,readonly=on" \
  -serial "file:$OUT" -monitor none
