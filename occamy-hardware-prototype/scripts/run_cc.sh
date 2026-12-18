#!/bin/bash
# Getting-started experiment: build and run the 6-node prototype with token-based congestion
# control (occamy-cc), then summarize its statistics. About 6 min to build and 17 min to run.
# usage: scripts/run_cc.sh            (REBUILD=1 to force a fresh build)
# Output: results/cc/{build.log,preopt.log,run.log,transcript,summary.txt}
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
source "$REPO/scripts/common.sh"
SIM=$REPO/occamy-cc/occamy-hw-simulator
PD=vsim
OUT=$REPO/results/cc
mkdir -p "$OUT"
check_tools
cd "$SIM"
source ./env_vars.sh

if [ "${REBUILD:-0}" = 1 ] || [ ! -f "$PD/xsimtop.so" ] || [ ! -f "$PD/bin/ubuntu.exe" ]; then
    log "building occamy-cc into $SIM/$PD (log: $OUT/build.log)"
    build "$PD" "$OUT/build.log"
    log "build done"
fi
preopt "$PD" "$OUT/preopt.log"

# The testbench runs 3 rounds of (2 s + <seconds per round> + 15 s) and then idles forever,
# so stop it once all rounds have printed their statistics.
round_s=$(echo "$RUN_ARGS" | awk '{print $3}')
done_after=$(( 3 * (2 + round_s + 15) + 15 ))
log "running with RUN_ARGS='$RUN_ARGS'; stopping after ${done_after} s (3 rounds)"
start_run "$PD" "$OUT/run.log"
trap 'stop_run "$PD"' EXIT
deadline=$(( SECONDS + done_after + 1800 ))
reason="timed out"
while kill -0 "$RUN_PG" 2>/dev/null; do
    host=$(pgrep -g "$RUN_PG" -f bin/ubuntu.exe | head -1 || true)
    if [ -n "$host" ]; then
        el=$(ps -o etimes= -p "$host" | tr -d ' ' || true)
        if [ -n "$el" ] && [ "$el" -ge "$done_after" ]; then reason="3 rounds done"; break; fi
    fi
    [ "$SECONDS" -ge "$deadline" ] && break
    sleep 10
done
kill -0 "$RUN_PG" 2>/dev/null || reason="simulation exited early (see $OUT/run.log)"
log "stopping: $reason"
stop_run "$PD"; trap - EXIT
cp "$PD/transcript" "$OUT/transcript"
python3 "$REPO/scripts/cc_summary.py" "$OUT/run.log" "$OUT/transcript" | tee "$OUT/summary.txt"
