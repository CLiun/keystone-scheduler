# Toolchain pins

Upstream Keystone is **CCC Emeritus** (deprecated) as of mid-2026 — see `README.md`. No
upstream fixes should be expected for toolchain or dependency breakage. This file records
the exact versions the working build was produced from, so it can be reproduced after
upstream repositories, mirrors, or tags change or disappear.

Recorded **2026-08-30** from the working `build-generic64/` tree.

## Reproducing

```sh
git checkout 81fe15e4b15c144b7eeedf983e072c44708836f7
git submodule update --init --recursive     # SHAs below
make -f Makefile                            # or: ./fast-setup.sh
```

The build uses **its own** QEMU from `build-generic64/buildroot.build/host/bin/`, not the
system one. See the warning under *Not pinned* below.

## Versions as built

| Component | Version | Pinned by |
| --- | --- | --- |
| keystone-scheduler | `81fe15e4b15c144b7eeedf983e072c44708836f7` | this repo |
| Buildroot | **2023.02.2** (`c92cc8796ed951f0604e9272677a9cdfcd93680f`) | submodule SHA |
| Linux kernel | **6.1.32** | ⚠️ *transitively* — see below |
| OpenSBI | **1.1** | `BR2_TARGET_OPENSBI_CUSTOM_VERSION_VALUE="1.1"` in `overlays/keystone/configs/riscv64_generic_defconfig` |
| Cross GCC | **11.4.0** (`riscv64-buildroot-linux-gnu-gcc`) | `BR2_GCC_VERSION="11.4.0"` |
| glibc | 2.36-81-g4f4d7a13edfd2fdc57c9d76e1fd6d017fb47550c | buildroot 2023.02.2 |
| QEMU (built, used) | **7.2.1** | buildroot 2023.02.2 |
| BusyBox | 1.36.0 | buildroot 2023.02.2 |
| Target arch | `BR2_riscv_g` (rv64gc), glibc | defconfig |

### Submodules

```
c92cc8796ed951f0604e9272677a9cdfcd93680f  buildroot                                (2023.02.2)
cb35d1dba01da51b1489fb109f1b5598bd655267  overlays/keystone/board/cva6/cva6-sdk    (v0.3.0-16-gcb35d1d)
132d25d51d6b9d14ae59f949c769e0e1a53101c5  overlays/microchip                       (linux4microchip-2023.04-9-g132d25d)
f615c3f3e78b9fd60f4803b823b49e55420a36ce  runtime/test/cmocka                      (cmocka-1.1.5-27-gf615c3f)
046854b2ac02c69f1037ec24cd17b3700b1e3906  scripts/ci/utils/relay_ft245r            (heads/master)
```

⚠️ `relay_ft245r` is pinned to a **branch head**, not a tag. It is CI-only and does not
affect the QEMU build.

### Host environment used

Ubuntu 22.04.5 LTS · kernel 6.8.0-136-generic · gcc 11.4.0 · GNU Make 4.3 ·
cmake 3.22.1 · Python 3.10.12 · git 2.34.1 · bison 3.8.2 · flex 2.6.4

## Checksums

Source tarballs (`buildroot/dl/`):

```
3f2db222b007e8a4a23cd5ba56726ef08e8b1f1eb2055ee72c1402cea73a8dd9  gcc/gcc-11.4.0.tar.xz
7c88b7a09ba2b9e47b78eba2b32b1db6a4d89636f7ddd586545f9671a2521a6c  linux/linux-6.1.32.tar.xz
d183cb890130983a4f01e75fc03ee4f7ea0e16a7923b8af9c6dff7deb2fedaec  opensbi/opensbi-1.1.tar.gz
8c85699acf9d7a43a5fe29a64cdd56370b0c2d1ad074baf7098a824d17aad73b  qemu/qemu-7.2.1.tar.xz
```

Built images (`build-generic64/buildroot.build/images/`):

```
52bd6d963aeea5c39d27947d0159d2cb01cb92baa72089eb990b2a186357c2ad  bootrom.bin
2c68decc8fe50e14f279c643ebe18d3bcab771714c5916dd16890a5b25236399  fw_jump.elf
5c078d7ab8fae91b58feb81c22658f01a12c849e3ac6a0da92ed1467c7cdb576  Image
b4fb215b33faec464bf766637c9870fca2c8455fed0f7d7e166822d32b9970cd  rootfs.ext2
```

## Not pinned — the actual risks

**1. The Linux kernel version is only pinned *transitively*.** The build config sets
`BR2_LINUX_KERNEL_LATEST_VERSION=y`, which resolves to whatever the *pinned Buildroot
release* considers latest — 6.1.32 for 2023.02.2. It is stable only while the buildroot
submodule SHA is unchanged.

**Bumping Buildroot silently changes the kernel.** That is not a cosmetic risk: the
Sstc timer-mediation analysis depends on Linux 6.1.32's RISC-V timer driver behaviour.
A kernel bump can invalidate it without any visible error. If Buildroot is ever bumped,
set `BR2_LINUX_KERNEL_CUSTOM_VERSION` explicitly and re-check that analysis.

**2. `buildroot/dl/` is not in version control and is not backed up.** It holds 92 source
tarballs, 520 MB — every dependency this build needs. On a deprecated project this is the
strongest hedge available against an upstream URL going away, and it is worth backing up
somewhere durable. Without it, a rebuild depends on tarballs still being downloadable.

**3. Two different QEMUs are present, and they behave differently.**

| | Version | |
| --- | --- | --- |
| `build-generic64/buildroot.build/host/bin/qemu-system-riscv64` | **7.2.1** | ← what the build and `make run` use |
| `/usr/bin/qemu-system-riscv64` (on `$PATH`) | 6.2.0 | Ubuntu package, **not** used |

They differ in Sstc support, which changes whether the timer experiments are valid.
Invoke the built one by path; do not rely on `$PATH`.

**4. `build-generic64/` itself is not reproducible-by-checksum.** Buildroot builds are not
bit-reproducible by default (timestamps, paths, build IDs). The image checksums above
identify *this* build; a rebuild from identical sources will differ.

## Verification status

**Not verified by clean rebuild.** A full rebuild takes hours and would destroy the
existing working tree, so the record above was taken from the tree as it stands rather
than by round-tripping it. Everything is read directly from the built artifacts and the
resolved `.config`, not from documentation.

To verify, build into a *separate* output directory so the working build survives.
