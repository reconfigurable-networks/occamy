#include <cstdio>
#include <algorithm>
#include <sstream>
#include <math.h>

#include "controller.hpp"
#include "node.hpp"
#include "global_vars.hpp"
#include <cmath>

bool are_clusters_equal(std::vector<std::vector<int>> &clusters1, std::vector<std::vector<int>> &clusters2){
    if (clusters1.size() != clusters2.size()) return false;
    int num_clusters = clusters1.size();
    if (num_clusters == 0) return true;
    if (clusters1[0].size() != clusters2[0].size()) return false;
    int cluster_size = clusters1[0].size();

    for (int cluster_idx = 0; cluster_idx < num_clusters; cluster_idx++){
        for (int i = 0; i < cluster_size; i++){
            if(clusters1[cluster_idx][i] != clusters2[cluster_idx][i])
                return false;
        }
    }
    return true;
}

int** Controller::read_schedule_from_file(std::ifstream &topology_file,
                                int num_clusters, int &schedule_length){
    string line;
    getline(topology_file, line);
    schedule_length = std::stoi(line);
    if (logfile.is_open()) 
        logfile << "sched len = " << schedule_length << std::endl;

    int **schedule_matrix = new int*[num_clusters];
    for (int i = 0; i < num_clusters; i++){
        int num_unset_slots = 0;
        schedule_matrix[i] = new int[schedule_length];
        assert(topology_file.peek() != EOF);

        getline(topology_file, line);
        stringstream ss(line);
        for (int j = 0; j < schedule_length; j++){
            ss >> schedule_matrix[i][j];
            if (schedule_matrix[i][j] == -1)
                num_unset_slots++;
        }
        if (logfile.is_open()) 
            logfile << "num_unset_slots=" << num_unset_slots << std::endl;
        assert((((double) num_unset_slots) / schedule_length) < 0.01);
    }
    return schedule_matrix;
}

// Not being used at the moment.
void Controller::read_topology_from_file(std::ifstream &topology_file, std::vector<std::vector<int>> &clusters,
        std::unordered_map<int,int> &base_clique_to_cluster, std::vector<vector<int>> &cluster_bandwidth_matrix){
    string line;
    getline(topology_file, line);
    int num_clusters = std::stoi(line);
    NUM_CLUSTERS = num_clusters;
    // TODO: Currently only doing uniform sized cliques.
    int cluster_size = NUM_BASE_CLIQUES / num_clusters;
    CLUSTER_SIZE = cluster_size;
    clusters.resize(num_clusters);

    std::stringstream log_out;
    log_out << "Clusters:\n";
    for (int cluster_idx = 0; cluster_idx < num_clusters; cluster_idx++){
        clusters[cluster_idx].resize(cluster_size);
        assert(topology_file.peek() != EOF);

        getline(topology_file, line);
        stringstream ss(line);
        int clique_idx;
        for (int i = 0; i < cluster_size; i++){
            ss >> clique_idx;
            log_out << clique_idx << " ";
            clusters[cluster_idx][i] = clique_idx;
            base_clique_to_cluster[clique_idx] = cluster_idx;
        }
        log_out << "\n";
    }
    if (logfile.is_open()) logfile << log_out.str();
        

    cluster_bandwidth_matrix.resize(num_clusters);
    double min_bw = 1;
    log_out.str("");
    log_out << "Quantized BW Matrix\n";
    for (int i = 0; i < num_clusters; i++){
        cluster_bandwidth_matrix[i].resize(num_clusters);

        assert(topology_file.peek() != EOF);

        getline(topology_file, line);
        stringstream ss(line);
        for (int j = 0; j < num_clusters; j++){
            ss >> cluster_bandwidth_matrix[i][j];
            log_out << cluster_bandwidth_matrix[i][j] << " ";
            if (cluster_bandwidth_matrix[i][j] < min_bw){
                min_bw = cluster_bandwidth_matrix[i][j];
            }
        }
        log_out << "\n";
    }
    // We wanna cap cluster schedule length to 1000 for now.
    // assert(min_bw >= 1);
    log_out << "Min bandwidth value: " << min_bw << std::endl;
    if (logfile.is_open()) logfile << log_out.str();
}

