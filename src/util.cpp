#include "util.hpp"
#include "global_vars.hpp"

#include <cmath>
#include <cassert>
#include <cstdio>
#include <numeric>
#include <string>
#include <sstream>
#include <cmath>
#include <algorithm>
#include <random>

void quantize_schedule_split(double bw_locality, 
        std::vector<bool> &is_intra_clique_slot_quantized){

    std::stringstream output_log;
    char temp[1000];
    sprintf(temp, "q = %f\n", bw_locality);
    output_log << temp;

    // Round down to one decimal point, and multiply by 10.
    int q_nominator = floor(bw_locality * 10);
    int q_denominator = 10;
    sprintf(temp, "Rational q = %d/%d\n",q_nominator, q_denominator);
    output_log << temp;

    // Reduce ratio to simplest form.
    int g = std::gcd(q_nominator, q_denominator);
    q_nominator = q_nominator / g;
    q_denominator = q_denominator / g;
    sprintf(temp, "q = %d/%d\n", q_nominator, q_denominator);
    output_log << temp;

    int q_int = q_nominator / q_denominator;
    int extra_intra_clique_slots = q_nominator % q_denominator;
    int total_slots = q_nominator + q_denominator;
    is_intra_clique_slot_quantized.resize(total_slots);
    int idx = 0;
    sprintf(temp, "Total schedule slots = %d\n", total_slots);
    output_log << temp;
    for(int i = 0; i < q_denominator; i++){
        int num_intra_slots_to_add = q_int;
        if (i < extra_intra_clique_slots)
            num_intra_slots_to_add++;

        for(int j = 0; j < num_intra_slots_to_add; j++){
            is_intra_clique_slot_quantized[idx++] = true;
            output_log << "1 ";
        }
        output_log << "0 ";
        is_intra_clique_slot_quantized[idx++] = false;
    }
    if (logfile.is_open()) logfile << output_log.str() << std::endl;
    assert(idx == total_slots);
}

int** quantize_to_schedule(vector<vector<double>> &bw_matrix){
    int num_clusters = bw_matrix.size();
    int rem_slots[num_clusters][num_clusters];
    int total_recv_slots[num_clusters];
    int max_slots = 0;
    for (int i = 0; i < num_clusters; i++){
        int total_send_slots = 0;
        for (int j = 0; j < num_clusters; j++){
            // Rounding down -- some slots may be idle.
            // Hopefully this is minimized by sinkhorn approximation. 
            rem_slots[i][j] = int(bw_matrix[i][j] * CLUSTER_SCHEDULE_LEN);
            total_send_slots += rem_slots[i][j];
            total_recv_slots[j] += rem_slots[i][j];
            fprintf(stderr, "%d\t", rem_slots[i][j]);
        }
        fprintf(stderr, "%d\n", total_send_slots);
        assert(total_send_slots <= CLUSTER_SCHEDULE_LEN);
        if (max_slots < total_send_slots) max_slots = total_send_slots;
    }
    for (int i = 0; i < num_clusters; i++){
        fprintf(stderr, "%d\t", total_recv_slots[i]);
        if (max_slots < total_recv_slots[i]) max_slots = total_recv_slots[i];
    }
    fprintf(stderr, "\n");
    if (max_slots != CLUSTER_SCHEDULE_LEN){
        CLUSTER_SCHEDULE_LEN = max_slots;
        fprintf(stderr, "Resetting total slots to be %d\n",CLUSTER_SCHEDULE_LEN);
    }

    int ** schedule_matrix = new int*[num_clusters];
    
    vector<int> slot_indices(CLUSTER_SCHEDULE_LEN, 0);
	std::iota(slot_indices.begin(), slot_indices.end(), 0);
    vector<int> cluster_order(num_clusters, 0);
	std::iota(cluster_order.begin(), cluster_order.end(), 0);
    
    std::random_device rd;
    std::mt19937 g(rd());
    std::shuffle(slot_indices.begin(), slot_indices.end(), g); 

    vector<vector<bool>> recv_slot_taken(num_clusters, 
                            vector<bool>(CLUSTER_SCHEDULE_LEN,false));
    for (int i = 0; i < num_clusters; i++){
        int num_unset_slots = 0;
        schedule_matrix[i] = new int[CLUSTER_SCHEDULE_LEN];
        for (int k = 0; k < CLUSTER_SCHEDULE_LEN; k++){
            int slot_idx = slot_indices[k];
            schedule_matrix[i][slot_idx] = -1;
            std::shuffle(cluster_order.begin(), cluster_order.end(), g); 

            for (int j_idx = 0; j_idx < num_clusters; j_idx++){
                int j = cluster_order[j_idx];
                if (!recv_slot_taken[j][slot_idx] && rem_slots[i][j] > 0){
                    schedule_matrix[i][slot_idx] = j;
                    rem_slots[i][j]--;
                    recv_slot_taken[j][slot_idx] = true;
                    break;
                }
            }
            if (schedule_matrix[i][slot_idx] == -1)
                num_unset_slots++;
        }
        fprintf(stderr, "%d num_unset_slots=%d\n", i, num_unset_slots);
        assert((((double) num_unset_slots) / CLUSTER_SCHEDULE_LEN) < 0.03);
    }

    for (int i = 0; i < num_clusters; i++){
        for (int slot_idx = 0; slot_idx < CLUSTER_SCHEDULE_LEN; slot_idx++){
            fprintf(stderr, "%d\t", schedule_matrix[i][slot_idx]);
        }
        fprintf(stderr, "\n");
    }
    return schedule_matrix;
}

