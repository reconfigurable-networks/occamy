#ifndef __NODE_H
#define __NODE_H

#include <vector>
#include <list>
#include <queue>
#include "flow.hpp"

using namespace std;

// TODO Have a parent Bucket type and then 
// have RemoteBucket and LocalBucket inherit from that?
// This might help having unified data structures.
typedef struct {
   int rem_tokens;
   std::deque<Packet*> queue;           // queue of packets
   int priority;
} Bucket;

typedef struct {
   int rem_tokens;
   std::deque<std::pair<int, int>> queue;     // queue of priority and flow IDs
   int priority;
} LocalBucket;

class PriorityQueue : public std::priority_queue<std::pair<int,int>, std::vector<std::pair<int,int>>> {
   public:
   void update(int new_priority, int bucket);
   void assert_does_not_contain(int bucket);
};

class Node{
    int id;                                 // Host number

    std::deque<Flow> local_send_flows;
    std::unordered_map<int,Flow> local_receive_flows;
    // Map of flow ID to flow.
    std::unordered_map<int, Flow> currently_sending_flows;

    // TODO: for all these data structures, instead of a map, have a vector
    // and just have one map that maps nbr to nbr_idx
    int _num_nbrs = 0;
    std::vector<int> nbr_to_idx;
    bool is_failed = false;
    std::vector<int> is_failed_link;

    // Total num packets scheduled per local flow, across all neighbors.
    std::unordered_map<int,int> local_flow_num_pkts_scheduled;
    std::unordered_map<int,LocalBucket*> *local_flow_buckets;
    std::unordered_map<int,bool> *local_flow_allocated;
    std::unordered_map<int,int> *tokens_to_send;
    PriorityQueue** local_flow_queues;
    // Each neighbor has a queue of bucket IDs to send.
    PriorityQueue** send_queues;
    // Each neighbor has a queue of bucket IDs to send tokens for.
    std::queue<int>** token_queues;
    // Each neighbor has a map of bucket IDs to buckets.
    std::unordered_map<int,Bucket*> *buckets;
    // std::unordered_map<int, std::list<Flow>::iterator> last_sent_flow;
    int curr_enqueued_frames = 0;
    int curr_local_frames = 0;
    int *curr_enqueued_frames_per_link;
    int *curr_local_frames_per_link;
    int *max_enqueued_frames_per_link;

    // NDP: packets that need to be retransmitted, ID's by flow, sequence num.
    std::deque<Packet*> ndp_retransmit_queue;

    // FSR
    // std::unordered_map<int, int> active_flows_with_dest;

    // Clusters and neighbors:
    vector<vector<int>> cluster_wise_nbrs;
    int cluster_size;
    int my_cluster_idx;
    int *base_clique_to_cluster_map;

    // Inter-cluster schedule and related members.
    int** schedule_matrix;
    int *cluster_wise_send_schedule;
    int *max_tokens_by_cluster;
    int *ndp_starting_budget;

    // When schedule updates, we'll store a copy of above members'
    // values after update.
    int **next_schedule_matrix;
    int *next_cluster_wise_send_schedule;
    int *prev_max_tokens_by_cluster;
    int *prev_ndp_starting_budget;

    // Neighbor iterators:
    int *cluster_wise_nbr_send_idx;

    // State to process cluster updates:

    bool IN_DRAIN_MODE = false;

    vector<vector<int>> next_cluster_wise_nbrs;
    int next_cluster_size;
    int next_my_cluster_idx;
    int *next_base_clique_to_cluster_map;
    int next_num_nbrs = 0;
    std::vector<int> next_nbr_to_idx;
    std::unordered_map<int,Bucket*> *old_buckets;
    int last_cluster_update_time = 0;
    
    int num_wasted_recv_slots = 0;
    int num_wasted_send_slots = 0;

    // New neighbors:
    Node **next_neighbors;

    Packet *next_pkt_to_send;
    int next_pkt_to_send_nbr;
    Packet *next_recvd_pkt;
    int next_recvd_pkt_nbr;

    std::queue<Packet*> receive_packet_queue;
    std::queue<void*> receive_ctrl_packet_queue;
    Node **neighbors;

    std::deque<RDControl*> *rdc_send_queue;
    std::deque<RDControl*> local_rdc_queue;
    double rd_pacing_delay;

    public:

    Node (int id) : id(id){};

    ~Node();

    void init_schedule(){
        cluster_wise_send_schedule = new int[CLUSTER_SCHEDULE_LEN];
        // -1 Unless set otherwise.
        for (int i=0; i < CLUSTER_SCHEDULE_LEN; i++){
            cluster_wise_send_schedule[i] = -1;
        }
    }

    inline void set_send_slot(int slot_idx, int cluster_idx){
        cluster_wise_send_schedule[slot_idx] = cluster_idx;
    }

    void init_upcoming_schedule(int schedule_len){
        // TODO: Need to figure out how to clear memory for these data structures
        // or simply allocate in the beginning to avoid re-allocation.

        // if (next_cluster_wise_send_schedule) delete[] next_cluster_wise_send_schedule;
        next_cluster_wise_send_schedule = new int[schedule_len];

        // -1 Unless set otherwise.
        for (int i=0; i < schedule_len; i++){
            next_cluster_wise_send_schedule[i] = -1;
        }
    }

    inline void set_new_send_slot(int slot_idx, int cluster_idx){
        next_cluster_wise_send_schedule[slot_idx] = cluster_idx;
    }

    inline void print_next_send_schedule(int schedule_length){
        for (int slot_idx = 0; slot_idx < schedule_length; slot_idx++){
            fprintf(stderr, "%d ", next_cluster_wise_send_schedule[slot_idx]);
        }
        fprintf(stderr, "\n");
    }

