#include <cassert>
#include <mutex>
#include <unordered_map>

#include "global_vars.hpp"
#include "node.hpp"

using namespace std;

// Mutex for FCT writing.
std::mutex fct_mtx;
std::mutex recv_tm_mtx;

const char* RDControl_to_str(RDControl *msg){
	switch(msg->type) {
		case PULL:
			return "PULL";
		case DROP:
			return "DROP";
		case NACK:
			return "NACK";
		default:
			return  "invalid";
	};
}

Node::~Node () {
	for (int i=0; i < _num_nbrs; i++){
		delete[] send_queues[i];
		delete[] token_queues[i];
		delete[] local_flow_queues[i];
	}
	delete[] local_flow_allocated;
	delete[] local_flow_buckets;
	delete[] local_flow_queues;
	delete[] send_queues;
	delete[] token_queues;
	delete[] buckets;
	delete[] curr_local_frames_per_link;
	delete[] curr_enqueued_frames_per_link;
	delete[] neighbors;
	if (rdc_send_queue) delete[] rdc_send_queue;
}

void Node::add_send_flow (Flow flow) {
	assert(!is_failed);
   	local_send_flows.push_back(flow);
}

void Node::add_recv_flow (Flow flow) {
   	local_receive_flows[flow.flow_id] = flow;
   	assert(!is_failed);
	local_receive_flows[flow.flow_id] = flow;
}

// TODO: In current setting, we're assuming that the clusters themselves don't
// get updated, only the inter-cluster schedule gets updated based on the demand.
// Maybe add this flexibility later.
void Node::set_cluster_wise_nbrs(std::unordered_map<int,int> &base_clique_to_cluster,
									std::vector<std::vector<int>> &clusters){
	base_clique_to_cluster_map = new int[NUM_BASE_CLIQUES];
	for (auto &entry : base_clique_to_cluster){
		base_clique_to_cluster_map[entry.first] = entry.second;
	}

	int my_base_clique_idx = id / BASE_CLIQUE_SIZE;
    int my_idx_within_clique = id % BASE_CLIQUE_SIZE;
    my_cluster_idx = base_clique_to_cluster_map[my_base_clique_idx];
    int my_base_clique_idx_within_cluster = -1;

    // What is the idx of my clique within the cluster.
    for(int i = 0; i < clusters[my_cluster_idx].size(); i++){
        if (clusters[my_cluster_idx][i] == my_base_clique_idx){
            my_base_clique_idx_within_cluster = i;
            break;
        }
    }

	int num_clusters = clusters.size();
	cluster_size = NUM_BASE_CLIQUES / num_clusters;
    cluster_wise_nbrs.resize(num_clusters);
	cluster_wise_nbr_send_idx = new int[num_clusters];
    nbr_to_idx.resize(NUM_NODES);
	std::fill(nbr_to_idx.begin(), nbr_to_idx.end(), -1);
	int nbrs_per_inter = SINGLE_LINK_INTER ? 1 : cluster_size;
	_num_nbrs = 0;
    
    for (int cluster_idx = 0; cluster_idx < clusters.size(); cluster_idx++){
        // Handle intra-cluster nodes separately.
        if (cluster_idx == my_cluster_idx)
            continue;

        // For inter-cluster slots, connect base cliques in each cluster.
		// For each such pair, each node connects to its
		// corresponding nbr across the two base cliques.
		// So each node has one nbr for each clique in the cluster.
		cluster_wise_nbrs[cluster_idx].resize(nbrs_per_inter);
		for (int i = 0; i < clusters[cluster_idx].size(); i++) {
			int clique_idx = clusters[cluster_idx][(my_base_clique_idx_within_cluster + i) 
								% clusters[cluster_idx].size()];
			int nbr = (clique_idx * BASE_CLIQUE_SIZE) + my_idx_within_clique;
			cluster_wise_nbrs[cluster_idx][i] = nbr;
			nbr_to_idx[nbr] = _num_nbrs++;
			if (SINGLE_LINK_INTER) break;
		}

		// Init iterators.
		cluster_wise_nbr_send_idx[cluster_idx] = 0;
    }

    // Intra-cluster nbrs. For each base clique within my cluster,
    // connect to each node within the clique.
	int my_cluster_size = (cluster_size * BASE_CLIQUE_SIZE) - 1;
    cluster_wise_nbrs[my_cluster_idx].resize(my_cluster_size);
    int nbr_idx = 0;
    for (int i = 0; i < clusters[my_cluster_idx].size(); i++) {
        int clique_idx = clusters[my_cluster_idx][(my_base_clique_idx_within_cluster + i) 
                                % clusters[my_cluster_idx].size()];
        for (int j = 0; j < BASE_CLIQUE_SIZE; j++){
            int nbr = (clique_idx * BASE_CLIQUE_SIZE) 
                            + ((my_idx_within_clique + j) % BASE_CLIQUE_SIZE);
            if (nbr == id)
                continue;
            cluster_wise_nbrs[my_cluster_idx][nbr_idx++] = nbr;
			nbr_to_idx[nbr] = _num_nbrs++;
        }
    }

	// Init intra-cluster iterators.
	// TODO: Handle corner case for BASE_CLIQUE_SIZE = 1.
	cluster_wise_nbr_send_idx[my_cluster_idx] = 0;

	is_failed_link.resize(_num_nbrs);
	std::fill(is_failed_link.begin(), is_failed_link.end(), false);
}

// TODO: Minimize repetition with set_cluster_wise_nbrs.
// This function simply calculates the new nbrs acc to the updated clusters.
void Node::set_upcoming_clusters(std::vector<std::vector<int>> &clusters,
	std::unordered_map<int,int> &base_clique_to_cluster){

	next_base_clique_to_cluster_map = new int[NUM_BASE_CLIQUES];
	for (auto &entry : base_clique_to_cluster){
		next_base_clique_to_cluster_map[entry.first] = entry.second;
	}

	int my_base_clique_idx = id / BASE_CLIQUE_SIZE;
	int my_idx_within_clique = id % BASE_CLIQUE_SIZE;
	next_my_cluster_idx = next_base_clique_to_cluster_map[my_base_clique_idx];
	int my_base_clique_idx_within_cluster = -1;

	// What is the idx of my clique within the cluster.
	for(int i = 0; i < clusters[next_my_cluster_idx].size(); i++){
		if (clusters[next_my_cluster_idx][i] == my_base_clique_idx){
			my_base_clique_idx_within_cluster = i;
			break;
		}
	}

	int num_clusters = clusters.size();
	next_cluster_size = NUM_BASE_CLIQUES / num_clusters;
	next_cluster_wise_nbrs.resize(num_clusters);
	next_nbr_to_idx.resize(NUM_NODES);
	std::fill(next_nbr_to_idx.begin(), next_nbr_to_idx.end(), -1);
	int nbrs_per_inter = SINGLE_LINK_INTER ? 1 : next_cluster_size;

	for (int cluster_idx = 0; cluster_idx < clusters.size(); cluster_idx++){
		// Handle intra-cluster nodes separately.
		if (cluster_idx == next_my_cluster_idx)
			continue;

		// For inter-cluster slots, connect base cliques in each cluster.
		// For each such pair, each node connects to its
		// corresponding nbr across the two base cliques.
		// So each node has one nbr for each clique in the cluster.
		next_cluster_wise_nbrs[cluster_idx].resize(nbrs_per_inter);
		for (int i = 0; i < clusters[cluster_idx].size(); i++) {
			int clique_idx = clusters[cluster_idx][(my_base_clique_idx_within_cluster + i) 
								% clusters[cluster_idx].size()];
			int nbr = (clique_idx * BASE_CLIQUE_SIZE) + my_idx_within_clique;
			next_cluster_wise_nbrs[cluster_idx][i] = nbr;
			next_nbr_to_idx[nbr] = next_num_nbrs++;
			if (SINGLE_LINK_INTER) break;
		}
	}

	// Intra-cluster nbrs. For each base clique within my cluster,
	// connect to each node within the clique.
	int my_cluster_size = (next_cluster_size * BASE_CLIQUE_SIZE) - 1;
	next_cluster_wise_nbrs[next_my_cluster_idx].resize(my_cluster_size);
	int nbr_idx = 0;
	for (int i = 0; i < clusters[next_my_cluster_idx].size(); i++) {
		int clique_idx = clusters[next_my_cluster_idx][(my_base_clique_idx_within_cluster + i) 
							% clusters[next_my_cluster_idx].size()];
		for (int j = 0; j < BASE_CLIQUE_SIZE; j++){
			int nbr = (clique_idx * BASE_CLIQUE_SIZE) 
						+ ((my_idx_within_clique + j) % BASE_CLIQUE_SIZE);
			if (nbr == id)
				continue;
			next_cluster_wise_nbrs[next_my_cluster_idx][nbr_idx++] = nbr;
			next_nbr_to_idx[nbr] = next_num_nbrs++;
		}
	}
}

