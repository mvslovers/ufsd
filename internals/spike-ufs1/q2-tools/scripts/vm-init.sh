#!/bin/busybox sh
# PID 1 of the check VM: for every virtio disk mount the image read-only with
# Linux's UFS driver, list and read it, power off.
/bin/busybox --install -s /bin
export PATH=/bin
mount -t proc proc /proc; mount -t sysfs sys /sys; mount -t devtmpfs dev /dev
echo "VM: $(uname -sr)"
insmod /lib/modules/virtio_blk.ko
insmod /lib/modules/ufs.ko
sleep 1
for dev in /dev/vd?; do
  echo "=== $dev"
  for opt in ufstype=44bsd ufstype=ufs1; do
    echo "== mount -t ufs -o ro,$opt $dev /mnt"
    if mount -t ufs -o ro,$opt $dev /mnt; then
      grep ' /mnt ' /proc/mounts
      ls -lan /mnt /mnt/dir1
      echo "== size and sha256 of the files"
      for f in /mnt/hello.txt /mnt/dir1/note.txt /mnt/dir1/pattern.bin /mnt/dir1/big.bin; do
        echo "$(wc -c < $f) $(sha256sum $f)"
      done
      echo "== names as bytes"
      find /mnt -maxdepth 1 -type f -print0 | od -An -c -v
      cat /mnt/hello.txt
      umount /mnt
    else
      echo "== mount failed ($opt)"
    fi
  done
done
dmesg | grep -i -E "ufs|vda|vdb|vdc"
poweroff -f
