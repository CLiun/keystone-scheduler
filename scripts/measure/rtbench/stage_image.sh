#!/bin/bash
# Build the rtbench guest binaries and stage a measurement rootfs
# (issue #8). Follows the prepare_image.sh pattern: the pinned images are
# never modified; everything lands in $OUTDIR (default: <worktree>/build-rtbench,
# gitignored).
#
# The runner needs the SDK host classes with one harness-local accessor
# (Enclave::getDevice) to instrument the resume loop, so the SDK host sources
# are compiled from this tree into a patched copy — the on-target Keystone
# stack (SM, Eyrie, driver) stays stock.
#
# usage: stage_image.sh [OUTDIR]
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
keystone="${KEYSTONE:-$(cd "$here/../../.." && pwd)}"
# default: this tree's build; from a worktree, fall back to the main checkout's
build="${BUILDROOT_BUILDDIR:-$keystone/build-generic64/buildroot.build}"
if [ ! -d "$build" ]; then
    main_co="$(git -C "$keystone" rev-parse --path-format=absolute --git-common-dir 2>/dev/null | xargs -r dirname)"
    [ -n "${main_co:-}" ] && [ -d "$main_co/build-generic64/buildroot.build" ] && \
        build="$main_co/build-generic64/buildroot.build"
fi
outdir="${1:-${OUTDIR:-$keystone/build-rtbench}}"

images="$build/images"
hostbin="$build/host/bin"
CC="$hostbin/riscv64-buildroot-linux-gnu-gcc"
CXX="$hostbin/riscv64-buildroot-linux-gnu-g++"
sdklib="$build/host/share/keystone/sdk/lib"

for f in "$images/rootfs.ext2" "$CC" "$CXX" "$sdklib/libkeystone-eapp.a"; do
    [ -e "$f" ] || { echo "missing $f -- build the tree first" >&2; exit 1; }
done
command -v debugfs >/dev/null || { echo "need e2fsprogs (debugfs)" >&2; exit 1; }

# eyrie-rt / loader.bin: reuse the stock ones built for the attestation
# example (eyrie_plugins "none" — the eapp is -nostdlib and makes no linux
# syscalls). Newest examples build dir wins.
exdir="$(ls -td "$build"/build/keystone-examples-*/attestation 2>/dev/null | head -1)"
[ -n "$exdir" ] && [ -e "$exdir/eyrie-rt" ] || {
    echo "no built attestation example (eyrie-rt) under $build" >&2; exit 1; }

mkdir -p "$outdir"
g="$outdir/guest"
rm -rf "$g"
mkdir -p "$g"

echo "== patching SDK host sources (harness-local getDevice accessor)"
sdkp="$outdir/sdk-patched"
rm -rf "$sdkp"
mkdir -p "$sdkp"
cp -r "$keystone/sdk/src" "$keystone/sdk/include" "$sdkp/"
grep -q getDevice "$sdkp/include/host/Enclave.hpp" || \
    sed -i 's|Error run(uintptr_t\* ret = nullptr);|Error run(uintptr_t* ret = nullptr);\n  KeystoneDevice* getDevice() { return pDevice; }  /* rtbench */|' \
        "$sdkp/include/host/Enclave.hpp"
grep -q getDevice "$sdkp/include/host/Enclave.hpp" || {
    echo "accessor patch failed" >&2; exit 1; }

echo "== building guest binaries"
"$CC" -O2 -static -o "$g/spinner" "$here/guest/spinner.c"
"$CC" -O2 -static -o "$g/mtimenow" "$here/guest/mtimenow.c"

"$CC" -O2 -Wall -nostdlib -static -Wl,-e,rtb_start \
    -I"$here" -I"$keystone/sdk/include" -I"$keystone/sdk/include/app" \
    -I"$keystone/sdk/include/edge" \
    -o "$g/rt_eapp" "$here/guest/rt_eapp.c" \
    "$sdklib/libkeystone-eapp.a" "$sdklib/libkeystone-edge.a"

mkdir -p "$outdir/obj"
for c in "$sdkp"/src/host/elf.c "$sdkp"/src/host/elf32.c \
         "$sdkp"/src/host/elf64.c "$sdkp/src/common/sha3.c"; do
    "$CC" -O2 -c -I"$sdkp/include" -I"$sdkp/include/host" \
        -o "$outdir/obj/$(basename "$c" .c).o" "$c"
done
"$CXX" -O2 -Wall -static -std=c++17 \
    -I"$here" -I"$sdkp/include" -I"$sdkp/include/host" \
    -o "$g/rt_runner" "$here/guest/rt_runner.cpp" \
    "$sdkp"/src/host/*.cpp "$outdir"/obj/*.o \
    "$sdklib/libkeystone-edge.a" -lm

cp "$exdir/eyrie-rt" "$exdir/loader.bin" "$g/"

echo "== generating manifest"
python3 "$here/gen_tasksets.py"

echo "== staging rootfs copy"
img="$outdir/rootfs-rtbench.ext2"
cp "$images/rootfs.ext2" "$img"

dw() { debugfs -w -R "$1" "$img" >/dev/null 2>&1; }
dw "mkdir root/rtbench" || true
for f in rt_runner rt_eapp spinner mtimenow eyrie-rt loader.bin; do
    dw "rm root/rtbench/$f" || true
    dw "write $g/$f root/rtbench/$f"
    dw "sif root/rtbench/$f mode 0100755"
done
dw "write $here/guest/run_all.sh root/rtbench/run_all.sh"
dw "write $here/manifest.txt root/rtbench/manifest.txt"
dw "write $here/guest/S99rtbench etc/init.d/S99rtbench"
dw "sif etc/init.d/S99rtbench mode 0100755"

# sanity: everything really landed in the image
for p in root/rtbench/rt_runner root/rtbench/manifest.txt etc/init.d/S99rtbench; do
    debugfs -R "stat $p" "$img" >/dev/null 2>&1 || {
        echo "staging failed: $p missing in image" >&2; exit 1; }
done

echo "ready: $img"