// This function will trigger drain operations by forwarding ONLY packets
// in the DIRECT_TO_DEST_BUCKET. To avoid sending any other packets, we:
// (1) stop scheduling local flows and unschedule those already in local_flow_queues
//     and local_flow_buckets.
// (2) create a new queue for remote packets in buckets with src!=this_node. These
//     will later be rerouted over the new topology, and prioritized over other packets.
uint64_t Node::calc_drain_ticks(){

	// Unschedule ALL flows that aren't being sent on their final destination!
	unschedule_flows_before_update();

	// This will stop scheduling and sending local flows.
	IN_DRAIN_MODE = true;
	
	// For all soon to disappear neighbors, the final dest bucket
	// should have the highest priority (if this has any packets).
	// And since we're assuming curr topology is oblivious, where
	// each neighbor has the same number of time slots, the
	// number of epochs to drain will be the maximum number of 
	// packets in any disappearing nbr.
	// TODO: how would we calculate drain time in other cases??
	int max_drain_epochs = 0;
	for (int i=0; i < NUM_NODES; i++){
		int nbr_idx = nbr_to_idx[i];
		if (nbr_idx != -1 && next_nbr_to_idx[i]== -1){
			if (!buckets[nbr_idx].contains(DIRECT_TO_DEST_BUCKET))
				continue;
			int packets_to_drain = buckets[nbr_idx][DIRECT_TO_DEST_BUCKET]->queue.size();
			if (max_drain_epochs < packets_to_drain) max_drain_epochs = packets_to_drain;
			
			if (VERBOSE_LEVEL >= 3){
				fprintf(stderr, "Draining queue %d->%d: local pkts=%d; remote pkts=%d; drain epochs=%d\n",
							id, i, curr_local_frames_per_link[nbr_idx], 
							curr_enqueued_frames_per_link[nbr_idx], packets_to_drain);
			}
		}
	}

	init_upcoming_queues();

	// Return number of time slots to wait.
	return max_drain_epochs * (NUM_NODES-1);
}

void Node::set_adjacent_nodes(const vector<Node*> &nodes){
	for (int i=0; i < NUM_NODES; i++){
		if (nbr_to_idx[i] != -1){
			int nbr_idx = nbr_to_idx[i];
			neighbors[nbr_idx] = nodes[i];
		}	
	}
}

void Node::fail_node() {
   	is_failed = true;
   	for (int i=0; i < _num_nbrs; i++) {
        neighbors[i]->fail_link(id);
   	}
}

void Node::fail_link(int nbr_id){
	assert(nbr_to_idx[nbr_id] != -1);
	int nbr_idx = nbr_to_idx[nbr_id];
	is_failed_link[nbr_idx] = true;
}


// TODO: Update when schedule is updated.
void Node::set_token_counts(const std::vector<vector<int>> &token_matrix){
	int num_clusters = cluster_wise_nbrs.size();
	max_tokens_by_cluster = new int[num_clusters];

	for (int j = 0; j < cluster_wise_nbrs.size(); j++){
		max_tokens_by_cluster[j] = token_matrix[my_cluster_idx][j];
	}
}

// TODO: Update when schedule is updated.
void Node::set_ndp_budgets(const std::vector<vector<int>> &budget_matrix){
	int num_clusters = budget_matrix.size();
	ndp_starting_budget = new int[num_clusters];

	for (int j = 0; j < num_clusters; j++){
		ndp_starting_budget[j] = budget_matrix[my_cluster_idx][j];
	}
}

void Node::update_clusters(int curr_tick, const vector<Node*> &nodes){
	// Set new adjacent nodes.
	_num_nbrs = next_num_nbrs;
	nbr_to_idx = next_nbr_to_idx;
	if (id == 0){
		fprintf(stderr, "New neighbors of node 0:\n");
		for (int i=0; i<NUM_NODES; i++){
			if(nbr_to_idx[i] !=- 1) fprintf(stderr, "%d, ", i);
		}
		fprintf(stderr, "\n");
	}
	delete[] neighbors;
	neighbors = new Node*[_num_nbrs];
	set_adjacent_nodes(nodes);

	delete[] old_buckets;
	old_buckets = NULL;
	
	int num_clusters = next_cluster_wise_nbrs.size();
    cluster_size = next_cluster_size;
	cluster_wise_nbrs.resize(num_clusters);
	for (int i = 0; i < num_clusters; i++){
		cluster_wise_nbrs[i].resize(next_cluster_wise_nbrs[i].size());
		for (int j = 0; j < next_cluster_wise_nbrs[i].size(); j++){
			cluster_wise_nbrs[i][j] = next_cluster_wise_nbrs[i][j];
		}
	}
    my_cluster_idx = next_my_cluster_idx;
	for (int i = 0; i < NUM_BASE_CLIQUES; i++){
		base_clique_to_cluster_map[i] = next_base_clique_to_cluster_map[i];
	}
	delete[] next_base_clique_to_cluster_map;
	next_base_clique_to_cluster_map = NULL;

	delete[] cluster_wise_nbr_send_idx;
	cluster_wise_nbr_send_idx = new int[num_clusters];
	for (int cluster_idx = 0; cluster_idx < num_clusters; cluster_idx++){
		cluster_wise_nbr_send_idx[cluster_idx] = 0;
	}

	if (id == 0){
		fprintf(stderr, "Node 0 updated cluster-wise nbrs:\n");
		for (int i=0; i < cluster_wise_nbrs.size(); i++){
			fprintf(stderr, "Cluster %d: ", i);
			for (int j=0; j<cluster_wise_nbrs[i].size(); j++){
				fprintf(stderr, "%d ", cluster_wise_nbrs[i][j]);
			}
			fprintf(stderr, "\n");
		}
	}

	IN_DRAIN_MODE = false;
	last_cluster_update_time = curr_tick;
}

// Migrate to new upcoming send schedule.
void Node::update_schedule(int curr_tick){
	if (id == 0){
		fprintf(stderr, "Updating send schedule at node %d\n", id);
	}
	// delete[] cluster_wise_send_schedule;
    cluster_wise_send_schedule = next_cluster_wise_send_schedule;

	// Reset iterators for schedule.
	int num_clusters = cluster_wise_nbrs.size();
    for (int cluster_idx = 0; cluster_idx < num_clusters; cluster_idx++){
		cluster_wise_nbr_send_idx[cluster_idx] = 0;
	}

	if (id == 0){
		fprintf(stderr, "cluster_wise_send_schedule = ");
		for (int slot_idx = 0; slot_idx < CLUSTER_SCHEDULE_LEN; slot_idx++){
			fprintf(stderr,"%d ", cluster_wise_send_schedule[slot_idx]);
		}
		fprintf(stderr, "\n");
	}
}

// TODO: Update when schedule is updated.
void Node::update_token_counts(const std::vector<vector<int>> &token_matrix){
	int num_clusters = cluster_wise_nbrs.size();
	if (!prev_max_tokens_by_cluster) 
		prev_max_tokens_by_cluster = new int[num_clusters];

	for (int j = 0; j < cluster_wise_nbrs.size(); j++){
		prev_max_tokens_by_cluster[j] = max_tokens_by_cluster[j];
		max_tokens_by_cluster[j] = token_matrix[my_cluster_idx][j];
	}
}

// TODO: Update when schedule is updated.
void Node::update_ndp_budgets(const std::vector<vector<int>> &budget_matrix){
	int num_clusters = budget_matrix.size();
	if (!prev_ndp_starting_budget)
		prev_ndp_starting_budget = new int[num_clusters];

	for (int j = 0; j < num_clusters; j++){
		prev_ndp_starting_budget[j] = ndp_starting_budget[j];
		ndp_starting_budget[j] = budget_matrix[my_cluster_idx][j];
	}
}

void Node::init_queues(bool from_cluster_update){
	int num_nbrs = from_cluster_update ? next_num_nbrs : _num_nbrs;
	if (!from_cluster_update) neighbors = new Node*[num_nbrs];
	local_flow_buckets = new std::unordered_map<int,LocalBucket*>[num_nbrs]();
	local_flow_allocated = new std::unordered_map<int,bool>[num_nbrs]();
	local_flow_queues = new PriorityQueue*[num_nbrs];
	send_queues = new PriorityQueue*[num_nbrs];
	rdc_send_queue = new std::deque<RDControl*>[num_nbrs];
	token_queues = new std::queue<int>*[num_nbrs];
	tokens_to_send = new std::unordered_map<int,int>[num_nbrs]();
	buckets = new std::unordered_map<int,Bucket*>[num_nbrs];
	curr_enqueued_frames_per_link = new int[num_nbrs];
	curr_local_frames_per_link = new int[num_nbrs];
	if (!from_cluster_update) max_enqueued_frames_per_link = new int[num_nbrs];

	// For all neighbors, init data structures.
	for (int i=0; i < num_nbrs; i++){
		send_queues[i] = new PriorityQueue();
		token_queues[i] = new std::queue<int>();
		local_flow_queues[i] = new PriorityQueue();
		curr_enqueued_frames_per_link[i] = 0;
		curr_local_frames_per_link[i] = 0;
		if (!from_cluster_update) max_enqueued_frames_per_link[i] = 0;
	}
}

