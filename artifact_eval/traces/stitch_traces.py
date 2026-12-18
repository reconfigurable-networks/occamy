import os
import sys

N = 4096
start_interval_idx = 1
end_interval_idx = 5        # inclusive
cluster = "B_Web"
trace_time_per_interval_s = 0.2
sim_time_per_interval_s = 0.1
orig_trace_time_per_interval_min = 10
dirname = "/home/ns624/fb_data_analysis"

if False:
    for i in range(num_intervals):
        os.system(f"/home/ns624/.conda/envs/basic/bin/python {dirname}/gen_trace_structured.py -n {N} -c {cluster} -t {trace_time_per_interval_s} --skewed --num-workers 16  \
        --structure-filename {dirname}/fb_data_cluster{cluster}/structure_{num_intervals}intervals_{orig_trace_time_per_interval_min}mins/{i} --my-filename-prefix \"{N}_{cluster}_{i}\"")

else:
    import pandas as pd

    filename_suffix = ".txt"
    col_names = ["src", "dst", "len", "t"]

    ms = 0.001
    stabilization_period_s = 0.1

    df = pd.DataFrame(columns=col_names)
    offset = 0

    for i in range(start_interval_idx, end_interval_idx+1):
        trace_time_per_interval_s = 0.2 if i == 1 else 0.1
        filename_prefix = f"{dirname}/traces/{N}nodes_345Gbps_{trace_time_per_interval_s}s_prob_skewed_{N}_{cluster}_"

        df_ = pd.read_csv(filename_prefix + str(i) + filename_suffix, sep=",", names = col_names)
        
        time_from_this_trace = sim_time_per_interval_s
        if i == start_interval_idx:
            time_from_this_trace += stabilization_period_s

        print("Trace from", offset, "to", offset + time_from_this_trace, "seconds from interval", i)

        # get all flows arriving before this time and apply an offset to the start times,
        # to get a trace that is time_from_this_trace seconds long.
        end = df_['t'].searchsorted(time_from_this_trace, side='right')
        print("End index is", end)
        df_ = df_.iloc[:end]
        if offset > 0:
            df_['t'] = df_['t'].apply(lambda t:  t+offset)

        df = pd.concat([df, df_])
        offset += time_from_this_trace

    df.reset_index(drop=True, inplace=True)
    df.to_csv(f"{dirname}/traces/{N}nodes_345Gbps_{offset}s_prob_skewed_{N}_{cluster}_concat.txt", header=False)

    # trace2 = pd.read_csv(filename_prefix + str(2) + filename_suffix, sep=",", names = col_names)
    # # print(trace2)

    # end1 = trace1['t'].searchsorted(sim_time_per_interval_s + stabilization_period_s, side='right')
    # print("end1=", end1)

    # end2 = trace2['t'].searchsorted(100*ms, side='right')
    # print("end2=", end2)

    # trace2 = trace2.iloc[:end2]
    # offset = 200*ms
    # trace2['t'] = trace2['t'].apply(lambda t:  t+offset)

    # df = pd.concat([trace1.iloc[:end1], trace2],ignore_index=True)
    # print(df)
    # df.reset_index(drop=True, inplace=True)
    # df.to_csv(filename_prefix + "concat.txt", header=False)