// Sets base cliques, and inter/intra neighbors.
void Controller::init_topology(string topology_filename, vector<Node*> &nodes_){
    nodes = nodes_;
    // init_base_cliques();

    // Read initial topology - clusters and schedule.
    std::ifstream topology_file;
    topology_file.open(topology_filename);
    read_topology_from_file(topology_file, _clusters, _base_clique_to_cluster, _cluster_bandwidth_matrix);
    _num_clusters = _clusters.size();
    _cluster_size = NUM_BASE_CLIQUES / _num_clusters;
    _schedule_matrix = read_schedule_from_file(topology_file, _num_clusters, CLUSTER_SCHEDULE_LEN);
    topology_file.close();
    
    fprintf(stderr, "Clusters:\n");
    for (int i = 0; i < _num_clusters; i++){
        for(int clique_idx: _clusters[i]){
            fprintf(stderr, "%d, ", clique_idx);
        }
        fprintf(stderr, "\n");
    }

    // Set schedule and controller for all nodes.
    for(auto &node: nodes){
        node->init_schedule();
        node->set_schedule_matrix(_schedule_matrix);
    }

    for (int i = 0; i < _num_clusters; i++){
        for (int slot_idx = 0; slot_idx < CLUSTER_SCHEDULE_LEN; slot_idx++){
            // fprintf(stderr, "Setting all nodes for slot %d, %d\n",i, slot_idx);
            int j = _schedule_matrix[i][slot_idx];
            if (j == -1) continue;

            // Set send schedule slot for all nodes in cluster i.
            for(int clique_idx: _clusters[i]){
                int s = clique_idx * BASE_CLIQUE_SIZE; 
                int e = (clique_idx + 1) * BASE_CLIQUE_SIZE;
                for(int node_idx = s; node_idx < e; node_idx++){
                    nodes[node_idx]->set_send_slot(slot_idx, j);
                }
            }
        }
    }

    if (USE_HBH) set_HBH_token_counts(_cluster_bandwidth_matrix, _max_tokens_by_cluster);
    else if (USE_NDP) set_NDP_starting_budget(_cluster_bandwidth_matrix, _ndp_starting_budget);
    
    // Set neighbors for all nodes.
    for(int node_idx = 0; node_idx < NUM_NODES; node_idx++){
        nodes[node_idx]->set_cluster_wise_nbrs(_base_clique_to_cluster, _clusters);
        if (USE_HBH) nodes[node_idx]->set_token_counts(_max_tokens_by_cluster);
        else if (USE_NDP) nodes[node_idx]->set_ndp_budgets(_ndp_starting_budget);
    }

    // Init queues all nodes.
    for(auto node: nodes){
        node->init_queues();
        node->set_adjacent_nodes(nodes);
    }
}

void Controller::read_topology_updates(string topology_update_filename){
    std::ifstream topology_update_file;
    topology_update_file.open(topology_update_filename);

    // Each line of update file should be of the form:
    // update_time_in_seconds topology_filename
    string line;
    TopologyUpdate *prev_update = new TopologyUpdate();
    prev_update->cluster_bandwidth_matrix = _cluster_bandwidth_matrix;
    prev_update->schedule_length = CLUSTER_SCHEDULE_LEN;
    prev_update->schedule_matrix = _schedule_matrix;
    prev_update->update_tick = 0;

    while(topology_update_file.peek() != EOF){
        getline(topology_update_file, line);
        stringstream ss(line);

        double update_time_s;
        string topology_filename;

        ss >> update_time_s;
        ss >> topology_filename;

        if (logfile.is_open()){
            logfile << "Expecting topology update at time " << update_time_s << " to topology in " << topology_filename << endl;
            logfile << "Reading from update file..." << endl;
        }

        std::ifstream topology_file;
        topology_file.open(topology_filename);

        TopologyUpdate update;

        read_topology_from_file(topology_file, update.clusters, update.base_clique_to_cluster, update.cluster_bandwidth_matrix);
        
        // NOTE: We are assuming that the file contains updates in sequential order.
        update.change_clusters = !are_clusters_equal(update.clusters, prev_update->clusters);
        if (update.change_clusters){
            // Currently only supporting oblivious -> non-oblivious topology.
            // TODO: Extend to general case?
            if (logfile.is_open()){
                logfile << "Updates clusters also!" << endl;
            }
            assert(_clusters.size() == 1);
        }
       
        update.schedule_matrix = read_schedule_from_file(topology_file, update.clusters.size(), update.schedule_length);
        if (update.schedule_length != CLUSTER_SCHEDULE_LEN){
            logfile << "Updated schedule has different length! " << update.schedule_length << " vs " << CLUSTER_SCHEDULE_LEN << endl;
        }

        schedule_updates[update_time_s] = update;
        
        prev_update = &update;
        topology_file.close();
    }
}