void Node::init_upcoming_queues(){
	// When about to update the set of clusters, state at each node
	// is updated gradually. Most state is updated upon receiving the
	// initial notification (during drain mode), but some is duplicated 
	// and copied over once drain mode is over and the update is in effect.
	// - Local flow state (local_flow_queues, local_flow_buckets, etc.) 
	//	 is not used during drain mode. So these can be re-allocated
	//   in place once drain mode is triggered.
	// - For remote buckets, in drain mode, the Tx side will use the 
	// 	 existing buckets to drain packets to their destination. But the
	//   Rx side will enqueue to the new buckets and send_queues.
	// - What about control messages? In drain mode, we could be
	// 	sending tokens back to be replenished. But there isn't much point
	// 	of doing so because the token matrix and counts will be reset
	// 	anyway after clusters are updated. What about NDP messages?
	// 	State for these too should probably be reset but TODO for now.
	// 	So don't send any tokens / CC messages in drain mode and
	// 	re-allocate CC state in place once drain mode is over.
	// - Counters for queue lengths (curr_enqueued_frames) are used to 
	//	 decide next hops for packets received. In drain mode, received 
	//   packets should be processed according to new clusters. So we 
	//   re-allocate these in place. TODO: IDK about max_enqueued_frames_per_link
	
	for (int i=0; i < _num_nbrs; i++){
		delete local_flow_queues[i];
		if (USE_HBH) delete token_queues[i];
	}
	old_buckets = buckets;
	delete[] send_queues;
	delete[] local_flow_queues;
	delete[] local_flow_buckets;
	delete[] local_flow_allocated;
	delete[] curr_enqueued_frames_per_link;
	delete[] curr_local_frames_per_link;
	if (USE_NDP) delete[] rdc_send_queue;

	init_queues(/*from_cluster_update=*/true);

	// Rx side will use this in drain mode.
	// TODO: Needs to be set according to bw matrix.
	delete[] max_tokens_by_cluster;
	int next_num_clusters = next_cluster_wise_nbrs.size();
	max_tokens_by_cluster = new int[next_num_clusters];
	for (int i = 0; i < next_num_clusters; i++){
		max_tokens_by_cluster[i] = MAX_TOKENS_PER_BUCKET;
	}
}

int Node::get_bucket_id_for_dest(int dst_ip, int nbr_ip){
	if (nbr_ip == dst_ip)
		return DIRECT_TO_DEST_BUCKET;

	int bucket_id;
	int dst_cluster_idx = base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
	int nbr_cluster_idx = base_clique_to_cluster_map[nbr_ip / BASE_CLIQUE_SIZE];
	int self_cluster_idx = my_cluster_idx;
	if (IN_DRAIN_MODE){
		dst_cluster_idx = next_base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
		self_cluster_idx = next_my_cluster_idx;
		nbr_cluster_idx = next_base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
	}
	if (dst_cluster_idx == self_cluster_idx || dst_cluster_idx == nbr_cluster_idx){
		// For the spray hop for intra-cluster traffic, or for direct inter-cluster
		// hops, bucket id is final destination.
		bucket_id = dst_ip;
	} else {
		// For spray hop for inter-cluster traffic, identify destination by its cluster.
		bucket_id = NUM_NODES + dst_cluster_idx;
	}
   	return DIRECT_TO_DEST_BUCKET + 1 + bucket_id;
}

bool Node::is_local_bucket(int bucket_id, int nbr_ip){
	if (bucket_id == DIRECT_TO_DEST_BUCKET) return false;
	int dst_ip = bucket_id - 1 - DIRECT_TO_DEST_BUCKET;
	// Return false for direct inter-cluster hop.
	if (dst_ip < NUM_NODES){
		int dst_cluster_idx = base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
		int self_cluster_idx =  my_cluster_idx;
		int nbr_cluster_idx = base_clique_to_cluster_map[nbr_ip / BASE_CLIQUE_SIZE];
		if (IN_DRAIN_MODE){
			dst_cluster_idx = next_base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
			self_cluster_idx = next_my_cluster_idx;
			nbr_cluster_idx = next_base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
		}
		if (dst_cluster_idx != self_cluster_idx) {
			return (dst_cluster_idx != nbr_cluster_idx);
		}
	}
	return true;
}

void Node::schedule_local_flows(int cur_tick, int curr_nbr_id){
	if (is_failed) return;
	
	// start the next local flow originating at this node, if no such flows are active.
    if (!local_send_flows.empty() && local_send_flows[0].start_tick <= cur_tick) {
		// TODO: add FSR things!?
		int dst_cluster_idx = base_clique_to_cluster_map[local_send_flows[0].dst_ip / BASE_CLIQUE_SIZE];
		local_send_flows[0].budget = USE_NDP ? ndp_starting_budget[dst_cluster_idx] : 1;
		currently_sending_flows[local_send_flows[0].flow_id] = local_send_flows[0];
        local_send_flows.pop_front();
    }

	// We're in drain mode to update the set of clusters!
	// Stop injecting any new traffic into the network.
	if (IN_DRAIN_MODE) return;

	int curr_nbr_idx = nbr_to_idx[curr_nbr_id];

	if (is_failed_link[curr_nbr_idx]) return;

	bool curr_nbr_idle = send_queues[curr_nbr_idx]->empty() && 
						 local_flow_queues[curr_nbr_idx]->empty();
	int curr_nbr_cluster_idx = base_clique_to_cluster_map[curr_nbr_id / BASE_CLIQUE_SIZE];
	// bool all_intra_queues_full = false;
	// int num_inter_queues_full = 0;
	// vector<bool> is_inter_queue_full(cluster_wise_nbrs.size(), false);
	// int num_flows_processed = 0;

	// TODO: Shuffle local flows before scheduling?
    for (const auto &entry : currently_sending_flows) {
		int flow_id = entry.first;
		const Flow &flow = currently_sending_flows[flow_id];
        int dst_ip = flow.dst_ip;
		int dst_cluster_idx = base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];

		// All packets for this flow have already been scheduled.
		// Or there isn't enough budget to schedule this flow.
		if (flow.frames_to_schedule == 0 || flow.budget < 1) {
			continue;
		}

		if (local_flow_allocated[curr_nbr_idx].contains(flow_id)
				&& local_flow_allocated[curr_nbr_idx][flow_id])
			continue;

		int total_queue_len = curr_enqueued_frames_per_link[curr_nbr_idx] 
										+ curr_local_frames_per_link[curr_nbr_idx];
		if ((USE_HBH && total_queue_len >= LOCAL_FLOWS_MAX_QUEUE_LEN) ||
			 (USE_NDP && total_queue_len >= NDP_MAX_QUEUE_LENGTH))
			break;

		if (curr_nbr_cluster_idx != my_cluster_idx &&
			  curr_nbr_cluster_idx != dst_cluster_idx)
			continue;

		if (curr_nbr_cluster_idx == my_cluster_idx && 
			neighbors[curr_nbr_idx]->is_inter_cluster_link_failed(dst_cluster_idx))
			continue;

		assert(flow_id == flow.flow_id);
		await_token(cur_tick, curr_nbr_id, NULL, flow_id);

		// int send_via_nbr = -1;

		// // Check if I can send via curr nbr with no queues.
		// if (!is_failed_link[curr_nbr_idx] && curr_nbr_idle && ((curr_nbr_cluster_idx == dst_cluster_idx) ||
		// 		(curr_nbr_cluster_idx == my_cluster_idx && !neighbors[curr_nbr_idx]->is_inter_cluster_link_failed(dst_cluster_idx)))){

		// 	bool has_tokens;
		// 	int bucket_id = get_bucket_id_for_dest(dst_ip, curr_nbr_id);
		// 	if (is_local_bucket(bucket_id, curr_nbr_id)){
		// 		has_tokens = (!local_flow_buckets[curr_nbr_idx].contains(bucket_id) 
		// 						|| (local_flow_buckets[curr_nbr_idx][bucket_id]->rem_tokens > 0));
		// 	} else {
		// 		has_tokens = (!buckets[curr_nbr_idx].contains(bucket_id) 
		// 						|| (buckets[curr_nbr_idx][bucket_id]->rem_tokens > 0));
		// 	}
		// 	if (has_tokens) {
		// 		send_via_nbr = curr_nbr_id;
		// 		curr_nbr_idle = false;
		// 	}
		// } 
		
		// bool release_local_pkt = (!local_flow_num_pkts_scheduled.contains(flow_id)
		// 	 						 || local_flow_num_pkts_scheduled[flow_id] < 10);

		// if ((send_via_nbr == -1) && release_local_pkt){
		// 	int min_queue_len = INT_MAX;
			
		// 	// First, try to spray within cluster
		// 	if (!all_intra_queues_full){
		// 		int nbr_idx_in_cluster = cluster_wise_nbr_send_idx[my_cluster_idx];
		// 		for (int i = 0; i < cluster_wise_nbrs[my_cluster_idx].size(); i++){
		// 			int nbr = cluster_wise_nbrs[my_cluster_idx][nbr_idx_in_cluster];
		// 			int nbr_idx = nbr_to_idx[nbr];
					
		// 			if (is_failed_link[nbr_idx] || (dst_cluster_idx != my_cluster_idx &&
		// 				neighbors[nbr_idx]->is_inter_cluster_link_failed(dst_cluster_idx)))
		// 				continue;

		// 			int total_queue_len = curr_enqueued_frames_per_link[nbr_idx] 
		// 								+ curr_local_frames_per_link[nbr_idx];
		// 			if (total_queue_len < min_queue_len){
		// 				min_queue_len = total_queue_len;
		// 				send_via_nbr = nbr;
		// 			}
		// 			if (min_queue_len == 0) break;
		// 			nbr_idx_in_cluster = (nbr_idx_in_cluster+1) 
		// 					% cluster_wise_nbrs[my_cluster_idx].size();
		// 		}

		// 		if (USE_HBH && min_queue_len > LOCAL_FLOWS_MAX_QUEUE_LEN){
		// 			all_intra_queues_full = true;
		// 		}
		// 	}

		// 	// Then try to schedule packet directly to nbrs in dest cluster.
		// 	// Append nbrs from dst_cluster_idx in order of next upcoming.
		// 	// (If it's inter-cluster).
		// 	if (my_cluster_idx != dst_cluster_idx && !is_inter_queue_full[dst_cluster_idx] ){
		// 		int min_inter_queue_len = INT_MAX;
		// 		int nbr_idx_in_cluster = cluster_wise_nbr_send_idx[dst_cluster_idx];
		// 		for (int i = 0; i < cluster_wise_nbrs[dst_cluster_idx].size(); i++){
		// 			int nbr = cluster_wise_nbrs[dst_cluster_idx][nbr_idx_in_cluster];
		// 			int nbr_idx = nbr_to_idx[nbr];

		// 			if (is_failed_link[nbr_idx]) continue;

		// 			int total_queue_len = curr_enqueued_frames_per_link[nbr_idx] 
		// 									+ curr_local_frames_per_link[nbr_idx];
		// 			if (total_queue_len < min_queue_len){
		// 				min_queue_len = total_queue_len;
		// 				send_via_nbr = nbr;
		// 			}
		// 			if (total_queue_len < min_inter_queue_len){
		// 				min_inter_queue_len = total_queue_len;
		// 			}

		// 			// If empty queue found, no need to look further.
		// 			if (min_queue_len == 0) break;
		// 			nbr_idx_in_cluster = (nbr_idx_in_cluster + 1)
		// 					% cluster_wise_nbrs[dst_cluster_idx].size();
		// 		}
		// 		if (USE_HBH && min_inter_queue_len >= LOCAL_FLOWS_MAX_QUEUE_LEN){
		// 			if (!is_inter_queue_full[dst_cluster_idx]) num_inter_queues_full++;
		// 			is_inter_queue_full[dst_cluster_idx] = true;
		// 		}
		// 	}

		// 	// All eligible neighbors have full queues, pause local flow injection.
		// 	if ((USE_HBH && min_queue_len >= LOCAL_FLOWS_MAX_QUEUE_LEN) ||
		// 			(USE_NDP && min_queue_len >= NDP_MAX_QUEUE_LENGTH)) {
		// 		send_via_nbr = -1;
		// 	}
		// }

		// if (send_via_nbr == -1) { 
		// 	num_flows_processed++;
		// 	continue;
		// }

		// await_token(cur_tick, send_via_nbr, NULL, flow_id);

		if (!local_flow_num_pkts_scheduled.contains(flow_id)){
			local_flow_num_pkts_scheduled[flow_id] = 0;
		}
		local_flow_num_pkts_scheduled[flow_id]++;
		local_flow_allocated[curr_nbr_idx][flow_id] = true;
		if (USE_NDP) currently_sending_flows[flow_id].budget--;
		currently_sending_flows[flow_id].frames_to_schedule--;

		// if (all_intra_queues_full && num_inter_queues_full == cluster_wise_nbrs.size() - 1){
		// 	break;
		// }

		// if (!curr_nbr_idle && num_flows_processed >= 10){
		// 	break;
		// }
	}
}

