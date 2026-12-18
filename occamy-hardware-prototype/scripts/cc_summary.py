#!/usr/bin/env python3
"""Summarize a occamy-cc (6-node, congestion control) run and compare it with the reference run.

usage: cc_summary.py <run.log> <transcript>
  run.log:    output of `make run.vsim` (host statistics, printed after each of the 3 rounds)
  transcript: Questa transcript (per-cell events from the NICs)
"""
import json
import os
import re
import sys

REF = json.load(open(os.path.join(os.path.dirname(__file__), "..", "reference", "expected.json")))["occamy_cc"]
STATS = ["TIME SLOTS", "RECEIVED HOST PKT", "MAX BUFFER LEN"]
TOKEN_EVENTS = {
    "tokens attached to sent cells": "Attaching token for bkt",
    "token count decremented": "Decreasing tokens",
    "token count incremented": "Increasing tokens",
    "forwarded cells chosen": "chose to send FWD cell",
    "host cells chosen": "chose to send HOST cell",
}

log, transcript = sys.argv[1], sys.argv[2]
stat_re = re.compile(r"^\[P(\d+)\] (TIME SLOTS|RECEIVED HOST PKT|MAX BUFFER LEN) = (\d+)")
rounds = []
for line in open(log, errors="replace"):
    m = stat_re.match(line)
    if not m:
        continue
    port, key, val = int(m.group(1)), m.group(2), int(m.group(3))
    if port == 0 and key == "TIME SLOTS":
        rounds.append({k: {} for k in STATS})
    if rounds:
        rounds[-1][key][port] = val

nodes = REF["nodes"]
table = [{k: [r[k].get(p) for p in range(nodes)] for k in STATS} for r in rounds]
print(f"occamy-cc: {nodes} nodes, {len(rounds)} rounds of statistics")
for i, r in enumerate(table, 1):
    print(f"  round {i}:")
    for k in STATS:
        print(f"    {k:18s} {r[k]}")

counts = {name: 0 for name in TOKEN_EVENTS}
for line in open(transcript, errors="replace"):
    for name, pat in TOKEN_EVENTS.items():
        if pat in line:
            counts[name] += 1
print("  congestion-control events in the transcript (all rounds):")
for name, n in counts.items():
    print(f"    {name:30s} {n}")

ok = table == REF["rounds"] and counts == REF["token_events"]
print("result: " + ("matches the reference run" if ok else "DIFFERS from the reference run in reference/expected.json"))
sys.exit(0 if ok else 1)
