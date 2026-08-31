#!/bin/bash
# Build the guest probe and stage a rootfs that runs the smoke workload
# unattended. Writes into $OUTDIR; the pinned images are never modified.
#
# usage: prepare_image.sh [OUTDIR]
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
keystone="${KEYSTONE:-$(cd "$here/../.." && pwd)}"
build="${BUILDROOT_BUILDDIR:-$keystone/build-generic64/buildroot.build}"
outdir="${1:-${OUTDIR:-$keystone/build-generic64/measure}}"

images="$build/images"
cc="$build/host/bin/riscv64-buildroot-linux-gnu-gcc"

for f in "$images/rootfs.ext2" "$cc"; do
    [ -e "$f" ] || { echo "missing $f -- build the tree first" >&2; exit 1; }
done
command -v debugfs >/dev/null || { echo "need e2fsprogs (debugfs)" >&2; exit 1; }

mkdir -p "$outdir"

echo "building mtimeprobe"
"$cc" -O2 -static -o "$outdir/mtimeprobe" "$here/guest/mtimeprobe.c"

# Work on a copy: the pinned rootfs.ext2 is checksummed in TOOLCHAIN-PINS.md,
# and a running QEMU holds a write lock on it.
echo "staging rootfs copy"
cp "$images/rootfs.ext2" "$outdir/rootfs-measure.ext2"

# debugfs edits the image in place without root or a loop mount.
debugfs -w -R "write $outdir/mtimeprobe root/mtimeprobe" \
        "$outdir/rootfs-measure.ext2" >/dev/null 2>&1
debugfs -w -R "sif root/mtimeprobe mode 0100755" \
        "$outdir/rootfs-measure.ext2" >/dev/null 2>&1
debugfs -w -R "write $here/guest/S99bench etc/init.d/S99bench" \
        "$outdir/rootfs-measure.ext2" >/dev/null 2>&1
debugfs -w -R "sif etc/init.d/S99bench mode 0100755" \
        "$outdir/rootfs-measure.ext2" >/dev/null 2>&1

echo "ready: $outdir/rootfs-measure.ext2"
