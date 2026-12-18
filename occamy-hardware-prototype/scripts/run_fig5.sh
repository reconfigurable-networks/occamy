#!/bin/bash
# Fig 5 (bottom), prototype bars: build and run the 16-node prototype with K clusters, then count
# delivered host cells over 1000 timeslots. About 75 min to build and 1.5 h to run.
# K=2 and K=4 can run at the same time (about 8 GB of memory each).
# usage: scripts/run_fig5.sh <2|4>    (REBUILD=1 to force a fresh build)
# Output: results/fig5_k<K>/{build.log,preopt.log,run.log,transcript,goodput.txt,goodput.json}
set -euo pipefail
K=${1:-}
case "$K" in 2|4) ;; *) echo "usage: $0 <2|4>   (number of clusters)"; exit 1 ;; esac
REPO=$(cd "$(dirname "$0")/.." && pwd)
source "$REPO/scripts/common.sh"
SIM=$REPO/occamy/occamy-hw-simulator
PD=vsim_k$K
OUT=$REPO/results/fig5_k$K
mkdir -p "$OUT"
check_tools
cd "$SIM"
source ./env_vars.sh

if [ "${REBUILD:-0}" = 1 ] || [ ! -f "$PD/xsimtop.so" ] || [ ! -f "$PD/bin/ubuntu.exe" ]; then
    log "building occamy K=$K into $SIM/$PD (log: $OUT/build.log)"
    build "$PD" "$OUT/build.log" K="$K"
    log "build done"
fi
preopt "$PD" "$OUT/preopt.log"

# goodput.py counts the first 1000 * 16 + 16 received cells; stop a little after that.
needed=$(( 1000 * 16 + 16 + 200 ))
log "running with RUN_ARGS='$RUN_ARGS'; stopping after $needed received cells"
start_run "$PD" "$OUT/run.log"
trap 'stop_run "$PD"' EXIT
deadline=$(( SECONDS + 6 * 3600 ))
reason="timed out after 6 h"
last=$SECONDS
while kill -0 "$RUN_PG" 2>/dev/null; do
    sleep 30
    n=$(grep -c "Received cell with src_mac=" "$PD/transcript" 2>/dev/null || true)
    n=${n:-0}
    if [ $(( SECONDS - last )) -ge 600 ]; then log "received cells: $n / $needed"; last=$SECONDS; fi
    if [ "$n" -ge "$needed" ]; then reason="enough cells"; break; fi
    [ "$SECONDS" -ge "$deadline" ] && break
done
kill -0 "$RUN_PG" 2>/dev/null || reason="simulation exited early (see $OUT/run.log)"
log "stopping: $reason"
stop_run "$PD"; trap - EXIT
cp "$PD/transcript" "$OUT/transcript"
python3 "$REPO/scripts/goodput.py" --clusters "$K" --json "$OUT/goodput.json" "$OUT/transcript" | tee "$OUT/goodput.txt"
