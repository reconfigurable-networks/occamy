#ifndef __FLOW_H
#define __FLOW_H

#include "global_vars.hpp"

// TODO: Define a ControlPacket struct.
struct Packet{
    int src_ip;
    int dst_ip;
    int flow_id;

    int src_mac;
    int dst_mac;

    int generated_tick;
    int sequence_num;
    int bucket_id;          // sent using which bucket?

    int sent_tick_mac;      // To simulate propagation delay
};

struct Flow{
    int flow_id;
    int start_tick;
    int src_ip;
    int dst_ip;
    int num_frames;
    int size_bytes;
    int remaining_frames;
    int frames_to_schedule;
    double credit;
    int budget;
};

typedef struct {
    int num_tokens;
    int token_bucket_ids[MAX_TOKENS_PER_PACKET];
    int token_bucket_counts[MAX_TOKENS_PER_PACKET];
} HBHControl;

typedef enum {PULL, DROP, NACK, INVALID} RDCType;

typedef struct {
   RDCType type;
   int src_ip;
   int dst_ip;
   int hops;
   int sequence_num;
   int flow_id;
} RDControl;

#endif