void Node::unschedule_flows_before_update(){
	for (int i=0; i < NUM_NODES; i++){
		int nbr_idx = nbr_to_idx[i];
		// For all soon to disappear neighbors.
		if (nbr_idx != -1 && next_nbr_to_idx[i]== -1){

			// Unschedule all my local flows.
			for (auto &entry: local_flow_buckets[nbr_idx]){
				int bucket_id = entry.first;
				LocalBucket *bucket = entry.second;
				for (std::pair<int,int> pkt : bucket->queue){
					int flow_id = pkt.second;
					assert(currently_sending_flows.contains(flow_id));
					assert(local_flow_num_pkts_scheduled.contains(flow_id));
					if (USE_NDP) currently_sending_flows[flow_id].budget++;
					currently_sending_flows[flow_id].frames_to_schedule++;
					local_flow_num_pkts_scheduled[flow_id]--;
				}
			}

			// Currently since we're only simulating oblivious round-robin -> clusters, 
			// the only direct buckets (in buckets data structure) should be direct to 
			// destination. (TODO) For a general case, for each flow, we would check
			// if the source is me. If so, just increment frames_to_schedule etc.
			// Otherwise, add to a new pending_remote_flows queue?
			for (auto &entry: buckets[nbr_idx]){
				int bucket_id = entry.first;
				if (bucket_id == DIRECT_TO_DEST_BUCKET)
					continue;
				assert (false);
				Bucket *bucket = entry.second;
				for (Packet *pkt : bucket->queue){
					if (pkt->src_ip == id){
						int flow_id = pkt->flow_id;
						assert(currently_sending_flows.contains(flow_id));
						assert(local_flow_num_pkts_scheduled.contains(flow_id));
						if (USE_NDP) currently_sending_flows[flow_id].budget++;
						currently_sending_flows[flow_id].frames_to_schedule++;
						local_flow_num_pkts_scheduled[flow_id]--;
					} else {
						assert(false);
					}
				}
				bucket->queue.clear();
			}
		}
	}
}

