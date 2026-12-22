#!/bin/busybox sh
# PID 1 of the check VM (ufsd#230): mount the image on /dev/vda read-only with
# Linux's UFS driver and print the whole tree in a form the host compares with
# the model: one line per path, fields separated by |
#   type (d, f, l) | mode (octal) | link count | size | sha256 or link target
# then the path. Names are raw bytes; the host reads them as bytes.
/bin/busybox --install -s /bin
export PATH=/bin
mount -t proc proc /proc; mount -t sysfs sys /sys; mount -t devtmpfs dev /dev
echo "VM: $(uname -sr)"
insmod /lib/modules/virtio_blk.ko
insmod /lib/modules/ufs.ko
sleep 1
echo "== mount -t ufs -o ro,ufstype=44bsd /dev/vda /mnt"
if mount -t ufs -o ro,ufstype=44bsd /dev/vda /mnt; then
  grep ' /mnt ' /proc/mounts
  echo "== df"
  df -k /mnt
  echo "== TREE BEGIN"
  find /mnt -mindepth 1 -type d -exec stat -c 'd|%a|%h|-|-|%n' {} +
  find /mnt -type f -exec stat -c 'f|%a|%h|%s|%n' {} + > /tmp/files.txt
  find /mnt -type f -exec sha256sum {} + | while IFS= read -r l; do
    h=${l%% *}; n=${l#*  }
    echo "$h|$n"
  done > /tmp/sums.txt
  cat /tmp/files.txt
  echo "== SUMS"
  cat /tmp/sums.txt
  echo "== LINKS"
  find /mnt -type l | while IFS= read -r n; do
    echo "l|$(stat -c '%a|%h|%s' "$n")|$(readlink "$n")|$n"
  done
  echo "== TREE END"
  umount /mnt
else
  echo "== mount failed"
fi
dmesg | grep -i -E "ufs|vda"
poweroff -f
