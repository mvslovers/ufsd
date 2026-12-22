#!/bin/sh
# The tools of this check run in a throwaway Docker container (Debian trixie),
# nothing is installed on the host and nothing needs root on it: NetBSD's
# fsck_ffs built from its own sources, QEMU, the Debian kernel with its UFS
# driver, Sleuth Kit. Same tools and versions as q2-tools.
#
# usage: tools-container.sh up WORKDIR | down
#   WORKDIR  host directory that becomes /work (images, build output)
# The repository root is mounted read-only as /repo.
set -e
NAME=${TOOLS_CONTAINER:-ufsd230-tools}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../../.." && pwd)
NETBSD_COMMIT=fc84f23a9f95e77b78a34744f968003c8fdb8f3e
KERNEL_PKG=linux-image-6.12.122+deb13-amd64
case "$1" in
up)
    W=$2
    mkdir -p "$W"
    if ! docker ps -a --format '{{.Names}}' | grep -qx "$NAME"; then
        docker run -d --name "$NAME" -v "$W":/work -v "$REPO":/repo:ro debian:trixie-slim sleep infinity >/dev/null
    else
        docker start "$NAME" >/dev/null
    fi
    docker exec "$NAME" sh -c '
        set -e
        cd /work
        if [ ! -x build/fsck_ffs ]; then
            apt-get update -qq
            DEBIAN_FRONTEND=noninteractive apt-get install -y -qq ca-certificates git build-essential \
                libbsd-dev qemu-system-x86 busybox-static xz-utils kmod cpio sleuthkit xxd python3 >/dev/null
            mkdir netbsd-src && cd netbsd-src && git init -q .
            git remote add origin https://github.com/NetBSD/src.git
            git sparse-checkout set sbin/fsck_ffs sbin/fsck sbin/dump sys/ufs sys/kern sys/sys lib/libprop lib/libutil
            git fetch -q --depth 1 --filter=blob:none origin '$NETBSD_COMMIT'
            git checkout -q FETCH_HEAD
            cd ..
            sh /repo/internals/spike-ufs1/q2-tools/fsck_ffs-linux/build.sh /work/netbsd-src /work/build
        fi
        if [ ! -d kernel/x ]; then
            mkdir -p kernel && cd kernel
            apt-get download '$KERNEL_PKG' >/dev/null 2>&1
            dpkg -x '$KERNEL_PKG'_*.deb x
            cd ..
        fi
        sh /repo/internals/spike-ufs1/q4-allocator-check/scripts/mkinitrd.sh kernel/x initrd4.gz
    '
    echo "container $NAME is up, work dir $W"
    ;;
down)
    docker rm -f "$NAME" >/dev/null 2>&1 || true
    docker ps -a --format '{{.Names}}' | grep -x "$NAME" || echo "container $NAME is gone"
    ;;
*)
    echo "usage: $0 up WORKDIR | down" >&2
    exit 64
    ;;
esac
