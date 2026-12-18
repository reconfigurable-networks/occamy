# Occamy hardware simulator: 16 nodes (Occamy NICs) connected through a circuit switch, all
# simulated in Questa over 10G Ethernet MACs. This is the configuration of the paper's Fig 5
# (bottom): permutation traffic (node i sends to node (i+1) % 16), token congestion control
# disabled, K = 2 or 4 clusters.
#
#   make build.vsim K=2 PROJECTDIR=vsim_k2     # or K=4 PROJECTDIR=vsim_k4
#   make run.vsim PROJECTDIR=vsim_k2           # needs RUN_ARGS, see env_vars.sh
#
# scripts/run_fig5.sh builds, runs and scores one configuration.

PROJECT_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
REPO_DIR := $(abspath $(PROJECT_DIR)/../..)
CONNECTALDIR ?= $(REPO_DIR)/connectal

# Number of clusters (the network always has 16 nodes).
K ?= 2
ifeq ($(K),4)
CONNECTALFLAGS += -D OCCAMY_K4
else ifneq ($(K),2)
$(error K must be 2 or 4)
endif

S2H_INTERFACES = ShoalMultiSimTopRequest:ShoalMultiSimTop.request
H2S_INTERFACES = ShoalMultiSimTop:ShoalMultiSimTopIndication
BSVFILES = $(PROJECT_DIR)/bsv/ShoalMultiSimTop.bsv
CPPFILES = $(PROJECT_DIR)/cpp/test_sim.cpp

CONNECTALFLAGS += -D DataBusWidth=128
CONNECTALFLAGS += --bsvpath=$(CONNECTALDIR)/bsv/
CONNECTALFLAGS += --bsvpath=$(PROJECT_DIR)/../circuit-switch/bsv/
CONNECTALFLAGS += --bsvpath=$(PROJECT_DIR)/../occamy-NIC/bsv/
CONNECTALFLAGS += --bsvpath=$(PROJECT_DIR)/../lib/bsv/
CONNECTALFLAGS += --bsvpath=$(PROJECT_DIR)/../lib/generated/
CONNECTALFLAGS += --bsvpath=$(PROJECT_DIR)/../lib/pieo/

# This flag enables PhySwitch instead of MacSwitch
# CONNECTALFLAGS += -D CW_PHY_SIM

CONNECTALFLAGS += -D NIC_SIM
CONNECTALFLAGS += -D MULTI_NIC

CONNECTALFLAGS += --bscflags="-show-schedule -show-range-conflict +RTS -K96777216 -RTS -demote-errors G0066:G0045 -suppress-warnings G0046:G0020:S0015:S0080:S0039 -steps-max-intervals 20"

CONNECTALFLAGS += --verilog $(IPDIR)/$(BOARD)/simulation/mac_10gbe
CONNECTALFLAGS += --verilog $(IPDIR)/$(BOARD)/simulation/altera_xcvr_10gbaser_wrapper
CONNECTALFLAGS += --verilog $(PROJECT_DIR)/../lib/pieo_rtl

# Generates the Altera 10G MAC simulation model into $(IPDIR)/$(BOARD)/simulation/mac_10gbe.
# That directory is shared by every build, so the lock keeps parallel builds from generating it
# at the same time.
prebuild::
	(cd $(PROJECTDIR) && mkdir -p $(IPDIR) && BUILDCACHE_CACHEDIR=$(BUILDCACHE_CACHEDIR) flock $(IPDIR)/.generate-mac.lock $(BUILDCACHE) quartus_sh -t $(PROJECT_DIR)/../lib/scripts/generate-mac.tcl)

include $(CONNECTALDIR)/Makefile.connectal