    void init_new_clusters();

    void init_upcoming_queues();

    /* Chronology of an update: 
     * (0) Propagate upcoming topology to all nodes
     * (1) Controller sends an update notification to all nodes (instantaneous)
     * (2) Nodes check if update includes a change of clusters
     *     - if yes, they trigger drain mode (with old clusters) and return an
     *       ack to the controller with estimated drain time.
     *     - else, they can update their schedule immediately: drain time is 0.
     * (3) In drain mode, no new traffic is injected, and the only packets sent
     *     are direct to destination.
     * (4) Controller collects acks and decides an absolute update time based on
     *     drain times (TODO?)
     * (5) At absolute update time, controller sends another instantaneous 
     *     notification, and all nodes switch over to new cluster and new schedule.
    */
    void set_upcoming_clusters(vector<vector<int>> &clusters,
                                    unordered_map<int,int> &base_clique_to_cluster);

    uint64_t calc_drain_ticks();

    void update_schedule(int curr_tick);

    void update_clusters(int curr_tick, const vector<Node*> &nodes);

    void set_adjacent_nodes(const vector<Node*> &nodes);


    void set_cluster_wise_nbrs(std::unordered_map<int,int> &base_clique_to_cluster,
									std::vector<std::vector<int>> &clusters);

    void init_queues(bool from_cluster_update=false);

    void fail_node();
    void fail_link(int nbr_id);
    bool is_inter_cluster_link_failed(int cluster_idx){
        for (auto nbr : cluster_wise_nbrs[cluster_idx]){
            // At least one link to the cluster is working. Not failed.
            if (!is_failed_link[nbr_to_idx[nbr]]) return false;
        }
        return true;
    }

    void add_send_flow (Flow flow);
    void add_recv_flow (Flow flow);

    void set_schedule_matrix(int **sched) { schedule_matrix = sched; }
    void set_upcoming_schedule_matrix(int **sched) { next_schedule_matrix = sched; }
    void set_token_counts(const std::vector<vector<int>> &cluster_bandwidth_matrix);
    void set_ndp_budgets(const std::vector<vector<int>> &budget_matrix);
    void update_token_counts(const std::vector<vector<int>> &token_matrix);
    void update_ndp_budgets(const std::vector<vector<int>> &budget_matrix);

    void decide_packet_to_send(int cur_tick);
    void send_packet(int cur_tick);
    void receive_packet (int cur_tick);
    void process_received_packet (int cur_tick);

    void increment_send_tick(int cur_tick){
        int slot_idx = cur_tick % CLUSTER_SCHEDULE_LEN;
        int cluster_idx = cluster_wise_send_schedule[slot_idx];

        if (cluster_idx == -1) return;

        cluster_wise_nbr_send_idx[cluster_idx]++;
        if (cluster_wise_nbr_send_idx[cluster_idx] == cluster_wise_nbrs[cluster_idx].size())
            cluster_wise_nbr_send_idx[cluster_idx] = 0;
    }


    void send_ctrl_packet(int cur_tick);
    void receive_ctrl_packet(int cur_tick);

    void record_pending_local_flows (std::ofstream &outfile);
    void record_current_queue_lengths (std::ofstream &outfile);
    void record_curr_enqueued_frames_per_link (std::ofstream &outfile);
    void record_incomplete_flows (std::ofstream &outfile, int cur_tick);
    void record_max_enqueued_frames_per_link (std::ofstream &outfile);
    void record_wasted_slots (std::ofstream &outfile);
    void adjust_flow_credit (int cur_tick);

    private:

    void enqueue_bucket_for_sending(int bucket_id, int nbr);
    void await_token(int cur_tick, int nbr, Packet *received_packet, int local_flow_id);

    void enqueue_flow_for_sending(int bucket_id, int nbr);
    void schedule_local_flows(int cur_tick, int curr_nbr_id);

    void unschedule_flows_before_update();
    Packet* drain_packets(int nbr_id);

    int get_bucket_id_for_dest(int dst_ip, int nbr_ip);
    bool is_local_bucket(int bucket_id, int nbr_ip);

    void parse_tokens(HBHControl *ctrl_packet, int curr_nbr_id, int cur_tick);
    void forward_packet(int cur_tick, Packet *received_packet);
    void receive_packet_destined_to_this_node(int cur_tick, Packet *received_packet);

    RDControl* send_rdc (int cur_tick);
    void receive_rdc (int cur_tick, RDControl *received_rdc);
    void receive_rdc_destined_to_this_node(int cur_tick, RDControl *received_rdc);
    void forward_rdc_packet(int cur_tick, RDControl *received_rdc);

    int get_send_neighbour(int cur_tick){
        int slot_idx = cur_tick % CLUSTER_SCHEDULE_LEN;
        int cluster_idx = cluster_wise_send_schedule[slot_idx];

        if (cluster_idx == -1) return -1;
            
        int nbr = cluster_wise_nbrs[cluster_idx][cluster_wise_nbr_send_idx[cluster_idx]];
        if(base_clique_to_cluster_map[nbr / BASE_CLIQUE_SIZE] != cluster_idx){
            fprintf(stderr, "[Node %d] expected to send to cluster %d, but nbr %d (idx %d) is not in that cluster\n",
                    id, cluster_idx, nbr, cluster_wise_nbr_send_idx[cluster_idx]);
            assert(false);
        }
        return nbr;
    }

    inline bool is_this_intra_cluster_slot(int tick){
        return (cluster_wise_send_schedule[tick % CLUSTER_SCHEDULE_LEN] == my_cluster_idx);
    }

};

#endif