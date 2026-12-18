#!/usr/bin/env python3
"""Draw the paper's Fig 5.

  top:    on-chip memory of NIC routing state against network size (analytical model)
  bottom: goodput of the hardware prototype against the packet simulator, 16 nodes,
          permutation traffic, 2 and 4 clusters

The prototype bars are read from results/fig5_k{2,4}/goodput.json (written by run_fig5.sh); with
--paper they come from the paper instead. The simulator bars come from reference/expected.json.
Writes results/fig5_top.{pdf,png} and results/fig5_bottom.{pdf,png}.
"""
import argparse
import json
import os

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
RESULTS = os.path.join(REPO, "results")
ap = argparse.ArgumentParser()
ap.add_argument("--paper", action="store_true", help="use the paper's prototype numbers")
args = ap.parse_args()
os.makedirs(RESULTS, exist_ok=True)


def save(name):
    for ext in ("pdf", "png"):
        plt.savefig(os.path.join(RESULTS, f"{name}.{ext}"), dpi=200)
    plt.close()
    print("wrote", os.path.join(RESULTS, name + ".{pdf,png}"))


# ---- top: analytical model of on-chip memory (bytes) for N nodes ----
A, P, T, L = 50, 50, 50, 100
xticks = [5000, 10000, 15000, 20000, 25000]
x = np.array(xticks)

def shale_unoptimized(N, h):
    return h * ((N ** (1 / h)) - 1) * (h * N * np.log(h * N) + P + T)

def shale_optimized(N, h):
    return h * ((N ** (1 / h)) - 1) * (A * np.log(A) + P + T) + h * N + A

def occamy(N, k):
    return (N / k + k - 2) * (A * np.log(A) + P + T) + 3 * N + A + L

curves = [
    (shale_unoptimized(x, 1), "Shoal / Sirius \n/ RotorNet"),
    (shale_optimized(x, 1), "Shale 1D"),
    (shale_optimized(x, 2), "Shale 2D"),
    (shale_optimized(x, 4), "Shale 4D"),
    (shale_unoptimized(x, 2) + shale_optimized(x, 4), "Shale Interleaving\n (1D+4D)"),
    (occamy(x, x ** 0.5), "Occamy"),
]
fig, ax = plt.subplots(figsize=(9, 6))
for (y, label), color, marker, ls in zip(curves, ["r", "g", "b", "m", "c", "y"],
                                         ["o", "s", "^", "*", "D", "P"], ["-", "--", ":", "-", "--", ":"]):
    ax.plot(x, y, label=label, color=color, marker=marker, linestyle=ls, linewidth=2)
ax.set_yscale("log")
ax.set_xlabel("Number of Nodes", fontsize=24)
ax.set_ylabel("On-Chip Memory Usage", fontsize=24)
ax.set_yticks([16 * 1024, 128 * 1024, 1024 ** 2, 8 * 1024 ** 2, 64 * 1024 ** 2, 512 * 1024 ** 2, 4 * 1024 ** 3])
ax.set_yticklabels(["16 kB", "128 kB", "1 MB", "8 MB", "64 MB", "512 MB", "4 GB"], fontsize=20)
ax.set_xticks(xticks)
ax.set_xticklabels(["5K", "10K", "15K", "20K", "25K"], fontsize=20)
ax.legend(fontsize=16, bbox_to_anchor=(0.47171, 1.325), loc="upper center", ncol=3, fancybox=True, shadow=True)
plt.tight_layout()
save("fig5_top")

# ---- bottom: prototype vs simulator goodput ----
ref = json.load(open(os.path.join(REPO, "reference", "expected.json")))["fig5_bottom"]
DEN = 1000 * 16
if args.paper:
    hw = [ref["prototype_paper"][k] for k in ("2", "4")]
else:
    hw = []
    for k in (2, 4):
        p = os.path.join(RESULTS, f"fig5_k{k}", "goodput.json")
        if not os.path.exists(p):
            raise SystemExit(f"{p} not found: run scripts/run_fig5.sh {k} first (or pass --paper)")
        hw.append(json.load(open(p))["host_cells"])
sw = [ref["simulator_742ns"][k] for k in ("2", "4")]
for name, v in (("prototype", hw), ("simulator", sw)):
    print(f"{name:10s} 2 clusters: {v[0]} ({v[0] / DEN:.4f})   4 clusters: {v[1]} ({v[1] / DEN:.4f})")

data = np.array([[c / DEN for c in hw], [c / DEN for c in sw]])
plt.figure(figsize=(6, 5))
index = np.arange(2)
width = 0.45
for i, (series, label) in enumerate(zip(data, ["Prototype", "Simulator"])):
    plt.bar(index + i * width, series, width, label=label)
plt.ylabel("Goodput (fraction of line rate)", fontsize=22)
plt.title("Prototype vs Simulator Goodput", fontsize=22)
plt.xticks(index + width / 2, ["2 clusters", "4 clusters"], fontsize=20)
plt.yticks(fontsize=20)
plt.ylim(0, 0.8)
plt.legend(loc="upper center", fontsize=16, ncol=2, fancybox=True, shadow=True)
plt.tight_layout()
save("fig5_bottom")
