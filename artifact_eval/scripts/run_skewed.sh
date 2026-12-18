SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" &> /dev/null && pwd)
SCRIPT_PATH="${SCRIPT_DIR}/$(basename -- "${BASH_SOURCE[0]}")"

SIM_EXECUTABLE=/home/ns624/semi-ORNs/sim
TRACE_FILE="${SCRIPT_DIR}/../traces/4096nodes_345Gbps_0.2816s_prob_skewed_B_Web.txt"
CIRC_SCHED_FILE="${SCRIPT_DIR}/../circuit-schedules/quantized_schedule_4096_base=16_32clusters_fit=TM_strat=prob_B_Web"

NUM_NODES=4096
BASE_CLUSTER_SIZE=16
NUM_CLUSTERS=32
LOAD_FRAC=0.52
OUTPUT_DIR="${SCRIPT_DIR}/../output/${NUM_NODES}nodes_${NUM_CLUSTERS}clusters_L=${LOAD_FRAC}_50M_timeslots_skewed"

$SIM_EXECUTABLE -i $TRACE_FILE -o $OUTPUT_DIR -n $NUM_NODES -b $BASE_CLUSTER_SIZE -g $CIRC_SCHED_FILE -L $LOAD_FRAC --slot-length 5.632e-9 --payload-length 244 --propagation-delay 5e-07 --max-ticks 50000000 --cc-strategy HBH --hbh-pause-local-flows-queue-len 20 -c
