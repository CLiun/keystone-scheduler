#!/bin/sh
# rtbench guest orchestrator (busybox sh). Runs this shard's slice of the
# manifest, one measurement run at a time: k spinners + m enclave runners,
# an epoch barrier, then teardown. All numbers land on the console as
# ===R** lines; the host-side sweep parses them offline.
#
# usage: run_all.sh <shard> <nshards>
# manifest row: tag U set k T0 C0 nj0 T1 C1 nj1 T2 C2 nj2 T3 C3 nj3
RTB=/root/rtbench
SHARD=${1:-0}
NSHARDS=${2:-1}

i=0
while read -r tag U set k rest; do
    case "$tag" in ''|'#'*) continue;; esac
    if [ $((i % NSHARDS)) -ne "$SHARD" ]; then i=$((i + 1)); continue; fi
    i=$((i + 1))

    d=/tmp/rtb
    rm -rf $d
    mkdir -p $d
    echo "===RUN tag=$tag U=$U set=$set k=$k"

    spids=""
    j=0
    while [ "$j" -lt "$k" ]; do
        $RTB/spinner &
        spids="$spids $!"
        j=$((j + 1))
    done

    rpids=""
    idx=0
    set -- $rest
    while [ $# -ge 3 ]; do
        $RTB/rt_runner $RTB/rt_eapp $RTB/eyrie-rt $RTB/loader.bin \
            $idx "$1" "$2" "$3" $d "$tag" &
        rpids="$rpids $!"
        idx=$((idx + 1))
        shift 3
    done

    # Watchdog: 900 virtual seconds (sleep runs on the guest clock).
    (sleep 900; touch $d/wdog; kill -9 $rpids 2>/dev/null) &
    wpid=$!

    # Barrier: wait until every runner reports its enclave calibrated, then
    # publish the common epoch a 30M-mtime (3 s virtual) margin out — wide
    # enough that post-barrier wakeup under contention (measured ~15M worst
    # case) cannot make release 0 late by construction.
    n=0
    while [ "$(ls $d/ready.* 2>/dev/null | wc -l)" -lt "$idx" ]; do
        sleep 0.2
        n=$((n + 1))
        [ "$n" -gt 2000 ] && break
    done
    if [ "$n" -le 2000 ]; then
        epoch=$(($($RTB/mtimenow) + 30000000))
        echo "$epoch" > $d/ep.tmp && mv $d/ep.tmp $d/epoch
    fi

    rc=0
    for p in $rpids; do
        wait "$p" || rc=1
    done
    # liveness proof: each spinner's consumed CPU (utime jiffies)
    for p in $spids; do
        echo "===SPIN pid=$p utime=$(cut -d' ' -f14 /proc/$p/stat 2>/dev/null || echo dead)"
    done
    kill "$wpid" $spids 2>/dev/null
    wait $spids 2>/dev/null

    wd=0
    [ -f $d/wdog ] && wd=1
    [ "$n" -gt 2000 ] && wd=2
    echo "===RUN_END tag=$tag rc=$rc wdog=$wd"
done < $RTB/manifest.txt
