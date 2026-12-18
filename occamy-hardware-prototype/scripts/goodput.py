#!/usr/bin/env python3
"""Score a Fig 5 (bottom) prototype run the way the paper did.

Reads the Questa transcript and counts host cells delivered ("Received host cell from") until
1000 timeslots' worth of cells (1000 * 16 + 16) have been received in total. Goodput is the
delivered host cells divided by 1000 * 16, i.e. the fraction of line rate.

usage: goodput.py [--clusters K] [--json OUT] <transcript>
"""
import argparse
import json
import re
from collections import Counter

NUM_NODES = 16
NUM_TIMESLOTS = 1000
MAX_RECEIVED = NUM_TIMESLOTS * NUM_NODES + 16
PAPER = {2: 8438, 4: 8868}  # prototype bars in the paper's Fig 5 (bottom)

ap = argparse.ArgumentParser()
ap.add_argument("transcript")
ap.add_argument("--clusters", type=int, choices=[2, 4])
ap.add_argument("--json")
args = ap.parse_args()

cells = 0
host_cells = 0
per_node = Counter()
rx_host = re.compile(r"\[SCHED\s+(\d+)\] Received host cell from")
with open(args.transcript, errors="replace") as f:
    for line in f:
        if "Received cell with src_mac=" in line:
            cells += 1
        if cells > MAX_RECEIVED:
            break
        if "Received host cell from" in line:
            host_cells += 1
            m = rx_host.search(line)
            if m:
                per_node[int(m.group(1))] += 1

goodput = host_cells / (NUM_TIMESLOTS * NUM_NODES)
print(f"cells received (all):        {cells}")
print(f"host cells delivered:        {host_cells}")
print(f"goodput (/ {NUM_TIMESLOTS * NUM_NODES}):          {goodput:.4f}")
print(f"host cells per node:         {[per_node[i] for i in range(NUM_NODES)]}")
if cells <= MAX_RECEIVED:
    print(f"WARNING: only {cells} cells received; the run stopped before {MAX_RECEIVED + 1}, "
          "so the count is incomplete")
if args.clusters:
    exp = PAPER[args.clusters]
    verdict = "matches the paper" if host_cells == exp else f"differs from the paper by {host_cells - exp:+d}"
    print(f"paper (K={args.clusters}):                {exp} ({exp / 16000:.4f}) -> {verdict}")
if args.json:
    with open(args.json, "w") as f:
        json.dump({"clusters": args.clusters, "cells_received": cells, "host_cells": host_cells,
                   "goodput": goodput, "per_node": [per_node[i] for i in range(NUM_NODES)]}, f, indent=1)
