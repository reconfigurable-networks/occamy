import math
from random import random,randint
import os
import sys
import pickle
import numpy as np
import seaborn as sns
import matplotlib.pyplot as plt
import util
import cv2
from collections import defaultdict
import argparse
import threading
import pandas as pd
import multiprocessing as mp

num_nodes = 0
cluster = None
linkrate_Gbps = 0                      # bytes / second
total_time_s = 0
loadfrac = 1
dirname = "/home/ns624/fb_data_analysis"

# global data structures.
flow_size_cdf = dict()
lambda_network = 0
traffic_matrix = None
row_norm_prob_matrix = None
src_rack_probabilities = None
prob_matrix = None

def parse_args():
    global num_nodes, cluster, linkrate_Gbps, total_time_s, loadfrac

    parser = argparse.ArgumentParser()
    parser.add_argument('-n', type=int, help="Network size")
    parser.add_argument('-c', type=str, help="FB cluster A (DB), B (Web) or C (Hadoop).")
    parser.add_argument('-l', type=float, default=1, help="Target load fraction.")
    parser.add_argument('-b', type=float, default=345, help="Link rate in Gbps.")
    parser.add_argument('-t', type=float, default=0.5, 
                        help="Trace duration in seconds.")
    parser.add_argument('--use-TM', action='store_true',
                        help="Whether to generate trace based on normalized traffic matrix."
                        "By default, generation uses raw probability matrix.")
    parser.add_argument('--skewed', action='store_true')
    parser.add_argument('--load-top-racks',type=float, default=1.0)
    parser.add_argument('--num-workers', type=int, default=1)
    parser.add_argument('--structure-filename', type=str, default=None)
    parser.add_argument('--my-filename-prefix', type=str, default=None)
    args = parser.parse_args()

    num_nodes = args.n
    linkrate_Gbps = args.b
    total_time_s = args.t
    loadfrac = args.l
    print(num_nodes, "nodes")
    print(linkrate_Gbps, "Gbps")

    cluster = args.c
    if cluster in ['a','A','A_DB']:
        cluster = "A_DB"
    elif cluster in ['b','B','B_Web']:
        cluster = "B_Web"
    elif cluster in ['c','C']:
        cluster = "C_Hadoop"
    else:
        print("INVALID CLUSTER!!")
        exit(1)

    if args.my_filename_prefix is None:
        args.my_filename_prefix = f"{num_nodes}_{cluster}"

    return args