void Node::decide_packet_to_send(int cur_tick) {
    auto curr_nbr_id = get_send_neighbour(cur_tick);
	if (curr_nbr_id == -1){
		next_pkt_to_send_nbr = curr_nbr_id;
		return;
	}
	int curr_nbr_idx = nbr_to_idx[curr_nbr_id];

	schedule_local_flows(cur_tick, curr_nbr_id);

	if (IN_DRAIN_MODE){
		next_pkt_to_send = drain_packets(curr_nbr_id);
		next_pkt_to_send_nbr = curr_nbr_id;
		return;
	}
	if (is_failed || is_failed_link[curr_nbr_idx]) {
		if (VERBOSE_LEVEL >= 2) 
			fprintf(stderr, "[Node %d] Failed link to nbr %d. Send nothing\n", 
				 id, curr_nbr_id);
		num_wasted_send_slots++;
		next_pkt_to_send = NULL;
		next_pkt_to_send_nbr = curr_nbr_id;
		return;
	}

	// Priority order of packets to send:
	// remote packets > retransmit packets > new local packets.
	string send_type = "none";
	if (!ndp_retransmit_queue.empty()){
		Packet *pkt = ndp_retransmit_queue.front();

		int dst_cluster_idx = base_clique_to_cluster_map[pkt->dst_ip / BASE_CLIQUE_SIZE];
		int nbr_cluster_idx = base_clique_to_cluster_map[curr_nbr_id / BASE_CLIQUE_SIZE];

		if (nbr_cluster_idx == my_cluster_idx || nbr_cluster_idx == dst_cluster_idx){
			// If packet can be retransmitted via curr nbr, and no remote packets,
			// then retransmit.
			send_type = (send_queues[curr_nbr_idx]->empty()) ?
						"retransmit" : "remote";
		}
	} if (send_type == "none") {
		int local_flow_priority = INT_MIN;
		if (!local_flow_queues[curr_nbr_idx]->empty()){
			send_type = "local";
			local_flow_priority = local_flow_queues[curr_nbr_idx]->top().first;
		}
		if (!send_queues[curr_nbr_idx]->empty() &&
			 (send_queues[curr_nbr_idx]->top().first >= local_flow_priority)){
			send_type = "remote";
		}
	}

	Packet *packet_to_send = NULL;
	if (send_type == "retransmit") {
		assert(!USE_HBH && USE_NDP);
		// If there are any packets waiting to be retransmitted, 
		// and no remote packets can be sent, send retransmits.
      	packet_to_send = ndp_retransmit_queue.front();
      	ndp_retransmit_queue.pop_front();
		packet_to_send->bucket_id = get_bucket_id_for_dest(packet_to_send->dst_ip, curr_nbr_id);

		if (VERBOSE_LEVEL >= 2) 
			fprintf(stderr, "[Node %d] Retransmitting packet for dest %d to %d (flow_id=%d, seq_num=%d, bucket=%d). Time = %d\n", 
				 id, packet_to_send->dst_ip, curr_nbr_id, packet_to_send->flow_id,
				 packet_to_send->sequence_num, packet_to_send->bucket_id, cur_tick);

   	} else if (send_type == "local"){
		// There is a local packet that is eligible to be sent, and was scheduled
		// before any remote packets in the send queue.
		// Pop the local flow that needs to be sent.
		int bucket_id = local_flow_queues[curr_nbr_idx]->top().second;
		assert(local_flow_buckets[curr_nbr_idx].contains(bucket_id));
		LocalBucket *bucket = local_flow_buckets[curr_nbr_idx][bucket_id];
		assert(!bucket->queue.empty());
		int flow_id = (bucket->queue.front()).second;
		bucket->queue.pop_front();
		local_flow_queues[curr_nbr_idx]->pop();
		const auto &flow = currently_sending_flows[flow_id];

		if (VERBOSE_LEVEL >= 2) 
			fprintf(stderr, "[Node %d] Sending local packet for dest %d to %d (flow_id=%d, bucket=%d). Time = %d\n", 
				 id, flow.dst_ip, curr_nbr_id, flow_id, bucket_id, cur_tick);

		assert(flow.flow_id == flow_id);

		// Spend a token if using HBH
		if (USE_HBH && bucket_id != DIRECT_TO_DEST_BUCKET) {
			if (bucket->rem_tokens != -1){
				assert(bucket->rem_tokens > 0);
				bucket->rem_tokens--;
			}
		}

		// Re-enqueue the bucket if there are still tokens and queued frames remaining
		if ((bucket->rem_tokens > 0  || bucket->rem_tokens == -1)
				&& !bucket->queue.empty()) {
			enqueue_flow_for_sending(bucket_id, curr_nbr_id);
		}
		
		packet_to_send = new Packet();
		packet_to_send->src_ip = flow.src_ip;
		packet_to_send->dst_ip = flow.dst_ip;
		packet_to_send->generated_tick = cur_tick;
		packet_to_send->flow_id = flow_id;
		packet_to_send->bucket_id = bucket_id;
		curr_local_frames_per_link[curr_nbr_idx]--;
		curr_local_frames--;

	} else if (send_type == "remote") {
		// Check for any remote packets enqueued for this neighbour.
		int bucket_id = send_queues[curr_nbr_idx]->top().second;
		Bucket *bucket = buckets[curr_nbr_idx][bucket_id];
		assert(!bucket->queue.empty());
		packet_to_send = bucket->queue.front();

		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr,"[Node %d] Sent pkt to nbr %d for dst_ip=%d, flow_id=%d, time=%d. [REMOTE]\n",
				id, curr_nbr_id, packet_to_send->dst_ip, packet_to_send->flow_id, cur_tick);
		}
		
		// Return token to original sender of packet for remote packets.
		if (USE_HBH && packet_to_send->src_ip != id
		      && packet_to_send->bucket_id != DIRECT_TO_DEST_BUCKET) {
			int prev_hop_idx = nbr_to_idx[packet_to_send->src_mac];
			assert (prev_hop_idx != -1);
			int token_bucket_id = packet_to_send->bucket_id;
			if (VERBOSE_LEVEL >= 3) 
				fprintf(stderr, "[Node %d] Enqueue token=%d to prev_hop %d (idx=%d) src=%d.\n", 
					id, token_bucket_id, packet_to_send->src_mac, prev_hop_idx,
						packet_to_send->src_ip);
			if (!tokens_to_send[prev_hop_idx].contains(token_bucket_id)){
				token_queues[prev_hop_idx]->push(token_bucket_id);
				tokens_to_send[prev_hop_idx][token_bucket_id] = 1;
			} else {
				tokens_to_send[prev_hop_idx][token_bucket_id]++;
			}
		}
		// Now that we've queued tokens for prev hop bucket, update this hop's bucket ID.
		packet_to_send->bucket_id = bucket_id;

		bucket->queue.pop_front();
		send_queues[curr_nbr_idx]->pop();

		if (VERBOSE_LEVEL >= 2) 
			fprintf(stderr, "[Node %d] Sending packet for dest %d to %d (flow_id=%d, bucket=%d). Time = %d\n", 
				 id, packet_to_send->dst_ip, curr_nbr_id, packet_to_send->flow_id, bucket_id, cur_tick);

		// Spend a token if using HBH
		if (USE_HBH && bucket_id != DIRECT_TO_DEST_BUCKET) {
			if (bucket->rem_tokens != -1){
				assert(bucket->rem_tokens > 0);
				bucket->rem_tokens--;
			}
		}

		// Re-enqueue the bucket if there are still tokens and queued frames remaining
		if ((bucket->rem_tokens > 0 || bucket->rem_tokens == -1)
				&& !bucket->queue.empty()) {
			enqueue_bucket_for_sending(bucket_id, curr_nbr_id);
		}

		// If we aren't using hop-by-hop congestion control, save memory by erasing buckets with empty queues.
		if (!USE_HBH && bucket->queue.empty()) {
			delete bucket;
			buckets[curr_nbr_idx].erase(bucket_id);
		}
		curr_enqueued_frames--;
		curr_enqueued_frames_per_link[curr_nbr_idx]--;
	} 

	// Erase finished local flow if needed.
	if (packet_to_send && send_type != "retransmit" &&
		currently_sending_flows.contains(packet_to_send->flow_id)){
		int flow_id = packet_to_send->flow_id;
		auto &flow = currently_sending_flows[flow_id];
		packet_to_send->sequence_num = flow.num_frames - flow.remaining_frames;
		flow.remaining_frames--;

		// All packets have been sent. Get rid of the flow from data structures.
        if (flow.remaining_frames == 0) {
			for (int x = 0; x < _num_nbrs; x++) {
				if(local_flow_allocated[x].contains(flow_id)) {
					local_flow_allocated[x].erase(flow_id);
				}
				if (local_flow_num_pkts_scheduled.contains(flow_id)){
					local_flow_num_pkts_scheduled.erase(flow_id);
				}
			}
            currently_sending_flows.erase(flow_id);
		} else if (flow.frames_to_schedule > 0){
			// Flow can be scheduled again via current nbr.
			// TODO: local_flow_allocated can just be a set
			local_flow_num_pkts_scheduled[flow_id]--;
			local_flow_allocated[curr_nbr_idx][flow_id] = false;
		}
	}

	next_pkt_to_send = packet_to_send;
	next_pkt_to_send_nbr = curr_nbr_id;
}

Packet* Node::drain_packets(int nbr_id){
	int nbr_idx = nbr_to_idx[nbr_id];
	if (!old_buckets[nbr_idx].contains(DIRECT_TO_DEST_BUCKET) ||
			old_buckets[nbr_idx][DIRECT_TO_DEST_BUCKET]->queue.empty()){
		return NULL;
	}
	Packet *packet_to_send = old_buckets[nbr_idx][DIRECT_TO_DEST_BUCKET]->queue.front();
	assert(packet_to_send);
	packet_to_send->bucket_id = DIRECT_TO_DEST_BUCKET;
	old_buckets[nbr_idx][DIRECT_TO_DEST_BUCKET]->queue.pop_front();

	if (VERBOSE_LEVEL >= 1){ 
		fprintf(stderr, "[Node %d] Draining packet for dest %d to %d (flow_id=%d, bucket=%d)\n", 
				id, packet_to_send->dst_ip, nbr_id, packet_to_send->flow_id, DIRECT_TO_DEST_BUCKET);
	}

	curr_enqueued_frames--;
	return packet_to_send;
}

void Node::send_packet(int cur_tick){
    int curr_nbr_id = next_pkt_to_send_nbr;
	if (curr_nbr_id == -1) return;
	int curr_nbr_idx = nbr_to_idx[curr_nbr_id];

    Packet *packet_to_send = next_pkt_to_send;
    next_pkt_to_send = NULL;

	// Create a dummy packet. This is needed to simulate
	// schedules with -1 slots, so we can check each
	// packet's sent time before dequeuing from recv queue.
	if (!packet_to_send){
		packet_to_send = new Packet();
		packet_to_send->src_ip = NUM_NODES + 1;
		packet_to_send->dst_ip = NUM_NODES + 1;
		packet_to_send->generated_tick = 0;
		packet_to_send->flow_id = 0;
		packet_to_send->bucket_id = NUM_NODES * 2;
	}
	packet_to_send->src_mac = id;
	packet_to_send->dst_mac = curr_nbr_id;
	packet_to_send->sent_tick_mac = cur_tick;

	// if (id == 1019 && packet_to_send->flow_id == 0){
	// 	fprintf(stderr,"[Node %d] Sent pkt to nbr %d for dst_ip=%d, flow_id=%d, time=%d.\n",
	// 		id, curr_nbr_id, packet_to_send->dst_ip, packet_to_send->flow_id, cur_tick);
	// }

    // Send packet to adjacent node.
    neighbors[curr_nbr_idx]->receive_packet_queue.push(packet_to_send);
}

void Node::receive_packet(int cur_tick) {
	next_recvd_pkt = receive_packet_queue.front();
	int packet_recv_time = next_recvd_pkt->sent_tick_mac + PROP_DELAY_TS;
	assert( packet_recv_time >= cur_tick);
	if (packet_recv_time > cur_tick) {
		// Packet is not yet due to be received (simulate propagation delay).
		next_recvd_pkt = NULL;
		next_recvd_pkt_nbr = -1;
		return;
	}
	next_recvd_pkt_nbr = next_recvd_pkt->src_mac;
	if (nbr_to_idx[next_recvd_pkt_nbr] == -1){
		// Packet must've been sent right before a cluster update.
		// Check that there was an update while packet was in flight.
		assert(last_cluster_update_time > (cur_tick - PROP_DELAY_TS));
	}
    receive_packet_queue.pop();
}