// TODO: Avoid duplication of code here and in init_topology.
// This function is simply propagating the update -- not executing it.
void Controller::propagate_next_update_to_nodes(){
    
    if (schedule_updates.empty()) return;

    double update_time_s = schedule_updates.begin()->first;
    TopologyUpdate update = schedule_updates.begin()->second;
    
    std::vector<vector<int>> &bw_matrix = update.cluster_bandwidth_matrix;
    int** schedule_matrix = update.schedule_matrix;
    std::vector<vector<int>> &clusters = update.clusters;
    int num_clusters = clusters.size();

    if (logfile.is_open()){
        logfile << "Propagating topology update for time " << update_time_s << endl;

        if (update.change_clusters){
            logfile << "Clusters:\n";
            for (int i = 0; i < num_clusters; i++){
                for(int clique_idx: clusters[i]){
                    logfile << clique_idx << ", ";
                }
                logfile << endl;
            }
        }
        logfile << "BW Matrix is" << endl;
        for (int i = 0; i < num_clusters; i++){
            for (int j = 0; j < num_clusters; j++){
                logfile << bw_matrix[i][j] << " ";
            }
            logfile << endl;
        }
    }

    for (auto node: nodes){
        if (update.change_clusters){
            node->set_upcoming_clusters(update.clusters, update.base_clique_to_cluster);
        }
        node->init_upcoming_schedule(update.schedule_length);
        node->set_upcoming_schedule_matrix(schedule_matrix);
    }

    logfile << "Schedule Matrix is" << endl;
    for (int i = 0; i < num_clusters; i++) {
        for (int slot_idx = 0; slot_idx < update.schedule_length; slot_idx++){
            // fprintf(stderr, "Setting all nodes for slot %d, %d\n",i, slot_idx);

            int j = schedule_matrix[i][slot_idx];
            logfile << j << " ";
            if (j == -1) continue;

            // Set send schedule slot for all nodes in cluster i.
            for (int clique_idx: update.clusters[i]){
                int s = clique_idx * BASE_CLIQUE_SIZE; 
                int e = (clique_idx + 1) * BASE_CLIQUE_SIZE;
                for(int node_idx = s; node_idx < e; node_idx++){
                    nodes[node_idx]->set_new_send_slot(slot_idx, j);
                }
            }
        }
        logfile << endl;
    }

    fprintf(stderr, "After propagating update, next_cluster_wise_send_schedule at cluster 3 is:\n");
    nodes[0]->print_next_send_schedule(update.schedule_length);

    // TODO: We may need to support update of CC params as well.

    // if (USE_HBH) {
    //     std::vector<vector<int>> max_tokens_by_cluster;
    //     set_HBH_token_counts(bw_matrix, max_tokens_by_cluster);
    //     for(int node_idx = 0; node_idx < NUM_NODES; node_idx++){
    //         nodes[node_idx]->set_upcoming_token_counts(max_tokens_by_cluster);
    //     }
    // } else if (USE_NDP) {
    //     std::vector<vector<int>>  ndp_starting_budget;
    //     set_NDP_starting_budget(bw_matrix, ndp_starting_budget);
    //     for(int node_idx = 0; node_idx < NUM_NODES; node_idx++){
    //         nodes[node_idx]->set_upcoming_ndp_budgets(ndp_starting_budget);
    //     }
    // }
}


