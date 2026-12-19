#!/bin/bash
# Simulator bars of Fig 5 (bottom), using the packet simulator in ../../simulator (build it first
# with `make -C simulator`).
# Same setup as the prototype: 16 nodes, permutation traffic (node i -> (i+1) % 16), 160 ns
# timeslots, 64 B cells, 1000 timeslots, no congestion control.
# The topologies give each cluster (glen - 1) intra-cluster timeslots followed by one timeslot to
# cluster (c + 1) % K, with glen = 17 for K=2 and 9 for K=4, as in the prototype.
# The simulator at commit 100c8ba requires every bandwidth-matrix entry to be >= 1, hence the
# *_bw1 topology for K=4 (the matrix is only used by congestion control, which is off here).
# usage: run_sim.sh [propagation delay, default 742.4e-9]; set SIM to use another simulator binary
set -eu
SIM=${SIM:-$(cd "$(dirname "$0")" && pwd)/../../simulator/sim}
[ -x "$SIM" ] || { echo "simulator not found at $SIM; run make -C simulator first"; exit 1; }
DELAY=${1:-742.4e-9}
cd "$(dirname "$0")"
for k in 2 4; do
    topo=topo_16n_2clusters; [ $k = 4 ] && topo=topo_16n_4clusters_bw1
    out=out_k${k}; rm -rf "$out"
    "$SIM" -n 16 -b $((16 / k)) -c -g $topo -i perm16.trace -o "$out" -s 160e-9 -p 64 -d "$DELAY" -t 1000 \
        --cc-strategy NONE > "$out.log" 2>&1
    cells=$(tail -n 1 "$out/recvd_frames.csv" | cut -d, -f2)
    echo "K=$k: delivered $cells cells, goodput $(python3 -c "print(f'{$cells / 16000:.4f}')")"
done
