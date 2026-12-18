# Source this before `make run.vsim`.
export BOARD=vsim
# RUN_ARGS (read by cpp/test_sim.cpp), in order:
#   switch: <start switching flag> <switch timeslot, unused by MacSwitch>
#   host:   <seconds per round; round 0 is a fixed 60 s warm-up>
#   NIC:    <server index> <rate> <timeslot length in cycles> <cycles to generate traffic> <chunk size>
# Fig 5 (bottom): 25-cycle (160 ns) timeslots; traffic runs long enough to cover 1000 timeslots
# of received cells, which scripts/goodput.py counts.
export RUN_ARGS="1 25 10000 0 10 25 50000 8"