int Controller::send_update_and_recv_acks(int curr_tick){
    assert(!schedule_updates.empty());

    double update_time_s = schedule_updates.begin()->first;
    TopologyUpdate update = schedule_updates.begin()->second;

    if (!update.change_clusters){
        return curr_tick;
    } else{
        int max_drain_ticks = 0;
        for (auto node: nodes){
            int drain_ticks = node->calc_drain_ticks();
            max_drain_ticks = (drain_ticks > max_drain_ticks) ?
                                drain_ticks : max_drain_ticks;
        }
        fprintf(stderr, "[Controller] Time slots required for topology drainining = %d\n", max_drain_ticks);
        return max_drain_ticks + curr_tick;
    }
}

// Migrate to new upcoming schedule.
void Controller::update_schedule(int curr_tick){
    assert(!schedule_updates.empty());

    double update_time_s = schedule_updates.begin()->first;
    TopologyUpdate update = schedule_updates.begin()->second;

    _prev_schedule_matrix = _schedule_matrix;
    _schedule_matrix = update.schedule_matrix;
    CLUSTER_SCHEDULE_LEN = update.schedule_length;

    for (auto node: nodes){
        if (update.change_clusters){
            node->update_clusters(curr_tick, nodes);
        }
        node->update_schedule(curr_tick);
    }
}

// The receive schedules will also finish updating now.
void Controller::complete_schedule_update(){
    // TODO: Memory clearing doesn't work -- leaks exist. 
    // Either fix this or reallocate in place?
    // for (int i = 0; i < _num_clusters; i++){
    //     delete[] _prev_schedule_matrix[i];
    // }
    // delete[] _prev_schedule_matrix;
    _prev_schedule_matrix = NULL;

    schedule_updates.erase(schedule_updates.begin()->first);

    // TODO: Could call propagate_next_update_to_nodes here, and rename it to prepare for next update or sth.
}

// Fails N nodes, ensuring that they are evenly distributed.
void Controller::fail_n_nodes(int num_to_fail){
    if (num_to_fail == 0) return;
    
    int num_failed = 0;
    int cluster_idx = 0;
    vector<int> idx_within_cluster(_num_clusters, 0);
    int nodes_per_cluster = _cluster_size * BASE_CLIQUE_SIZE;

    if (logfile.is_open()){
        logfile << "Failing " << num_to_fail << " nodes:\n";
    }
    while (num_failed < num_to_fail) {
        assert(idx_within_cluster[cluster_idx] < nodes_per_cluster);
        int bc_idx = idx_within_cluster[cluster_idx] / BASE_CLIQUE_SIZE;
        int idx_in_clique = idx_within_cluster[cluster_idx] % BASE_CLIQUE_SIZE;
        int node_idx = (_clusters[cluster_idx][bc_idx] * BASE_CLIQUE_SIZE) + idx_in_clique;

        nodes[node_idx]->fail_node();
        is_failed_node[node_idx] = true;
        if (logfile.is_open()){
            logfile << node_idx << ", ";
        }
        idx_within_cluster[cluster_idx]++;
        cluster_idx = (cluster_idx + 1) % _num_clusters;
        num_failed++;
    }
    if (logfile.is_open()){
        logfile << endl;
    }
}


void Controller::set_HBH_token_counts(std::vector<vector<int>> &bw_matrix, 
                        std::vector<vector<int>> &max_tokens_by_cluster, bool log){
	int num_clusters = bw_matrix.size();
    max_tokens_by_cluster.resize(num_clusters);

    for (int i = 0; i < num_clusters; i++){
        max_tokens_by_cluster[i].resize(num_clusters);
        for (int j = 0; j < num_clusters; j++){
            if (i == j){
                max_tokens_by_cluster[i][j] = MAX_TOKENS_PER_BUCKET;
            } else{
                double send_slots = bw_matrix[i][j];
                double recv_slots = bw_matrix[j][i];
                if (recv_slots == 0){
                    // TODO: Send infinite packets?
                    max_tokens_by_cluster[i][j] = (send_slots > 0) ? -1 : 0;
                    continue;
                }
                max_tokens_by_cluster[i][j] = std::ceil((send_slots / recv_slots)
                                                * MAX_TOKENS_PER_BUCKET);
            }
            if (max_tokens_by_cluster[i][j] < MAX_TOKENS_PER_BUCKET)
                max_tokens_by_cluster[i][j] = MAX_TOKENS_PER_BUCKET;
        }
    }

    if (log && logfile.is_open()){
        std::stringstream log_out;
        log_out << "HBH Token matrix:\n";
        for (int i = 0; i < num_clusters; i++){
            for (int j = 0; j < num_clusters; j++){
                log_out << max_tokens_by_cluster[i][j] << " ";
            }
            log_out << "\n";
        }
        logfile << log_out.str();
        logfile.flush();
    }
}

