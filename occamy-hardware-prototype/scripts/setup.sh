#!/bin/bash
# One-time setup, run from anywhere inside the repository:
#   1. check out the connectal and fpgamake submodules,
#   2. apply patches/connectal-17.01.1.patch (the connectal changes the paper's runs used),
#   3. generate the Altera 10GBASE-R PHY simulation model with Quartus (about 2 minutes).
# Quartus (quartus_sh, ip-generate) must be on PATH; see README.
set -euo pipefail
REPO=$(cd "$(dirname "$0")/.." && pwd)
cd "$REPO"

if [ ! -f connectal/Makefile.connectal ] || [ ! -f fpgamake/tcl/ipcore.tcl ]; then
    git submodule update --init
fi

PATCH=$REPO/patches/connectal-17.01.1.patch
if git -C connectal apply --reverse --check "$PATCH" 2>/dev/null; then
    echo "connectal: patch already applied"
else
    git -C connectal apply "$PATCH"
    echo "connectal: applied $(basename "$PATCH")"
fi

IP=$REPO/connectal/out/vsim/simulation/altera_xcvr_10gbaser_wrapper
if [ -f "$IP/altera_xcvr_10gbaser_wrapper.v" ]; then
    echo "10GBASE-R PHY simulation model: already generated"
else
    command -v quartus_sh >/dev/null || { echo "quartus_sh is not on PATH (see README)"; exit 1; }
    tmp=$(mktemp -d)
    cat > "$tmp/board.tcl" <<TCL
set partname {5SGXEA7N2F45C2}
set boardname {vsim}
set ipdir {$REPO/connectal/out}
set connectaldir {$REPO/connectal}
set SIMULATION {}
TCL
    echo "10GBASE-R PHY simulation model: generating (log: connectal/out/generate-phy.log)"
    mkdir -p "$REPO/connectal/out"
    (cd "$tmp" && quartus_sh -t "$REPO/occamy/lib/scripts/connectal-synth-phy.tcl") > "$REPO/connectal/out/generate-phy.log" 2>&1
    rm -rf "$tmp"
    [ -f "$IP/altera_xcvr_10gbaser_wrapper.v" ] || { tail -20 "$REPO/connectal/out/generate-phy.log"; echo "generation failed"; exit 1; }
    echo "10GBASE-R PHY simulation model: done"
fi
echo "setup complete"