void Node::process_received_packet (int cur_tick) {
    Packet *received_packet = next_recvd_pkt;
    next_recvd_pkt = NULL;

	if (!received_packet) { 
		num_wasted_recv_slots++;
		return;
	}
	
    assert(received_packet->dst_mac == id);

	if (received_packet->src_ip == NUM_NODES+1){
		// Dummy packet, nothing to process.
		num_wasted_recv_slots++;
		delete received_packet;
		return;
	}

	assert(!is_failed && !is_failed_link[nbr_to_idx[next_recvd_pkt_nbr]]);

	if (VERBOSE_LEVEL >= 2 || IN_DRAIN_MODE) {
		fprintf(stderr,"[Node %d] Recvd pkt from src_mac=%d, dst_ip=%d, flow_id=%d, time=%d.\n",
			id, received_packet->src_mac, received_packet->dst_ip, received_packet->flow_id, cur_tick);
	}

    // Check if packet is destined to this node
    if (received_packet->dst_ip == id) {
        receive_packet_destined_to_this_node(cur_tick, received_packet);
        return;
    }

	forward_packet(cur_tick, received_packet);
}

// Decide next hop for remote packets, and enqueue.
void Node::forward_packet(int cur_tick, Packet *received_packet){
	int dst_ip = received_packet->dst_ip;
	int dst_cluster_idx = base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
	if (IN_DRAIN_MODE){
		dst_cluster_idx = next_base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
	}
	int next_hop = -1;
	bool is_intra_cluster = IN_DRAIN_MODE ? (dst_cluster_idx == next_my_cluster_idx):
								(dst_cluster_idx == my_cluster_idx);
	if (is_intra_cluster){
		// Already in dest cluster, send directly to destination.
		next_hop = dst_ip;
	} else {
		// Forward to a neighbor in the destination cluster.
		// TODO: Currently choosing shortest queue across neighbors for
		// dest cluster. Randomize order of search?
		int min_total_len = INT_MAX;
		int clique_idx = cluster_wise_nbr_send_idx[dst_cluster_idx];
		if (IN_DRAIN_MODE){
			assert(next_cluster_wise_nbrs[dst_cluster_idx].size() != 0);
			clique_idx = rand() % next_cluster_wise_nbrs[dst_cluster_idx].size();
		}
		const vector<int> &possible_nbrs = IN_DRAIN_MODE ? 
			next_cluster_wise_nbrs[dst_cluster_idx] : cluster_wise_nbrs[dst_cluster_idx];
		for (int i=0; i < possible_nbrs.size(); i++){
			int nbr = possible_nbrs[clique_idx];
			int nbr_idx = IN_DRAIN_MODE ? next_nbr_to_idx[nbr] : nbr_to_idx[nbr];

			if (is_failed_link[nbr_idx]) continue;
			int total_queue_len = curr_enqueued_frames_per_link[nbr_idx] +
								curr_local_frames_per_link[nbr_idx];
			if (next_hop == -1 || (total_queue_len < min_total_len)){
				min_total_len = total_queue_len;
				next_hop = nbr;
			}
			if (min_total_len == 0) break;

			clique_idx++;
			if (clique_idx == possible_nbrs.size())
				clique_idx = 0;
		}
		if (next_hop == -1){
			fprintf(stderr,"[Node %d] No path to forward packet for flow_id=%d, dst_ip=%d - all links to dest cluster %d are failed.\n"
							"Received from %d at time %d\n", 
					id, received_packet->flow_id, received_packet->dst_ip, dst_cluster_idx, received_packet->src_mac, cur_tick);
			delete received_packet;
			assert(false);
		}
	}
	
	await_token(cur_tick, next_hop, received_packet, -1);
}

void Node::await_token(int cur_tick, int nbr, Packet *received_packet, int local_flow_id){
	int nbr_idx = nbr_to_idx[nbr];
	int nbr_cluster_idx = base_clique_to_cluster_map[nbr / BASE_CLIQUE_SIZE];
	if (IN_DRAIN_MODE){
		nbr_idx = next_nbr_to_idx[nbr];
		nbr_cluster_idx = next_base_clique_to_cluster_map[nbr / BASE_CLIQUE_SIZE];
	}

	// TODO: Check NDP paths for drain mode.
	if (USE_NDP && curr_enqueued_frames_per_link[nbr_idx] >= NDP_MAX_QUEUE_LENGTH) {
		// Should never be a local flow, because we're checking for that during scheduling!
		assert(local_flow_id == -1);
		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr,"[Node %d] Dropping packet for flow_id=%d, dst_ip=%d - queue %d is full at length %d.\n", 
					id, received_packet->flow_id,received_packet->dst_ip, nbr, curr_enqueued_frames_per_link[nbr_idx]);
		}
		RDControl *drop_to_send = new RDControl();
		drop_to_send->type = DROP;
		drop_to_send->src_ip = received_packet->src_ip;
		drop_to_send->dst_ip = received_packet->dst_ip;
		drop_to_send->sequence_num = received_packet->sequence_num;
		drop_to_send->flow_id = received_packet->flow_id;
		rdc_send_queue[nbr_idx].push_back(drop_to_send);
		delete received_packet;
		return;
   	}

	int dst_ip;
	if (received_packet){
		assert(local_flow_id == -1);
		dst_ip = received_packet->dst_ip;
	} else {
		assert(currently_sending_flows.contains(local_flow_id));
		assert(currently_sending_flows[local_flow_id].src_ip == id);
		dst_ip = currently_sending_flows[local_flow_id].dst_ip;
	}

	int bucket_id = get_bucket_id_for_dest(dst_ip, nbr);
	int packet_priority = -cur_tick;

	int max_tokens_for_bucket = max_tokens_by_cluster[nbr_cluster_idx];
	if (is_local_bucket(bucket_id, nbr)){
		const auto &flow = currently_sending_flows[local_flow_id];
		assert(!IN_DRAIN_MODE);

		if (VERBOSE_LEVEL >= 2) 
			fprintf(stderr,"[Node %d] Enqueue local flow_id %d for dest %d to nbr %d (local flow bucket %d)\n", 
					id, local_flow_id, flow.dst_ip, nbr, bucket_id);

		// Enqueue flow into relevant bucket.
		if (!local_flow_buckets[nbr_idx].contains(bucket_id)){
			local_flow_buckets[nbr_idx][bucket_id] = new LocalBucket();
			local_flow_buckets[nbr_idx][bucket_id]->rem_tokens = max_tokens_for_bucket;
		}
		LocalBucket *bucket = local_flow_buckets[nbr_idx][bucket_id];
		bucket->queue.push_back({packet_priority, local_flow_id});
		curr_local_frames_per_link[nbr_idx]++;
		curr_local_frames++;
		
		if (bucket->queue.size() == 1) {
			bucket->priority = packet_priority;
			// If the bucket has available tokens and this is the only pending packet,
			// enqueue the bucket. Else it should already be enqueued.
			if (bucket_id == DIRECT_TO_DEST_BUCKET || bucket->rem_tokens == -1
					|| bucket->rem_tokens > 0) {
				// fprintf(stderr, "[Node %d] Enqueuing flow to nbr %d!\n", id, nbr);
				enqueue_flow_for_sending(bucket_id, nbr);
			}
		}
	} else {
		if (VERBOSE_LEVEL >= 2 || IN_DRAIN_MODE) 
			fprintf(stderr,"[Node %d] FWD for dst_ip=%d to %d. Bucket ID=%d\n", 
					id, dst_ip, nbr, bucket_id);

		if (!buckets[nbr_idx].contains(bucket_id)){
			buckets[nbr_idx][bucket_id] = new Bucket();
			buckets[nbr_idx][bucket_id]->rem_tokens = max_tokens_for_bucket;
		}

		Bucket *bucket = buckets[nbr_idx][bucket_id];

		if (!received_packet){
			assert(!IN_DRAIN_MODE);
			const auto &flow = currently_sending_flows[local_flow_id];
			received_packet = new Packet();
			received_packet->src_ip = flow.src_ip;
			received_packet->dst_ip = flow.dst_ip;
			received_packet->flow_id = flow.flow_id;
			received_packet->bucket_id = bucket_id;
		} else if (IN_DRAIN_MODE){
			// For remote packets enqueued in drain mode, erase the bucket 
			// used by the previous hop to avoid sending a token back to
			// (old) neighbor once drain mode ends.
			received_packet->bucket_id = DIRECT_TO_DEST_BUCKET;	
		}

		// Add the packet to the bucket's queue
		received_packet->generated_tick = cur_tick;
		bucket->queue.push_back(received_packet);
		curr_enqueued_frames++;
		curr_enqueued_frames_per_link[nbr_idx]++;

		if (bucket->queue.size() == 1) {
			// If this packet is now the highest priority packet in the bucket, we need to update 
			// the priority of the bucket.
			bucket->priority = packet_priority;

			// If the bucket has available tokens, we need to make sure it is in the send queue.
			// If this is the first packet in this bucket, we need to add the bucket to the send queue.
			// Otherwise, if there are already packets in the bucket, the bucket must already be 
			// in the send queue.
			if (bucket_id == DIRECT_TO_DEST_BUCKET || bucket->rem_tokens == -1 || bucket->rem_tokens > 0) {
				enqueue_bucket_for_sending(bucket_id, nbr);
			}
		}
	}

	int total_queue_len = curr_enqueued_frames_per_link[nbr_idx] 
								+ curr_local_frames_per_link[nbr_idx];
	// if (total_queue_len > max_enqueued_frames_per_link[nbr_idx])
	// 	max_enqueued_frames_per_link[nbr_idx] = total_queue_len;
}