def parse_structural_distribution(structure_filename=None, my_filename_prefix=None):
    global traffic_matrix, row_norm_prob_matrix, src_rack_probabilities, prob_matrix

    print("structure from ", structure_filename)
    print("my_filename_prefix=", my_filename_prefix)

    my_structure_filename = os.path.join(dirname,f"structure_{my_filename_prefix}")
    if os.path.exists(my_structure_filename):
        with open(my_structure_filename,'rb') as f:
            pickle_obj = pickle.load(f)
    
        prob_matrix = pickle_obj["raw_prob_matrix"]
        traffic_matrix = pickle_obj["normalized_traffic_matrix"]
        src_rack_probabilities = np.sum(prob_matrix, axis=1)
        row_norm_prob_matrix = prob_matrix / src_rack_probabilities[:, np.newaxis]
        return

    if structure_filename is None:
        structure_filename = f"{dirname}/fb_data_cluster{cluster}/structure"
    with open(structure_filename,'rb') as f:
        structure = pickle.load(f)
    num_racks_orig = structure['num_racks']
    num_src_dst_pairs_orig = num_racks_orig * num_racks_orig
    src_dst_prob_density = structure['active_src_dst_prob_density']
    num_node_pairs = num_nodes * num_nodes

    tm = np.zeros((num_racks_orig, num_racks_orig))
    for pair in src_dst_prob_density:
        src = pair // num_racks_orig
        dst = pair % num_racks_orig
        tm[src, dst] = src_dst_prob_density[pair]
    print("Raw TM from trace:")
    active_pairs = np.count_nonzero(tm)
    print(active_pairs, "active pairs --", active_pairs*100 / num_src_dst_pairs_orig, "%")
    quantiles_to_plot = [0.7]
    filtered_tm_list = util.filter_tm(tm, quantiles_to_plot)
    for i, tm_p in enumerate(filtered_tm_list):
        print(f"{quantiles_to_plot[i]}th percentile skew fraction:", np.sum(tm_p))
        sns.heatmap(tm_p, linewidth=0)
        plt.savefig(os.path.join(dirname, f"plots/raw_tm_{cluster}_{int(quantiles_to_plot[i]*100)}p.jpg"))
        plt.clf()

    if num_nodes != num_racks_orig:
        prob_matrix = cv2.resize(tm, dsize=(num_nodes, num_nodes), interpolation=cv2.INTER_LINEAR)
    else:
        prob_matrix = tm
    for i in range(num_nodes):
        prob_matrix[i,i] = 0
    prob_matrix = prob_matrix / np.sum(prob_matrix)
    print("After scaling:")
    active_pairs = np.count_nonzero(prob_matrix)
    print(active_pairs, "active pairs --", active_pairs * 100 / num_node_pairs,'%')
    filtered_tm_list = util.filter_tm(prob_matrix, quantiles_to_plot)
    for i, prob_matrix_p in enumerate(filtered_tm_list):
        print(f"{quantiles_to_plot[i]}th percentile skew fraction:", np.sum(prob_matrix_p))
        sns.heatmap(prob_matrix_p, linewidth=0)
        plt.savefig(os.path.join(dirname, f"plots/prob_matrix_{my_filename_prefix}_{int(quantiles_to_plot[i]*100)}p.jpg"))
        plt.clf()

    src_rack_probabilities = np.sum(prob_matrix, axis=1)
    tm, _, _ = util.sinkhorn(prob_matrix)
    active_pairs = np.count_nonzero(tm)
    print("After normalization:")
    print(active_pairs, "active pairs --", active_pairs * 100 / num_node_pairs,'%')

    hot_racks = util.get_hot_racks(prob_matrix, quantiles_to_plot)
    for i, hot_racks_ in enumerate(hot_racks):
        tm_p = np.zeros(tm.shape)
        for j in hot_racks_:
            tm_p[j,:] = tm[j,:]
            tm_p[:,j] = tm[:,j]
        sns.heatmap(tm_p, linewidth=0)
        plt.savefig(os.path.join(dirname, f"plots/normalized_tm_{my_filename_prefix}_{int(quantiles_to_plot[i]*100)}p.jpg"))
        plt.clf()

    pickle_obj = {
        "raw_prob_matrix": prob_matrix,
        "normalized_traffic_matrix": tm
    }
    with open(my_structure_filename,'wb') as f:
        pickle.dump(pickle_obj, f)
    src_rack_probabilities = np.sum(prob_matrix, axis=1)
    row_norm_prob_matrix = prob_matrix / src_rack_probabilities[:, np.newaxis]
    traffic_matrix = tm

def parse_flow_distribution():
    global flow_size_cdf
    
    flow_size_cdf_filename = f"{dirname}/flow_size_distributions/cluster{cluster}.csv"

    # Read flow size distribution
    with open(flow_size_cdf_filename) as f:
        lines = f.read().split("\n")

    avg_flow_size = 0
    last_cuml_prob = 0
    for line in lines:
        if line == "":
            continue
        size, cuml_prob = line.split(",")
        size = int(size); cuml_prob = float(cuml_prob)
        flow_size_cdf[cuml_prob] = size
        avg_flow_size += (cuml_prob - last_cuml_prob) * size
        last_cuml_prob = cuml_prob

    print("Expected flow size is: ", avg_flow_size)
    return avg_flow_size

def sample_src_dst(rng, use_TM = False):
    if use_TM:
        dst = rng.randint(0,num_nodes)
        # Col sums always 1, since TM is normalized by rows & cols in that order.
        src = rng.choice(list(range(num_nodes)), p = traffic_matrix[:,dst])
    else:
        src = rng.choice(list(range(num_nodes)), p = src_rack_probabilities)
        dst = rng.choice(list(range(num_nodes)), p = row_norm_prob_matrix[src, :])

    assert src != dst
    return src, dst

