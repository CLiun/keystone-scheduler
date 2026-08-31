#!/usr/bin/env python3
"""Run the rtbench sweep: N parallel QEMU shards, each booting the staged
rootfs once and executing its slice of manifest.txt (issue #8).

icount makes the shards parallel-safe (#13): host load moves guest logical
time by ~0.2%, so fanning out across cores does not corrupt the measurement.
Each shard gets the whole image via -snapshot and its slice via the kernel
command line; no networking, so shards share nothing.

  scripts/measure/rtbench/stage_image.sh
  scripts/measure/rtbench/run_sweep.py --shards 6

Writes shard-<i>.log into --outdir, then runs parse_results.py.
"""
import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
KEYSTONE = os.environ.get("KEYSTONE", os.path.abspath(os.path.join(HERE, "..", "..", "..")))


def find_build():
    b = os.environ.get("BUILDROOT_BUILDDIR")
    if b:
        return b
    cands = [os.path.join(KEYSTONE, "build-generic64", "buildroot.build")]
    try:
        common = subprocess.check_output(
            ["git", "-C", KEYSTONE, "rev-parse", "--path-format=absolute",
             "--git-common-dir"], text=True).strip()
        cands.append(os.path.join(os.path.dirname(common),
                                  "build-generic64", "buildroot.build"))
    except Exception:
        pass
    for c in cands:
        if os.path.isdir(c):
            return c
    sys.exit("no buildroot.build found; set BUILDROOT_BUILDDIR")


BUILD = find_build()
IMG = os.path.join(BUILD, "images")
QEMU = os.path.join(BUILD, "host", "bin", "qemu-system-riscv64")


def qemu_cmd(rootfs, shard, nshards):
    return [
        QEMU, "-m", "2G", "-smp", "1", "-cpu", "rv64,sstc=false", "-nographic",
        "-machine", f"virt,rom={IMG}/bootrom.bin",
        "-bios", f"{IMG}/fw_jump.elf",
        "-kernel", f"{IMG}/Image",
        "-drive", f"file={rootfs},format=raw,id=hd0,snapshot=on",
        "-device", "virtio-blk-device,drive=hd0",
        "-append", f"console=ttyS0 ro root=/dev/vda quiet "
                   f"rtb.shard={shard} rtb.nshards={nshards}",
        "-icount", "shift=6,sleep=off",
    ]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--shards", type=int, default=6)
    p.add_argument("--rootfs",
                   default=os.path.join(KEYSTONE, "build-rtbench",
                                        "rootfs-rtbench.ext2"))
    p.add_argument("--outdir",
                   default=os.path.join(KEYSTONE, "build-rtbench", "sweep"))
    p.add_argument("--stall-timeout", type=int, default=300,
                   help="kill a shard if its log stops growing this long (s)")
    p.add_argument("--no-parse", action="store_true")
    a = p.parse_args()

    if not os.path.exists(a.rootfs):
        sys.exit(f"{a.rootfs} missing -- run stage_image.sh first")
    os.makedirs(a.outdir, exist_ok=True)

    procs = []
    t0 = time.time()
    for i in range(a.shards):
        log = os.path.join(a.outdir, f"shard-{i}.log")
        lf = open(log, "wb")
        procs.append({
            "i": i, "log": log, "lf": lf, "size": 0, "last": time.time(),
            "p": subprocess.Popen(qemu_cmd(a.rootfs, i, a.shards),
                                  stdout=lf, stderr=subprocess.STDOUT,
                                  stdin=subprocess.DEVNULL),
        })
    print(f"spawned {a.shards} shards")

    ok = True
    while any(s["p"].poll() is None for s in procs):
        time.sleep(5)
        for s in procs:
            if s["p"].poll() is not None:
                continue
            sz = os.path.getsize(s["log"])
            if sz != s["size"]:
                s["size"], s["last"] = sz, time.time()
            elif time.time() - s["last"] > a.stall_timeout:
                print(f"shard {s['i']}: stalled {a.stall_timeout}s, killing")
                s["p"].kill()
                ok = False
        done = sum(1 for s in procs if s["p"].poll() is not None)
        runs = 0
        for s in procs:
            with open(s["log"], "rb") as f:
                runs += f.read().count(b"===RUN_END")
        print(f"[{int(time.time()-t0):4d}s] shards done {done}/{a.shards}, "
              f"runs finished {runs}", flush=True)

    for s in procs:
        s["lf"].close()
        with open(s["log"], "rb") as f:
            if b"===RTBENCH END" not in f.read():
                print(f"shard {s['i']}: no ===RTBENCH END (incomplete)")
                ok = False

    print(f"sweep wall time {int(time.time()-t0)}s, ok={ok}")
    if not a.no_parse:
        rc = subprocess.call([sys.executable,
                              os.path.join(HERE, "parse_results.py"),
                              "--outdir", a.outdir])
        return rc or (0 if ok else 1)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