void Node::enqueue_flow_for_sending(int bucket_id, int nbr) {
	int nbr_idx = nbr_to_idx[nbr];
	if (IN_DRAIN_MODE) nbr_idx = next_nbr_to_idx[nbr];
	assert(local_flow_queues[nbr_idx] != NULL);
	// local_flow_queues[nbr_idx]->assert_does_not_contain(bucket_id);
	int priority = (local_flow_buckets[nbr_idx][bucket_id]->queue.front()).first;
	// TODO: assert that these are equal:
	local_flow_buckets[nbr_idx][bucket_id]->priority = priority;
	local_flow_queues[nbr_idx]->push({priority, bucket_id});
}

void Node::enqueue_bucket_for_sending(int bucket_id, int nbr) {
	// TODO: Priority queue operations.
	int nbr_idx = nbr_to_idx[nbr];
	if (IN_DRAIN_MODE) nbr_idx = next_nbr_to_idx[nbr];
	// send_queues[nbr_idx]->assert_does_not_contain(bucket_id);
	int priority = - ((buckets[nbr_idx][bucket_id]->queue.front())->generated_tick);
	buckets[nbr_idx][bucket_id]->priority = priority;
	send_queues[nbr_idx]->push({priority, bucket_id});
}

void Node::receive_packet_destined_to_this_node(int cur_tick, Packet *received_packet) {
    total_frames_recvd++;
	{
        std::lock_guard<std::mutex>lock(recv_tm_mtx);
		recvd_traffic_matrix[received_packet->src_ip][id]++;
	}

    auto flow_id = received_packet->flow_id;
	Flow &flow = local_receive_flows[flow_id];
    flow.remaining_frames--;
    if (VERBOSE_LEVEL >= 2 || IN_DRAIN_MODE) 
        fprintf(stderr,"[Node %d] DELIVERED pkt (dest_ip=%d, flow_id=%d) at time=%d. Remaining frames=%d\n", 
            id, received_packet->dst_ip, received_packet->flow_id, cur_tick, flow.remaining_frames);

    int src = flow.src_ip;
    int is_inter_cluster = (base_clique_to_cluster_map[src / BASE_CLIQUE_SIZE] != my_cluster_idx);

    if (flow.remaining_frames == 0) {
        auto duration = cur_tick - flow.start_tick + 1;
        std::lock_guard<std::mutex>lock(fct_mtx);
        if(fct_csv.is_open()){
            fct_csv << flow_id << ",";
            fct_csv << flow.src_ip << ",";
            fct_csv << flow.dst_ip << ",";
            fct_csv << flow.size_bytes << ",";
            fct_csv << duration << ",";
            fct_csv << flow.start_tick << ",";
            fct_csv << is_inter_cluster;
            fct_csv << std::endl;
        }
		local_receive_flows.erase(flow_id);
    } else if (USE_NDP && ((flow.num_frames - flow.remaining_frames) % NDP_CELLS_PER_PULL == 0)) {
		RDControl* pull_to_send = new RDControl();
		pull_to_send->type = PULL;
		pull_to_send->src_ip = id;
		pull_to_send->dst_ip = flow.src_ip;
		pull_to_send->sequence_num = -1; //unused for PULL messages in this design
		pull_to_send->flow_id = flow_id;
		local_rdc_queue.push_back(pull_to_send);
   	}
    delete received_packet;
}

/* ------------------  CONTROL MESSAGES --------------------- */

void Node::send_ctrl_packet(int cur_tick){
	int curr_nbr_id = next_pkt_to_send_nbr;
	if (curr_nbr_id == -1) return;
	int curr_nbr_idx = nbr_to_idx[curr_nbr_id];

	void *ctrl_packet = NULL;
	if (IN_DRAIN_MODE || is_failed || is_failed_link[curr_nbr_idx]) {
		/* No control packets */ ;
	} else if (USE_HBH && !token_queues[curr_nbr_idx]->empty()){
		HBHControl *hbh_ctrl_packet = new HBHControl();
		// Attach token and other header information.
		int token_idx = 0;
		while (token_idx < MAX_TOKENS_PER_PACKET && !token_queues[curr_nbr_idx]->empty()){
			int bucket = token_queues[curr_nbr_idx]->front();
			int count = tokens_to_send[curr_nbr_idx][bucket];
			assert(count > 0);
			hbh_ctrl_packet->token_bucket_ids[token_idx] = bucket;
			hbh_ctrl_packet->token_bucket_counts[token_idx] = count;
			token_idx++;
			token_queues[curr_nbr_idx]->pop();
			tokens_to_send[curr_nbr_idx].erase(bucket);
			if (VERBOSE_LEVEL >= 2) 
				fprintf(stderr, "[Node %d] Sending token #%d for bucket %d to %d\n", 
							id, token_idx, bucket, curr_nbr_id);

		} 
		hbh_ctrl_packet->num_tokens = token_idx;
		ctrl_packet = hbh_ctrl_packet;
	} else if (USE_NDP){
		ctrl_packet = send_rdc(cur_tick);
		if (ctrl_packet && VERBOSE_LEVEL >=2){
			fprintf(stderr,"[Node %d] sending RDC ctrl msg.\n",id);
		}
	}
    neighbors[curr_nbr_idx]->receive_ctrl_packet_queue.push(ctrl_packet);
}

void Node::receive_ctrl_packet(int cur_tick){
	int curr_nbr_id = next_recvd_pkt_nbr;
	if (curr_nbr_id == -1) return;

	assert(cur_tick >= PROP_DELAY_TS);

    void *ctrl_packet = receive_ctrl_packet_queue.front();
    receive_ctrl_packet_queue.pop();
	if (ctrl_packet == NULL) return;

	// Discard any ctrl messages received while draining.
	if (IN_DRAIN_MODE) return;
	assert(!is_failed && !is_failed_link[nbr_to_idx[curr_nbr_id]]);

	if (USE_HBH){
		HBHControl *hbh_ctrl_packet = (HBHControl*) ctrl_packet;
		parse_tokens(hbh_ctrl_packet, curr_nbr_id, cur_tick);
		delete hbh_ctrl_packet;
	} else if (USE_NDP){
		RDControl *rdc_ctrl = (RDControl*) ctrl_packet;
		receive_rdc(cur_tick, rdc_ctrl);
	}
}

void Node::parse_tokens(HBHControl *ctrl_packet, int curr_nbr_id, int cur_tick){
	int curr_nbr_idx = nbr_to_idx[curr_nbr_id];
	int nbr_cluster_idx = base_clique_to_cluster_map[curr_nbr_id / BASE_CLIQUE_SIZE];
	int num_tokens = ctrl_packet->num_tokens;

	// Parse received tokens.
	for (int i = 0; i < num_tokens; i++) {
		int bucket_id = ctrl_packet->token_bucket_ids[i];

		if (bucket_id == INVALID_BUCKET)
			continue; 
			
		if (VERBOSE_LEVEL >= 2) 
			fprintf(stderr,"[Node %d] received token #%d from %d for bucket ID=%d, count=%d. Time = %d\n", 
						id, i+1, curr_nbr_id, bucket_id, ctrl_packet->token_bucket_counts[i], cur_tick);

		int max_tokens_for_bucket = max_tokens_by_cluster[nbr_cluster_idx];
		if (is_local_bucket(bucket_id, curr_nbr_id)){
			// increment tokens.
			int prev_token_count = local_flow_buckets[curr_nbr_idx][bucket_id]->rem_tokens;
			assert(prev_token_count >= 0);
			int updated_token_count = prev_token_count + ctrl_packet->token_bucket_counts[i];
			// TODO: If we update token counts, then this will need to change a bit.
			assert(updated_token_count <= max_tokens_for_bucket);
			local_flow_buckets[curr_nbr_idx][bucket_id]->rem_tokens = updated_token_count;

			// If this  bucket was waiting for tokens, enqueue for sending!
			if (prev_token_count == 0
				&& !local_flow_buckets[curr_nbr_idx][bucket_id]->queue.empty()) {
				enqueue_flow_for_sending(bucket_id, curr_nbr_id);
			}

			// If all tokens are replenished and no packets are pending for this bucket,
			// erase the bucket to save memory.
			if (local_flow_buckets[curr_nbr_idx][bucket_id]->rem_tokens == max_tokens_for_bucket
				&& local_flow_buckets[curr_nbr_idx][bucket_id]->queue.empty()) {
				delete local_flow_buckets[curr_nbr_idx][bucket_id];
				local_flow_buckets[curr_nbr_idx].erase(bucket_id);
			}
		} else{
			// increment tokens.
			int prev_token_count = buckets[curr_nbr_idx][bucket_id]->rem_tokens;
			assert(prev_token_count >= 0);
			int updated_token_count = prev_token_count + ctrl_packet->token_bucket_counts[i];
			// TODO: If we update token counts, then this will need to change a bit.
			assert(updated_token_count <= max_tokens_for_bucket);
			buckets[curr_nbr_idx][bucket_id]->rem_tokens = updated_token_count;

			// If this  bucket was waiting for tokens, enqueue for sending!
			if (prev_token_count == 0 &&
				!buckets[curr_nbr_idx][bucket_id]->queue.empty()) {
				enqueue_bucket_for_sending(bucket_id, curr_nbr_id);
			}

			// If all tokens are replenished and no packets are pending for this bucket,
			// erase the bucket to save memory.
			if (buckets[curr_nbr_idx][bucket_id]->rem_tokens == max_tokens_for_bucket
				&& buckets[curr_nbr_idx][bucket_id]->queue.empty()) {
				delete buckets[curr_nbr_idx][bucket_id];
				buckets[curr_nbr_idx].erase(bucket_id);
			}
		}
	}
}