def sample_flow_size(flow_size_percentiles, rng):
    global flow_size_cdf

    perc_sample = rng.random()
    s = 0
    e = len(flow_size_percentiles)

    # Look for smallest percentile value greater than or equal to sampled percentile.
    while s < e:
        mid = int((s + e) // 2)
        if flow_size_percentiles[mid] > perc_sample:
            if (mid-1) < s or flow_size_percentiles[mid-1] < perc_sample:
                # found target percentile.
                val_sample = flow_size_cdf[flow_size_percentiles[mid]]
                return val_sample
            else:
                e = mid
        elif flow_size_percentiles[mid] < perc_sample:
            s = mid + 1

    assert mid >= 0 and mid < len(flow_size_percentiles)
    return flow_size_cdf[flow_size_percentiles[mid]]

def define_load(args):
    global prob_matrix

    # define load:
    linkrate = linkrate_Gbps * 1e9 / 8;             # bytes / second
    lambda_host_max = linkrate / avg_flow_size;     # flows / second (per host)
    lambda_host = loadfrac * lambda_host_max;       # flows / second for each host
    lambda_network = num_nodes * lambda_host;       # flows / second for entire network
    if args.skewed:
        # p_top_sender * total_rate <= linkrate
        # total_rate = linkrate / p_top_sender
        # currently, lambda = N * L * linkrate / avg_flow_size
        # so set lambda <- lambda / (N * p_top_sender)
        # lambda <= (N * linkrate / expected_flow_size) * ((1/N) / p_top_sender)
        # lambda <= (N * linkrate / expected_flow_size) * ((1/N) / p_top_receiver)
        row_sums = np.sum(prob_matrix, axis=1)
        hottest_senders = sorted(list(range(num_nodes)), key=lambda i: -row_sums[i])
        top_sender = hottest_senders[0]
        p_top_sender = row_sums[top_sender]
        print("Max sender is node", top_sender,"with prob", p_top_sender)
        print("hottest sender probs:",[row_sums[i] for i in hottest_senders[:20]])
        skew_send = (1/num_nodes) / p_top_sender
        print("Skew send = ", skew_send)

        col_sums = np.sum(prob_matrix, axis=0)
        hottest_recvers = sorted(list(range(num_nodes)), key=lambda i: -col_sums[i])
        top_recver = hottest_recvers[0]
        p_top_receiver = col_sums[top_recver]
        print("Max receiver is node", top_recver,"with prob", p_top_receiver)
        print("hottest recver probs:",[col_sums[i] for i in hottest_recvers[:20]])
        skew_recv = (1/num_nodes) / p_top_receiver
        print("Skew recv = ", skew_recv)

        skew_fraction = min(skew_send, skew_recv)
        print(f"Skewing load by {skew_fraction}")
        lambda_network_new = lambda_network * skew_fraction
        print(f"lambda {lambda_network}->{lambda_network_new}")
        lambda_network = lambda_network_new

    elif args.load_top_racks < 1:
        # Load top x% hot racks to the fullest. Rest loaded proportionally.
        # filter_tm gets TM for racks that are above the given quantile.
        print("Skew fractions for quantiles:")
        quantiles_to_plot = [0.3, 0.5, 0.7, 0.8, 0.9, 0.95]
        print(quantiles_to_plot)
        print(util.skew_fractions(prob_matrix, quantiles_to_plot))
        prob_p = util.skew_fractions(prob_matrix, [1-args.load_top_racks])[0]
        print(f"Top {args.load_top_racks * 100}% hot racks have traffic {prob_p}")
        skew_fraction = (2 * args.load_top_racks * \
                            (1 - args.load_top_racks)) / prob_p
        print(f"Skewing load by {skew_fraction}")
        lambda_network_new = lambda_network * skew_fraction
        print(f"lambda {lambda_network}->{lambda_network_new}")
        lambda_network = lambda_network_new
    return lambda_network

def gen_trace(thread_idx, start_time, end_time, filename, use_TM):
    rng = np.random.RandomState(346 + thread_idx)
    
    approx_num_flows = math.ceil((end_time-start_time)/mean_inter_flow_arrival_time)
    print(f"Thread {thread_idx} will gen ~{approx_num_flows} flows.", flush=True)
    # sources = np.zeros((approx_num_flows,),dtype=np.uint16)
    # dests = np.zeros((approx_num_flows,),dtype=np.uint16)
    # sizes = np.zeros((approx_num_flows,),dtype=np.uint32)
    # arrival_times = np.zeros((approx_num_flows,))

    crt_time=start_time
    idx = 0
    of = open(os.path.join(dirname, "traces", f"{filename}-{thread_idx}"),'w')
    while crt_time < end_time:
        # Get flow start times in seconds -- poisson sampling.
        inter_flow_arrival_time = float(rng.exponential(mean_inter_flow_arrival_time))

        crt_time += inter_flow_arrival_time
        if crt_time > end_time:
            break
        arrival_time = crt_time

        flow_size = sample_flow_size(flow_size_percentiles, rng)

        # sample src, dst
        src, dst = sample_src_dst(rng, use_TM=use_TM)

        # df.loc[idx] = [src, dst, flow_size, arrival_time]
        
        # if idx >= approx_num_flows:
        #     print(f"{thread_idx} reallocating memory")
        #     approx_num_flows *= 2
        #     sources_ = np.zeros_like(sources,shape=(approx_num_flows,))
        #     sources_[:idx] = sources
        #     sources = sources_
        #     dests_ = np.zeros_like(dests,shape=(approx_num_flows,))
        #     dests_[:idx] = dests
        #     dests = dests_
        #     sizes_ = np.zeros_like(sizes,shape=(approx_num_flows,))
        #     sizes_[:idx] = sizes
        #     sizes = sizes_
        #     arrival_times_ = np.zeros_like(arrival_times,shape=(approx_num_flows,))
        #     arrival_times_[:idx] = arrival_times
        #     arrival_times = arrival_times_

        # sources[idx] = src
        # dests[idx] = dst
        # sizes[idx] = flow_size
        # arrival_times[idx] = arrival_time

        if idx % 10000 == 0:
            print(f"Thread {thread_idx} generated {idx} flows. time left={end_time-crt_time}",flush=True)

        row = [idx, src, dst, flow_size, arrival_time]
        of.write(",".join([str(x) for x in row]) + "\n")

        idx += 1

    # df['src'] = sources[:idx]
    # df['dst'] = dests[:idx]
    # df['len'] = sizes[:idx]
    # df['t'] = arrival_times[:idx]

    of.close()
    print(thread_idx, idx, "flows", flush=True)
    
if __name__ == "__main__":
    
    args = parse_args()
    avg_flow_size = parse_flow_distribution()
    flow_size_percentiles = sorted(flow_size_cdf.keys())
    parse_structural_distribution(args.structure_filename, args.my_filename_prefix)

    lambda_network = define_load(args)
    mean_inter_flow_arrival_time = 1 / lambda_network
    # rng = np.random.RandomState(346)
    print("mean_inter_flow_arrival_time=",mean_inter_flow_arrival_time)

    skew_str = ''
    if args.load_top_racks < 1:
        skew_str = 'skewed'+str(args.load_top_racks)+'_'
    elif args.skewed:
        skew_str = 'skewed_'
    filename = f"{num_nodes}nodes_{linkrate_Gbps}Gbps_{total_time_s}s_" \
                f"{'' if args.use_TM else 'prob_'}" \
                f"{skew_str}{args.my_filename_prefix}"

    total_traffic = 0
    generated_traffic_matrix = np.zeros((num_nodes, num_nodes), dtype=np.int64)
    # generated_flow_size_count = defaultdict(int)
    # total_num_flows = 0
    # crt_time=0
    # flow_id = 0

    # of = open(os.path.join(dirname, "traces",filename+".txt"),'w')
    # while crt_time < total_time_s:
    #     # Get flow start times in seconds -- poisson sampling.
    #     inter_flow_arrival_time = float(rng.exponential(mean_inter_flow_arrival_time))

    #     crt_time += inter_flow_arrival_time
    #     if crt_time > total_time_s:
    #         break
    #     arrival_time = crt_time

    #     flow_size = sample_flow_size(flow_size_percentiles)
    #     generated_flow_size_count[flow_size] += 1
    #     total_num_flows += 1

    #     # sample src, dst
    #     src, dst = sample_src_dst(args.use_TM)
    #     generated_traffic_matrix[src, dst] += flow_size
    #     total_traffic += flow_size

    #     row = [flow_id, src, dst, flow_size, arrival_time]
    #     of.write(" ".join([str(x) for x in row]) + "\n")

    #     flow_id += 1

    # of.close()

    time_per_thread = total_time_s/args.num_workers
    threads = [None for _ in range(args.num_workers)]
    # dfs = []
    for thread_idx in range(args.num_workers):
        s = time_per_thread * thread_idx
        e = s + time_per_thread
        if thread_idx == args.num_workers-1:
            e = total_time_s
        # df = pd.DataFrame(columns=['src', 'dst', 'len','t'])
        # dfs.append(df)
        print("Starting thread", thread_idx, "with s=",s,'e=',e)
        threads[thread_idx] = mp.Process(target=gen_trace, args=(thread_idx, s, e, filename, args.use_TM))
        # threads[thread_idx] = threading.Thread(target=gen_trace, 
        #                                 args=(thread_idx, s, e, filename, args.use_TM))
        threads[thread_idx].start()

    for t in threads:
        t.join()

    df = pd.DataFrame(columns=['src', 'dst', 'len','t'])
    for thread_idx in range(args.num_workers):
        df_ = pd.read_csv(os.path.join(dirname,"traces", f"{filename}-{thread_idx}"),
                            names=['src', 'dst', 'len','t'])
        df = pd.concat([df, df_])
    df.reset_index(drop=True, inplace=True)
    df['src'] = df['src'].astype(int)
    df['dst'] = df['dst'].astype(int)
    df['len'] = df['len'].astype(int)
    df.to_csv(os.path.join(dirname, "traces",filename+".txt"), header=False)

    for index, row in df.iterrows():
        s = int(row['src'])
        d = int(row['dst'])
        generated_traffic_matrix[s,d] += row['len']
        total_traffic += row['len']

    # # Plot flow size distribution.
    flow_lengths = df['len']
    generated_flow_size_percentiles = [0.1,0.2,0.3,0.4,0.5,0.6,0.7,0.8,0.9,0.95,0.99,0.999]
    generated_flow_size_values = [flow_lengths.quantile(q) for q in generated_flow_size_percentiles]    
    # cuml_count = 0
    # for v in generated_flow_size_values:
    #     cuml_count += generated_flow_size_count[v]
    #     # This percentage of flows is <= this flow size.
    #     generated_flow_size_percentiles.append(cuml_count / total_num_flows)
    
    generated_flow_size_values = [g/1024 for g in generated_flow_size_values]
    print(generated_flow_size_values)
    print(generated_flow_size_percentiles)
    plt.plot(generated_flow_size_values, generated_flow_size_percentiles, 
                color='blue',linewidth=2.5)
    plt.xscale('log')
    plt.xlim(0.01, 1e6)
    plt.ylim(0,1)
    plt.yticks(np.arange(0, 1.1, 0.1))
    plt.ylabel("Cumulative Probability")
    plt.xlabel("Flow Size (KB)")
    plt.grid()
    plt.savefig(os.path.join(dirname, f"plots/generated_flow_sizes_{num_nodes}_"
                f"{cluster}_{linkrate_Gbps}Gbps_{total_time_s}s"
                f"{'' if args.use_TM else '_prob'}"
                f"{'_skewed'+str(args.load_top_racks) if args.load_top_racks < 1 else ''}.jpg"))
    plt.clf()

    # Plot generated TM.
    total_bytes_per_sec = total_traffic / total_time_s
    agg_link_rate = (total_bytes_per_sec * 8) / num_nodes
    print("Agg link rate:", agg_link_rate)
    sns.heatmap(generated_traffic_matrix, linewidth=0)
    plt.savefig(os.path.join(dirname, f"plots/generated_tm_{num_nodes}_{cluster}_"
                            f"{linkrate_Gbps}Gbps_{total_time_s}s"
                            f"{'' if args.use_TM else '_prob'}"
                            f"{'_skewed'+str(args.load_top_racks) if args.load_top_racks < 1 else ''}"
                            f"{args.my_filename_prefix}.jpg"))
