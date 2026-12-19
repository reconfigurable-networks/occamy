
#include "global_vars.hpp"

std::atomic_uint64_t total_frames_recvd = 0;
std::ofstream fct_csv, logfile;
std::ifstream trace;
int PAYLOAD_LENGTH;
double LOAD_FACTOR, SLOT_LENGTH_INCL_GB;
int PROP_DELAY_TS;
int VERBOSE_LEVEL = 0;
int NUM_NODES;
int BASE_CLIQUE_SIZE;
int NUM_BASE_CLIQUES;
int CLUSTER_SIZE;
int NUM_CLUSTERS;
int CELLS_PER_TIMESLOT = 1;

// Congestion control.
bool USE_FSR = false;
double TOTAL_FSR = 1;

bool USE_HBH = false;
int MAX_TOKENS_PER_BUCKET = 2;
int DIRECT_TO_DEST_BUCKET = 0;
int LOCAL_FLOWS_MAX_QUEUE_LEN = 50;
int MAX_PENDING_CELLS_PER_LOCAL_FLOW = 10;
int SHORT_FLOW_THRESHOLD_CELLS = 42; // 10KB flows, 244B payload
int MAX_LOCAL_PACKETS_SCHEDULED_PER_TIMESLOT = 5;

bool USE_NDP = false;
int NDP_CELLS_PER_PULL;
// int NDP_STARTING_BUDGET = 1;
double NDP_TARGET_BW_FACTOR;
int NDP_MAX_QUEUE_LENGTH = 0;

int CLUSTER_SCHEDULE_LEN = 1000;

bool SINGLE_LINK_INTER = false;