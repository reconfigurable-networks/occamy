#ifndef __UTIL_H
#define __UTIL_H

#include <vector>

using namespace std;

void quantize_schedule_split(double bw_locality, 
        std::vector<bool> &is_intra_clique_slot_quantized);

int** quantize_to_schedule(vector<vector<double>> &bw_matrix);

#endif