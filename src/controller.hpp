#ifndef __CONTROLLER_H
#define __CONTROLLER_H

#include <vector>
#include <unordered_map>
#include <map>
#include <cassert>
#include "util.hpp"
#include "node.hpp"

using namespace std;

/*
#define NUM_NODES 256
#define NUM_PORTS_PER_NODE 4
#define NUM_PORTS_PER_SWITCH 4
#define NUM_WAVELENGTHS 100

class Switch {
    // For each node connected to this switch, get neighbors for different (ordered) wavelengths.
    // For ex., if port_to_neighbors_map[0] = {0, 1, 2, 3}, then this switch connects node 0
    // to node i via wavelength i for i=0,1,2,3.
    std::unordered_map<int,std::vector<int>> port_to_neighbors_map;
};
*/

typedef struct {
    int update_tick;
    int schedule_length;
    vector<vector<int>> cluster_bandwidth_matrix;
    int** schedule_matrix;
    vector<vector<int>> clusters;
    std::unordered_map<int,int> base_clique_to_cluster;
    bool change_clusters;
} TopologyUpdate;

class Controller{
    // std::vector<std::vector<int>> curr_schedule_wavelengths;         // Schedule of wavelengths configured currently at each node.
    // std::vector<std::vector<int>> curr_schedule_nbrs;                // Schedule of wavelengths configured currently at each node.
    // std::vector<Switch> switches;
    // std::vector<std::vector<int>> node_to_switch_maps;

    int num_nodes;
    int _num_clusters;
    int _cluster_size;
    int** _schedule_matrix;
    int** _prev_schedule_matrix;

    std::vector<std::vector<int>> _clusters;
    std::vector<std::vector<int>> curr_cliques;
    std::vector<int> curr_node_to_clique_map;
    std::unordered_map<int,int> _base_clique_to_cluster;
    std::vector<vector<int>> _cluster_bandwidth_matrix;
	std::vector<vector<int>> _max_tokens_by_cluster;
    std::vector<vector<int>>  _ndp_starting_budget;
    std::vector<Node*> nodes;

    // Map of update time (s) to bw_matrix, schedule_matrix (since were not currently updating the clusters).
    std::map<double, TopologyUpdate> schedule_updates;
    
    public:

    Controller(int N) : num_nodes (N) {
        curr_node_to_clique_map.resize(num_nodes, -1);
    };

    void init_topology(string topology_filename, vector<Node*> &nodes_);
    
    void read_topology_updates(string topology_update_filename); 
    void propagate_next_update_to_nodes();
    void update_schedule(int curr_tick);
    
    double get_next_update_time(){
        if (schedule_updates.empty()) return -1;
        return schedule_updates.begin()->first;
    }

    int send_update_and_recv_acks(int curr_tick);

    void complete_schedule_update();

    void init_uniform_topology(const vector<Node*> &nodes);

    void fail_n_nodes(int num_to_fail);

    private:

    void init_base_cliques();

    void read_topology_from_file(std::ifstream &topology_file, std::vector<std::vector<int>> &clusters,
        std::unordered_map<int,int> &base_clique_to_cluster, std::vector<vector<int>> &cluster_bandwidth_matrix);
    int** read_schedule_from_file(std::ifstream &topology_file, int num_clusters, int &schedule_length);
    void set_HBH_token_counts(std::vector<vector<int>> &bw_matrix, 
        std::vector<vector<int>> &max_tokens_by_cluster, bool log=true);
    void set_NDP_starting_budget(std::vector<vector<int>> &bw_matrix, 
        std::vector<vector<int>> &ndp_starting_budget, bool log=true);

    // TODO
    // bool is_schedule_feasible();

};

#endif