RDControl* Node::send_rdc (int cur_tick) {
	int curr_nbr_id = next_pkt_to_send_nbr;
	if (curr_nbr_id == -1) return NULL;
	int curr_nbr_idx = nbr_to_idx[curr_nbr_id];

	RDControl *rdc_to_send = NULL;

	if (rd_pacing_delay > 0) {
		rd_pacing_delay -= 1;
		if (rd_pacing_delay < 0) {
			rd_pacing_delay = 0;
		}
	}

   	if (!rdc_send_queue[curr_nbr_idx].empty()) {
		// Send the next pull in the send queue
		rdc_to_send = rdc_send_queue[curr_nbr_idx].front();
		rdc_send_queue[curr_nbr_idx].pop_front();
		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr, "[Node %d] Fwding  %s for flow_id=%d to node %d for dst %d.\n", id,
				RDControl_to_str(rdc_to_send), rdc_to_send->flow_id, curr_nbr_id, rdc_to_send->dst_ip);
		}
   	} else if (!local_rdc_queue.empty() && rd_pacing_delay < 10) {
		// If the send queue is empty, try to send a pending local pull
		rdc_to_send = local_rdc_queue.front();
		local_rdc_queue.pop_front();

		// Limit our PULL and NACK sending rate so that we don't request beyond our bandwidth guarantee
		if (rdc_to_send->type == PULL) {
			rd_pacing_delay += NDP_CELLS_PER_PULL / NDP_TARGET_BW_FACTOR;
		} else if (rdc_to_send->type == NACK) {
			rd_pacing_delay += 1 / NDP_TARGET_BW_FACTOR;
		}
		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr, "[Node %d] Sending %s for flow_id=%d to node %d for dst %d.\n", id,
				RDControl_to_str(rdc_to_send), rdc_to_send->flow_id, curr_nbr_id, rdc_to_send->dst_ip);
		}
   	}

	return rdc_to_send;
}

void Node::receive_rdc (int cur_tick, RDControl *received_rdc) {
   	if (received_rdc == NULL || received_rdc->type == INVALID) {
      	return;
   	}

   	// Check if the pull is destined to this node
   	if (received_rdc->dst_ip == id) {
      	receive_rdc_destined_to_this_node(cur_tick, received_rdc);
      	return;
   	}
	forward_rdc_packet(cur_tick, received_rdc);
	return;
}

void Node::receive_rdc_destined_to_this_node(int cur_tick, RDControl *received_rdc) {
   	if (received_rdc->type == PULL) {
		int flow_id = received_rdc->flow_id;
		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr, "[Node %d] received PULL for flow_id=%d.\n", id, flow_id);
		}
      	if (currently_sending_flows.contains(flow_id)) {
        	currently_sending_flows[flow_id].budget += NDP_CELLS_PER_PULL;
			if (VERBOSE_LEVEL >= 2){
				fprintf(stderr, "[Node %d] Budget increased for flow_id=%d from dst_ip=%d to %d\n",
					id, flow_id, currently_sending_flows[flow_id].dst_ip,
					currently_sending_flows[flow_id].budget);
			}
      	}
   	} else if (received_rdc->type == DROP) {
		assert(local_receive_flows.contains(received_rdc->flow_id));
		// Queues at an intermediate hop were full, so a packet was dropped.
		// I need to send a NACK to the source of the flow to request
		// this dropped packet to be retransmitted.
		RDControl* nack_to_send = new RDControl();
		nack_to_send->type = NACK;
		nack_to_send->src_ip = id;
		nack_to_send->dst_ip = received_rdc->src_ip;
		nack_to_send->sequence_num = received_rdc->sequence_num;
		nack_to_send->flow_id = received_rdc->flow_id;
		local_rdc_queue.push_back(nack_to_send);
		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr, "[Node %d] received DROP for flow_id=%d seq# %d from dst_ip=%d.\n",
				id, received_rdc->flow_id, received_rdc->sequence_num, received_rdc->src_ip);
		}
   	} else if (received_rdc->type == NACK) {
		if (VERBOSE_LEVEL >= 2){
			fprintf(stderr, "[Node %d] received NACK for flow_id=%d seq# %d from dst_ip=%d.\n",
				id, received_rdc->flow_id, received_rdc->sequence_num, received_rdc->src_ip);
		}
		Packet *packet_to_send = new Packet();
		packet_to_send->src_ip = id;
		packet_to_send->dst_ip = received_rdc->src_ip;
		packet_to_send->generated_tick = cur_tick;
		packet_to_send->flow_id = received_rdc->flow_id;
		packet_to_send->sequence_num = received_rdc->sequence_num;
		ndp_retransmit_queue.push_back(packet_to_send);
   	}
	delete received_rdc;
}

void Node::forward_rdc_packet(int cur_tick, RDControl *received_rdc) {
   	int dst_ip = received_rdc->dst_ip;
	int dst_cluster_idx = base_clique_to_cluster_map[dst_ip / BASE_CLIQUE_SIZE];
	int next_hop = -1;
	if (dst_cluster_idx == my_cluster_idx){
		// Already in dest cluster, send directly to destination.
		next_hop = dst_ip;
	} else {
		// Forward to a random neighbor in the destination cluster.
		int clique_idx = rand() % cluster_wise_nbrs[dst_cluster_idx].size();
		int nbr = cluster_wise_nbrs[dst_cluster_idx][clique_idx];
		next_hop = nbr;
	}
	if (VERBOSE_LEVEL >= 2){
		fprintf(stderr, "[Node %d] Fwd %s for flow_id=%d seq# %d from src_ip=%d to nbr %d.\n",
			id, RDControl_to_str(received_rdc), received_rdc->flow_id, 
			received_rdc->sequence_num, received_rdc->src_ip, next_hop);
	}
	int nbr_idx = nbr_to_idx[next_hop];
	rdc_send_queue[nbr_idx].push_back(received_rdc);
}

/* -----------------   LOGGING FUNCTIONS --------------------- */

void Node::record_current_queue_lengths (std::ofstream &outfile) {
	outfile << id << ": " << curr_enqueued_frames << " " << curr_local_frames;
	if (USE_NDP) outfile << " " << ndp_retransmit_queue.size();
	outfile << std::endl;
}

void Node::record_curr_enqueued_frames_per_link (std::ofstream &outfile) {
   for (auto &cluster: cluster_wise_nbrs){
		for(int nbr: cluster) {
			int nbr_idx = nbr_to_idx[nbr];
			if (curr_enqueued_frames_per_link[nbr_idx] || curr_local_frames_per_link[nbr_idx]) {
				outfile << id << "," << nbr << ": " << curr_enqueued_frames_per_link[nbr_idx]
						<< ", " << curr_local_frames_per_link[nbr_idx] << std::endl;
			}
      }
   }
}

void Node::record_max_enqueued_frames_per_link (std::ofstream &outfile) {
   for (auto &cluster: cluster_wise_nbrs){
		for(int nbr: cluster) {
			int nbr_idx = nbr_to_idx[nbr];
			if (max_enqueued_frames_per_link[nbr_idx]) {
				outfile << id << "," << nbr << ": " << max_enqueued_frames_per_link[nbr_idx] << std::endl;
			}
      	}
   }
}

void Node::record_pending_local_flows (std::ofstream &outfile) {
    outfile << id << ": " << currently_sending_flows.size() << std::endl;  
}

void Node::record_incomplete_flows (std::ofstream &outfile, int cur_tick) {
   for(const auto & [flow_id, flow] : local_receive_flows) {
      if(flow.remaining_frames > 0 && flow.remaining_frames < flow.num_frames) {
         outfile << flow_id << ",";
         outfile << flow.num_frames - flow.remaining_frames << ",";
         outfile << cur_tick - flow.start_tick + 1 << ",";
         outfile << flow.num_frames << std::endl;
      }
   }
}

void Node::record_wasted_slots (std::ofstream &outfile) {
	outfile << id << "," << num_wasted_recv_slots << "," << num_wasted_send_slots << std::endl;
}

void PriorityQueue::update(int new_priority, int bucket) {
   auto element = std::find_if(this->c.begin(),this->c.end(), [=](std::pair<int,int> pair){return pair.second == bucket;});
   assert(element != this->c.end());
   element->first = new_priority;
   std::make_heap(this->c.begin(), this->c.end(), this->comp);
}

void PriorityQueue::assert_does_not_contain(int bucket) {
   auto element = std::find_if(this->c.begin(),this->c.end(), [=](std::pair<int,int> pair){return pair.second == bucket;});
   assert(element == this->c.end());
}