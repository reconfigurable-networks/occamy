# Helpers shared by run_cc.sh and run_fig5.sh. Source, don't run.

log() { echo "[$(date '+%F %T')] $*"; }
die() { log "ERROR: $*"; exit 1; }

check_tools() {
    local t missing=""
    for t in bsc quartus_sh ip-generate vsim vlog python python3 flock g++; do
        command -v "$t" >/dev/null 2>&1 || missing="$missing $t"
    done
    [ -z "$missing" ] || die "not on PATH:$missing (see README, 'Toolchain')"
    [ -n "${LM_LICENSE_FILE:-}${SALT_LICENSE_SERVER:-}" ] || die "LM_LICENSE_FILE is not set (Questa license)"
    [ -f "$REPO/connectal/Makefile.connectal" ] || die "connectal submodule missing: run scripts/setup.sh"
    git -C "$REPO/connectal" apply --reverse --check "$REPO/patches/connectal-17.01.1.patch" 2>/dev/null \
        || die "connectal is not patched: run scripts/setup.sh"
    [ -f "$REPO/connectal/out/vsim/simulation/altera_xcvr_10gbaser_wrapper/altera_xcvr_10gbaser_wrapper.v" ] \
        || die "10GBASE-R PHY simulation model missing: run scripts/setup.sh"
}

# build <project dir name> <log file> [make args...]
build() {
    local pd=$1 logf=$2; shift 2
    rm -rf "$pd"
    if ! make build.vsim PROJECTDIR="$pd" "$@" > "$logf" 2>&1; then
        tail -30 "$logf"; die "build failed, see $logf"
    fi
    [ -f "$pd/xsimtop.so" ] && [ -f "$pd/bin/ubuntu.exe" ] || die "build produced no simulator, see $logf"
}

# The host program starts vsim and gives it only ~17 s to come up. The first start of a new build
# spends longer than that optimizing the design, so optimize it once up front.
preopt() {
    local pd=$1 logf=$2
    (cd "$pd" && vsim -c -suppress 14408,16154 -sv_lib xsimtop work.xsimtop -do "quit -f") > "$logf" 2>&1 || true
    if grep -qE "License Issue|Unable to checkout|Fatal" "$logf"; then
        grep -E "License Issue|Unable to checkout|Error|Fatal" "$logf" | head; die "vsim could not start, see $logf"
    fi
    rm -f "$pd"/work/_lock "$pd"/work/*_lock
}

# Start `make run.vsim` in its own process group; sets RUN_PG.
start_run() {
    local pd=$1 logf=$2
    rm -f "$pd/transcript"
    setsid make run.vsim PROJECTDIR="$pd" > "$logf" 2>&1 < /dev/null &
    RUN_PG=$!
}

stop_run() {
    local pd=$1
    kill -TERM -- "-$RUN_PG" 2>/dev/null || true
    sleep 5
    kill -KILL -- "-$RUN_PG" 2>/dev/null || true
    rm -f "$pd"/work/_lock "$pd"/work/*_lock
}