void Controller::set_NDP_starting_budget(std::vector<vector<int>> &bw_matrix, 
    std::vector<vector<int>> &ndp_starting_budget, bool log){
    int num_clusters = bw_matrix.size();
    ndp_starting_budget.resize(num_clusters);

    int prop_delay = (3 * PROP_DELAY_TS);
    for (int i = 0; i < num_clusters; i++){
        ndp_starting_budget[i].resize(num_clusters);
        double bw_locality = ((double) bw_matrix[i][i]) / CLUSTER_SCHEDULE_LEN;
        for (int j = 0; j < num_clusters; j++){
            int rtt_circuit_delay;
            double bw_factor = 1;
            if (i == j){
                bw_factor = bw_locality / 2;
                rtt_circuit_delay = 4 * (CLUSTER_SIZE-1) / bw_locality;
            } else{
                double bw_ij = ((double) bw_matrix[i][j]) / CLUSTER_SCHEDULE_LEN;
                int delay_ij = (1 / bw_ij) + ((2 * (CLUSTER_SIZE-1) / bw_locality));
                double bw_ji = ((double) bw_matrix[j][i]) / CLUSTER_SCHEDULE_LEN;
                int delay_ji = (1 / bw_ji) + ((2 * (CLUSTER_SIZE-1) / bw_locality));
                rtt_circuit_delay = delay_ij + delay_ji;
                bw_factor = bw_ij * CLUSTER_SIZE;
            }

            ndp_starting_budget[i][j] =  ((2 * prop_delay) + rtt_circuit_delay) 
                                            * bw_factor * NDP_TARGET_BW_FACTOR;
        }
    }

    if (log && logfile.is_open()){
        std::stringstream log_out;
        log_out << "NDP starting budget matrix:\n";
        for (int i = 0; i < num_clusters; i++){
            for (int j = 0; j < num_clusters; j++){
                log_out << ndp_starting_budget[i][j] << " ";
            }
            log_out << "\n";
        }
        logfile << log_out.str();
        logfile.flush();
    }
}

// void Controller::assert_schedule_consistency(int send_node, int recv_node, int tick){
//     int send_cluster_idx = _base_clique_to_cluster[send_node / BASE_CLIQUE_SIZE];
//     int recv_cluster_idx = _base_clique_to_cluster[recv_node / BASE_CLIQUE_SIZE];

//     nodes[send_node]->assert_send_slot_consistent(tick, recv_cluster_idx);
// }

void Controller::init_base_cliques(){
    // TODO: This function is just logging the base cliques
    // and not doing anything else?
    assert(BASE_CLIQUE_SIZE > 0);
    assert(num_nodes % BASE_CLIQUE_SIZE == 0);
    
    int num_cliques = num_nodes / BASE_CLIQUE_SIZE;
    std::stringstream log_out;
    log_out << "Num base cliques = " << num_cliques << std::endl;

    log_out << "Base cliques:\n";
    for(int i = 0; i < num_cliques; i++){
        vector<int> clique_i;
        clique_i.resize(BASE_CLIQUE_SIZE);
        int start = i*BASE_CLIQUE_SIZE;
        for (int j = 0; j < BASE_CLIQUE_SIZE; j++){
            clique_i[j] = start + j;
            log_out << clique_i[j] << ", ";
        }
        log_out << '(' << clique_i.size() << ")\n";
    }
    if (logfile.is_open()) logfile << log_out.str();
}

// Initialize the network to have num_cliques equal-sized cliques and uniform
// traffic across network (so locality ratio is proportional to clique size).
// TODO: re-implement this function.
void Controller::init_uniform_topology(const vector<Node*> &nodes){
    // curr_cliques.push_back(clique_i);
    // curr_node_to_clique_map[start+j] = i;
    // _base_clique_to_cluster
    // set_schedule_all_nodes(nodes);
    // set_routing_all_nodes(nodes);
    for(auto node: nodes){
        node->init_queues();
    }
}