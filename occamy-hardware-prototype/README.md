# Occamy hardware prototype

FPGA-based prototype of Occamy (NSDI 2027, "Occamy: A Semi-Oblivious Reconfigurable Datacenter
Network"), written in Bluespec SystemVerilog. Each node's NIC implements Occamy's routing,
forwarding and congestion control, and a circuit switch connects the nodes. As in § 4.3, the
network is simulated cycle-accurately in Questa: 156.25 MHz nodes, 10 Gbps Ethernet MAC models,
64 B cells. The code builds on the Shoal and Shale prototypes, hence names like
`ShoalMultiSimTop` and `ShaleUtil.bsv`.

| Path | Contents |
|---|---|
| `occamy/` | 16 nodes, 2 or 4 clusters, congestion control off. Used for Fig 5 (bottom). |
| `occamy-cc/` | 6 nodes, 2 clusters, token-based congestion control (§ 4.2, Appendix C). |
| `scripts/` | setup, run, scoring and plotting scripts |
| `reference/` | expected results, and inputs for the packet simulator's Fig 5 bars |
| `connectal/`, `fpgamake/` | submodules; connectal is v17.01.1 plus `patches/connectal-17.01.1.patch` |

In each design, `occamy-NIC/bsv/Scheduler.bsv` holds the NIC logic, `circuit-switch/bsv/` the
switch, `occamy-hw-simulator/` the top level, test program and `Makefile`, and
`lib/bsv/ShaleUtil.bsv` the network parameters.

## Claims

1. **Fig 5 (bottom), prototype:** 16 nodes, permutation traffic, 1000 timeslots: 8438 host
   cells delivered with 2 clusters (goodput 0.5274) and 8868 with 4 (0.5543). The simulation is
   deterministic, so `run_fig5.sh` reproduces these exactly.
2. **Fig 5 (bottom), simulator:** from the Occamy packet simulator (top level of this repository); values in
   `reference/expected.json`.
3. **Fig 5 (top):** analytical model, drawn by `plot_fig5.py`.
4. **Congestion control in hardware (§ 4.2, Appendix C):** `occamy-cc` runs with PIEO queues,
   token return queues and per-bucket token counts, and matches the reference run.

**Limitations.** Fig 5 runs with congestion control off in both the prototype and the
simulator. `occamy-cc` is shown at 6 nodes: a 16-node build ran out of memory (31 GB) in the
Bluespec compiler. Runtime schedule updates (Appendix C) are not implemented; the schedule is
fixed at start-up. In the output, `occamy-cc`'s round 1 carries no traffic (the NICs start before
the switch), `LATENCY` always prints 0 (not measured), and a few all-zero cells at the start of a
round show up as `GOT CORRUPTED PKT` / `GOT WRONG PKT`.

## Requirements

- x86-64 Linux; we used Ubuntu 22.04, 8 cores, 31 GB of memory.
- Intel Quartus Prime Standard 17.0 (generates the Ethernet simulation models; no FPGA needed).
- Questa-Intel FPGA Starter Edition (we used 2022.4, from Quartus Prime Pro 23.1) with its free
  license from the Intel Self-Service Licensing Center, issued for the machine's network card.
- bsc 2023.01, bsc-contrib, Python 2.7 with `ply`, Python 3 with `matplotlib` and `numpy`,
  gcc/g++ 9, make, `flock`. The `Dockerfile` installs these.

Setup takes about 5 minutes, the getting-started run about 25 minutes, and each Fig 5
configuration about 75 minutes to build (both at once on 8 cores) plus about 1.5 hours to simulate.

## Setup

```
git clone --recursive https://github.com/reconfigurable-networks/occamy.git && cd occamy/occamy-hardware-prototype
```

Either use Docker on an x86-64 Linux host, with Quartus, Questa and the license mounted from the
host (`--network host` lets Questa see the NIC the license is locked to):

```
sudo docker build --tag occamy .
sudo docker run -it --network host \
    -v /path/to/intelFPGA/17.0:/quartus_dir -v /path/to/intelFPGA_pro/23.1/questa_fse:/questa_dir \
    -v /path/to/license.dat:/license.dat -v $(pwd):/root/occamy-hardware-prototype occamy /bin/bash
```

or install the tools natively, with bsc on `PATH`, `BLUESPECDIR` set to bsc's `lib` directory
and `BSC_CONTRIB_DIR` to bsc-contrib's `inst/lib`. Then put Quartus and Questa on `PATH`
(container paths shown) and run the one-time setup:

```
export QUARTUS_64BIT=1 QUARTUS_ROOTDIR=/quartus_dir/quartus
export QSYS_ROOTDIR=$QUARTUS_ROOTDIR/sopc_builder/bin
export PATH=$QUARTUS_ROOTDIR/bin:$QSYS_ROOTDIR:/questa_dir/linux_x86_64:$PATH
export LM_LICENSE_FILE=/license.dat
scripts/setup.sh
```

`setup.sh` applies the connectal patch and generates the 10GBASE-R PHY simulation model.

## Getting started (about 25 minutes)

```
scripts/run_cc.sh
```

This builds and runs `occamy-cc`, then prints per-node statistics for each of 3 rounds and counts
of congestion-control events. Rounds 2 and 3 should show `RECEIVED HOST PKT [14, 15, 13, 14, 15,
13]`, and the last line should be `result: matches the reference run`. Output goes to
`results/cc/`.

## Reproducing Fig 5

```
scripts/run_fig5.sh 2      # 2 clusters; can run at the same time as K=4
scripts/run_fig5.sh 4      # 4 clusters
python3 scripts/plot_fig5.py
```

Each `run_fig5.sh` builds `occamy/` for K clusters, simulates until 1000 timeslots of cells have
been received, and counts the host cells delivered (`scripts/goodput.py`). It should end with
`host cells delivered: 8438` (K=2) or `8868` (K=4) and `-> matches the paper`. `plot_fig5.py`
writes `results/fig5_bottom.pdf` from these runs plus the simulator values, and
`results/fig5_top.pdf`; with `--paper` it plots the paper's numbers without any runs.

**Simulator bars.** `reference/simulator/run_sim.sh <simulator binary> [delay]` runs the packet
simulator (commit `100c8ba`) on the same setup. At the paper's stated 742.4 ns propagation delay
it gives 8436 and 8868 cells. The paper's bars (8438 and 8864) correspond to a 6-timeslot delay.

## Building by hand

```
cd occamy/occamy-hw-simulator && source env_vars.sh       # or occamy-cc/occamy-hw-simulator
make build.vsim K=2 PROJECTDIR=vsim_k2                   # occamy-cc: make build.vsim
(cd vsim_k2 && vsim -c -suppress 14408,16154 -sv_lib xsimtop work.xsimtop -do "quit -f")
make run.vsim PROJECTDIR=vsim_k2
```

The `vsim -c` line optimizes the design once. Otherwise the first run fails with
`connect error`, because the test program waits only about 17 seconds for Questa to start. The
test program never exits; stop it once it has printed what you need. `RUN_ARGS` is explained in
`env_vars.sh`.

## Provenance

`occamy/` is the code behind the paper's prototype numbers; the 2- and 4-cluster versions differed
only in four constants and the schedule length, now selected with `K`. `occamy-cc/` compiles its
forward buffers as a separate module (`mkFwdRingBufferCC`), which cuts the build from 25 to 6
minutes without changing the simulation output.

## License

MIT (see `LICENSE`); connectal and fpgamake keep their own licenses.
