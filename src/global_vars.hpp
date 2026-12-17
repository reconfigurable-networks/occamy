#ifndef __GLOBAL_VARS_H
#define __GLOBAL_VARS_H

#include <fstream>
#include <atomic>
#include <vector>
#include <boost/iostreams/stream.hpp>

extern std::ofstream fct_csv, logfile;
extern std::ifstream trace;
extern int PAYLOAD_LENGTH;
extern double LOAD_FACTOR, SLOT_LENGTH_INCL_GB;
extern int PROP_DELAY_TS;
extern int VERBOSE_LEVEL;
extern int NUM_NODES;
extern std::atomic_uint64_t total_frames_recvd;
extern std::vector<std::vector<uint64_t>> recvd_traffic_matrix;
extern int BASE_CLIQUE_SIZE;
extern int CLUSTER_SCHEDULE_LEN;
extern int NUM_BASE_CLIQUES;
extern bool SINGLE_LINK_INTER;
extern int CLUSTER_SIZE;
extern int NUM_CLUSTERS;
extern int CELLS_PER_TIMESLOT;

extern bool *is_failed_node;

// Congestion control.
extern bool USE_FSR;
extern double TOTAL_FSR;
#define MAX_FLOW_CREDIT 4.0

extern bool USE_HBH;
// extern int MAX_TOKENS_FIRSTHOP_BUCKET;
extern int MAX_TOKENS_PER_BUCKET;
extern int DIRECT_TO_DEST_BUCKET;
extern int LOCAL_FLOWS_MAX_QUEUE_LEN;
extern int MAX_PENDING_CELLS_PER_LOCAL_FLOW;

#define INVALID_BUCKET -1
#define MAX_TOKENS_PER_PACKET 10

extern bool USE_NDP;
extern int NDP_CELLS_PER_PULL;
// extern int NDP_STARTING_BUDGET;
extern double NDP_TARGET_BW_FACTOR;
extern int NDP_MAX_QUEUE_LENGTH;

#endif