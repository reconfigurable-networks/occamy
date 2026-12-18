# Source this before `make run.vsim`.
export BOARD=vsim
# RUN_ARGS (read by cpp/test_sim.cpp), in order:
#   switch: <start switching flag> <switch timeslot, unused by MacSwitch>
#   host:   <seconds per round>
#   NIC:    <server index> <rate> <timeslot length in cycles> <cycles to generate traffic> <chunk size>
# The testbench runs 3 rounds and prints per-node statistics after each one.
export RUN_ARGS="1 50 300 0 10 50 1500 8"
