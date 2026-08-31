#!/usr/bin/env python3
"""Boot the pinned QEMU unattended, let /etc/init.d/S99bench drive the
workload, and record every mtime reading against host wall-clock time.

The guest takes no console input, so nothing in a run depends on host timing.

  scripts/measure/prepare_image.sh
  scripts/measure/icount_smoke.py --label ic6 --icount shift=6,sleep=off

Writes <label>.log (raw console) and <label>.json (marks + flags) into --outdir.
"""
import argparse
import json
import os
import sys
import time

import pexpect

HERE = os.path.dirname(os.path.abspath(__file__))
KEYSTONE = os.environ.get("KEYSTONE", os.path.abspath(os.path.join(HERE, "..", "..")))
BUILD = os.environ.get("BUILDROOT_BUILDDIR",
                       os.path.join(KEYSTONE, "build-generic64", "buildroot.build"))
IMG = os.path.join(BUILD, "images")
QEMU = os.path.join(BUILD, "host", "bin", "qemu-system-riscv64")
DEFAULT_OUT = os.path.join(KEYSTONE, "build-generic64", "measure")


def qemu_args(a):
    """The run.mk flag set, plus the knobs the smoke test varies."""
    f = [
        "-m", "2G", "-smp", "1", "-cpu", "rv64,sstc=false", "-nographic",
        "-machine", f"virt,rom={IMG}/bootrom.bin",
        "-bios", f"{IMG}/fw_jump.elf",
        "-kernel", f"{IMG}/Image",
    ]
    if a.initrd:
        # No block device at all, so the run issues no host-async disk I/O.
        f += ["-initrd", a.initrd,
              "-append", "console=ttyS0 rdinit=/sbin/init"]
    else:
        # snapshot=on keeps guest writes off the staged image, so repeated
        # runs start from identical disk contents.
        f += ["-drive", f"file={a.rootfs},format=raw,id=hd0,snapshot=on",
              "-device", "virtio-blk-device,drive=hd0",
              "-append", "console=ttyS0 ro root=/dev/vda"]
    if not a.no_net:
        f += ["-netdev",
              f"user,id=net0,net=192.168.100.1/24,"
              f"dhcpstart=192.168.100.128,hostfwd=tcp::{a.port}-:22",
              "-device", "virtio-net-device,netdev=net0"]
    if not a.no_rng:
        f += ["-device", "virtio-rng-pci"]
    if a.rtc:
        f += ["-rtc", a.rtc]
    if a.icount:
        f += ["-icount", a.icount]
    return f


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--label", required=True)
    p.add_argument("--icount", default=None,
                   help="e.g. shift=6,sleep=off; omit for wall-clock time")
    p.add_argument("--port", type=int, default=19821)
    p.add_argument("--outdir", default=DEFAULT_OUT)
    p.add_argument("--rootfs", default=None)
    p.add_argument("--initrd", default=None)
    p.add_argument("--no-net", action="store_true")
    p.add_argument("--no-rng", action="store_true")
    p.add_argument("--rtc", default=None)
    p.add_argument("--timeout", type=int, default=3000)
    a = p.parse_args()

    os.makedirs(a.outdir, exist_ok=True)
    if a.rootfs is None:
        a.rootfs = os.path.join(a.outdir, "rootfs-measure.ext2")
    logpath = os.path.join(a.outdir, f"{a.label}.log")
    args = qemu_args(a)

    marks = []
    with open(logpath, "wb") as lf:
        t0 = time.time()
        c = pexpect.spawn(QEMU, args, timeout=a.timeout, encoding=None)
        c.logfile = lf
        ok, err = True, None
        try:
            while True:
                i = c.expect([rb"===MARK (\w+) uptime=([0-9.]+)",
                              rb"===BENCH END", pexpect.EOF], timeout=a.timeout)
                if i == 0:
                    marks.append({"name": c.match.group(1).decode(),
                                  "guest_uptime": float(c.match.group(2)),
                                  "wall": round(time.time() - t0, 2)})
                elif i == 1:
                    marks.append({"name": "END", "guest_uptime": None,
                                  "wall": round(time.time() - t0, 2)})
                    c.expect(pexpect.EOF, timeout=300)
                    break
                else:
                    ok, err = False, "EOF before ===BENCH END"
                    break
        except Exception as e:  # noqa: BLE001
            ok, err = False, f"{type(e).__name__}: {e}"
        finally:
            try:
                c.terminate(force=True)
            except Exception:
                pass
        wall = time.time() - t0

    out = {"label": a.label, "icount": a.icount, "ok": ok, "error": err,
           "wall_s": round(wall, 2), "marks": marks, "log": logpath,
           "qemu_args": args}
    with open(os.path.join(a.outdir, f"{a.label}.json"), "w") as jf:
        json.dump(out, jf, indent=2)
    print(json.dumps(out, indent=2))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
