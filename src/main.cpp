#include <atomic>
#include <fstream>
#include <boost/program_options.hpp>
#include <boost/iostreams/stream.hpp>
#include <execution>
#include <algorithm>
#include <filesystem>
#include <cstdlib>
#include "sys/resource.h"

#include "global_vars.hpp"
#include "flow.hpp"
#include "node.hpp"
#include "controller.hpp"

using namespace std;
namespace po = boost::program_options;
std::ofstream recvd_frames_file;

int max_flows_read = INT_MAX;

bool *is_failed_node;

int init_input_output_files(po::variables_map &args){
    std::filesystem::path output_dir;
    if(!args.count("output")) {
        fprintf(stderr,"Warning: no output will be saved\n");
        logfile.open("/dev/null");
    } else {
        VERBOSE_LEVEL = args["verbose-level"].as<int>();
        output_dir = args["output"].as<string>();
        if (std::filesystem::exists(output_dir / "stats")) {
            fprintf(stderr,"Error: output directory appears to contain a completed run. Program will exit.\n");
            return -1;
        }

        std::filesystem::create_directories(output_dir);

        if(std::filesystem::exists(output_dir / "fct.csv")) {
            const std::time_t now = std::time(nullptr);
            std::filesystem::rename(output_dir / "fct.csv",
                    output_dir / ("fct.csv-"+boost::lexical_cast<std::string>(now)));
        }
        fct_csv.open(output_dir / "fct.csv");
        if(!fct_csv.is_open()) {
            fprintf(stderr,"Error: could not open file %s/fct.csv for writing\n", output_dir.c_str());
            exit(EXIT_FAILURE);
        }

        logfile.open(output_dir / "log");
        if(!logfile.is_open()) {
            fprintf(stderr,"Error: could not open file %s/log for writing\n", output_dir.c_str());
            exit(EXIT_FAILURE);
        }

        if(std::filesystem::exists(output_dir / "recvd_frames.csv")) {
            const std::time_t now = std::time(nullptr);
            std::filesystem::rename(output_dir / "recvd_frames.csv",
                            output_dir / ("recvd_frames.csv-"+boost::lexical_cast<std::string>(now)));
        }
        recvd_frames_file.open(output_dir / "recvd_frames.csv");
    }

    trace.open(args["input"].as<string>());
    if (!trace.is_open()) {
        fprintf(stderr, "Error: could not open file %s\n", args["input"].as<string>().c_str());
        exit(EXIT_FAILURE);
    }

    return 0;
}

void read_incoming_flows(int tick, std::vector<Node*> &nodes){
    static int last_flow_start_tick = 0;

    string line;
    static int num_flows_read = 0;
    while(trace.is_open() && trace.peek() != EOF && last_flow_start_tick <= tick 
            && num_flows_read < max_flows_read){
        getline(trace, line);
        stringstream ss(line);

        Flow flow;

        ss >> flow.flow_id;
        if(ss.peek() == ',') ss.ignore();
        ss >> flow.src_ip;
        if(ss.peek() == ',') ss.ignore();
        ss >> flow.dst_ip;
        if(ss.peek() == ',') ss.ignore();

        if (is_failed_node[flow.src_ip] || is_failed_node[flow.dst_ip]) continue;

        int flow_length; ss >> flow_length;
        flow.size_bytes = flow_length;
        flow.num_frames = (flow_length + PAYLOAD_LENGTH - 1) / PAYLOAD_LENGTH;
        flow.remaining_frames = flow.num_frames;
        flow.frames_to_schedule = flow.num_frames;
        if(ss.peek() == ',') ss.ignore();

        double start_time; ss >> start_time;
        flow.start_tick = (start_time/LOAD_FACTOR) / SLOT_LENGTH_INCL_GB;

        assert(flow.start_tick >= 0);
        last_flow_start_tick = flow.start_tick;

        nodes[flow.src_ip]->add_send_flow(flow);
        nodes[flow.dst_ip]->add_recv_flow(flow);
        num_flows_read++;
    }
    if(trace.peek() == EOF) trace.close();
}

void close_output_files(){
    if (fct_csv.is_open()) fct_csv.close();
    if (logfile.is_open()) logfile.close();
    if (recvd_frames_file.is_open()) recvd_frames_file.close();
}

void init_cc_params(po::variables_map &args){
    // Parse congestion control protocol.
    string cc_strat = args["cc-strategy"].as<string>();
    if (cc_strat == "HBH"){
        USE_HBH = true;
        USE_NDP = false;
        LOCAL_FLOWS_MAX_QUEUE_LEN = args["hbh-pause-local-flows-queue-len"].as<int>();
        MAX_PENDING_CELLS_PER_LOCAL_FLOW  = args["hbh-max-scheduled-cells-per-local-flow"].as<int>();
        MAX_TOKENS_PER_BUCKET = args["hbh-max-tokens-per-bucket"].as<int>();
        if (logfile.is_open()) {
            logfile << "Using HBH transport.";
            logfile << "Max tokens sent per cell = " 
                    << MAX_TOKENS_PER_PACKET << std::endl;
            logfile << "Max base tokens per bucket = "
                    << MAX_TOKENS_PER_BUCKET << std::endl;
            logfile << "Stop injecting local flows at queue len = " 
                    << LOCAL_FLOWS_MAX_QUEUE_LEN << std::endl;
            logfile << "Max cells to schedule per local flow = " 
                    << MAX_PENDING_CELLS_PER_LOCAL_FLOW << std::endl;
            logfile << std::endl;
        }
    } else if (cc_strat == "NDP"){
        USE_HBH = false;
        USE_NDP = true;

        // Number of cells requested each time the receiver sends a PULL to the sender.
        NDP_CELLS_PER_PULL = 10;

        // For receiver-driven transport, how quickly the receiver should
        // request flow (with PULL and NACK messages) as a fraction of line rate.
        NDP_TARGET_BW_FACTOR = 1;

        // Maximum queue length before packet trimming. If enqueueing a cell 
        // would cause a queue to exceed this length, the cell is trimmed and
        // a DROP message is sent to the destination instead. 
        // Note that this length only applies to cell queues, not to 
        // receiver-driven control messages which use separate unbounded queues.
        // Based on Shale workloads.
        NDP_MAX_QUEUE_LENGTH = args["ndp-max-queue-length"].as<int>();

        if (logfile.is_open()) {
            logfile << "Using receiver-driven transport with parameters:\n";
            logfile << "   cells-per-pull = " << NDP_CELLS_PER_PULL << std::endl;
            logfile << "   target-bw-fraction = " << NDP_TARGET_BW_FACTOR << std::endl;
            logfile << "   max-queue-length = " << NDP_MAX_QUEUE_LENGTH << std::endl;
        }
        
    } else {
        assert(cc_strat == "NONE");
        USE_HBH = false;
        USE_NDP = false;
    }
}

void parse_global_args(po::variables_map &args){
    PAYLOAD_LENGTH = args["payload-length"].as<int>();
    SLOT_LENGTH_INCL_GB = args["slot-length"].as<double>();
    LOAD_FACTOR = args["load-factor-adjust"].as<double>();
    BASE_CLIQUE_SIZE = args["base-clique-size"].as<int>();
    NUM_BASE_CLIQUES = NUM_NODES / BASE_CLIQUE_SIZE;
    CELLS_PER_TIMESLOT = args["cells-per-timeslot"].as<int>();
    double prop_delay_seconds = args["propagation-delay"].as<double>();
    if(prop_delay_seconds < 0) {
        fprintf(stderr,"Warning: provided propagation delay was negative, using 0 instead\n");
        prop_delay_seconds = 0;
    }
    PROP_DELAY_TS = ceil(prop_delay_seconds / SLOT_LENGTH_INCL_GB);
    if (logfile.is_open()){
        logfile << "Propagation delay (time slots) = " << PROP_DELAY_TS << endl;
    }
    TOTAL_FSR = args["fair-sending-rate"].as<double>();
    if (TOTAL_FSR > 0){
        fprintf(stderr, "Using FSR!\n");
        USE_FSR = true;
    }
    max_flows_read = args["max-flows-read"].as<int>();
}

void log_queuing(int tick, std::string output_dir, vector<Node*> &nodes){    
    std::ofstream buffer_occ_file;
    buffer_occ_file.open(output_dir + ("/buffer-occupancy-"+std::to_string(tick)+".csv"));
    for (auto node : nodes) {
        node->record_current_queue_lengths(buffer_occ_file);
    }
    buffer_occ_file.close();

    // std::ofstream queue_len_file;
    // queue_len_file.open(output_dir + ("/queue-len-"+std::to_string(tick)+".csv"));
    std::ofstream local_flows_file;
    local_flows_file.open(output_dir + ("/local-flows-"+std::to_string(tick)+".csv"));
    for (auto node : nodes) {
        node->record_pending_local_flows(local_flows_file);
        // node->record_curr_enqueued_frames_per_link(queue_len_file);
    }
    local_flows_file.close();
    // queue_len_file.close();

}

int main(int argc, const char *argv[]) {

    srand(5678);

    // TODO: Structure this.
    po::options_description desc{"Options"};
    desc.add_options()
      ("help,h", "Show this help")
      ("num-nodes,n", po::value<int>(), "Total number of nodes to simulate")
      ("input,i", po::value<string>(), "Filename of test case (required)")
      ("base-clique-size,b", po::value<int>()->required(), "Size of base cliques.")
      ("topology-filename,g", po::value<string>()->required(), "Topology filename")
      ("topology-updates-filename", po::value<string>()->default_value(""), "Filename with paths to subsequent topologies and when to update them.")
      ("output,o", po::value<string>(), "Output directory")
      ("load-factor-adjust,L", po::value<double>()->default_value(1), "Value by which to divide flow start times (thus adjusting load)")
      ("slot-length,s", po::value<double>()->default_value(5.632e-9), "Timeslot length in seconds")
      ("payload-length,p", po::value<int>()->default_value(52), "Payload length (Cell Size) in bytes")
      ("propagation-delay,d", po::value<double>()->default_value(0), "Propagation delay in seconds")
      ("max-ticks,t", po::value<int>()->default_value(0), "Maximum number of timeslots to simulate. 0 = unlimited")
      ("max-flows-read", po::value<int>()->default_value(INT_MAX), "Maximum number of flows to read from the input file.")
      ("num-failed-nodes,F", po::value<int>()->default_value(0), "Number of failed nodes to simulate. Note: workload must not use node IDs above n-F (i.e. failed nodes must not be included in the workload)")
      ("fair-sending-rate,R", po::value<double>()->default_value(0), "Have nodes telepathically limit sending rate in case of incast. 0 = disabled")
      ("verbose-level,v", po::value<int>()->default_value(0), "Verbosity levefor logging.")
      ("cc-strategy",po::value<string>()->default_value("NONE"),"Congestion control protocol to use. Options are: NONE, HBH, NDP")
      ("hbh-pause-local-flows-queue-len", po::value<int>()->default_value(50), "For HBH. When all queues are greater than this length, stop injecting new flows.")
      ("hbh-max-scheduled-cells-per-local-flow", po::value<int>()->default_value(10), "For HBH. Max number of cells to schedule for an local flow at once.")
      ("hbh-max-tokens-per-bucket", po::value<int>()->default_value(2), "For HBH. Max base number of tokens per bucket. Will be multiplied by BW skew.")
      ("ndp-max-queue-length",po::value<int>()->default_value(100), "Max length of any individual queue, when enforced by NDP.")
      ("single-link-inter-cluster,c", po::bool_switch(&SINGLE_LINK_INTER))
      ("cells-per-timeslot", po::value<int>()->default_value(1), "Number of cells sent per time slot. Mainly to improve efficiency for large (us) timeslots")
    ;

    po::variables_map args;
    po::store(parse_command_line(argc, argv, desc), args);
    po::notify(args);

    NUM_NODES = args["num-nodes"].as<int>();
    parse_global_args(args);
    if (init_input_output_files(args) != 0) return -1;

    if (logfile.is_open()){
        for (int i = 0; i < argc; ++i) logfile << argv[i] << " ";
            logfile << std::endl;
    }

    vector<Node*> nodes;
    nodes.resize(NUM_NODES);
    for (int idx = 0; idx < NUM_NODES; idx++){
        nodes[idx] = new Node(idx);
    }

    recvd_traffic_matrix.resize(NUM_NODES);
    for (int src = 0; src < NUM_NODES; src++){
        recvd_traffic_matrix[src].resize(NUM_NODES);
        for (int dst = 0; dst < NUM_NODES; dst++){
            recvd_traffic_matrix[src][dst] = 0;
        }
    }
    
    init_cc_params(args);
    Controller controller(NUM_NODES);
    controller.init_topology(args["topology-filename"].as<string>(), nodes);

    is_failed_node = new bool[NUM_NODES]();
    memset(is_failed_node, false, NUM_NODES * sizeof(bool));
    int num_failed_nodes = args["num-failed-nodes"].as<int>();
    controller.fail_n_nodes(num_failed_nodes);

    // Defining two timestamps for a topology update: tick_for_next_update is the time
    // at which a controller "decides" a new topology for the network, and sends out an 
    // update notification to all nodes. Upon receiving this notification, nodes evaluate
    // whether any queues need to be drained for the update, and how long this would take. 
    // tick_for_ongoing_update is the time when all required drain ops should be complete,
    // and at this time controller sends "update" command and all nodes instantaneously 
    // migrate to the new set of clusters, schedule.
    int tick_for_next_update = -1;
    int tick_for_ongoing_update = -1;
    string update_filename = args["topology-updates-filename"].as<string>();
    if (update_filename.length()){
        controller.read_topology_updates(update_filename);
    }

    int max_ticks = args["max-ticks"].as<int>();
    // To make sure that nodes receive max_ticks times.
    max_ticks += PROP_DELAY_TS;
    std::string output_dir = args["output"].as<string>();
    int tick;
    for (tick = 0; tick < max_ticks; tick++){    
        if (VERBOSE_LEVEL >= 2 || (tick_for_ongoing_update != -1)) {
            fprintf(stderr, "------ Time Slot %d %s------\n", tick, 
                (tick_for_ongoing_update != -1) ? "(DRAIN MODE)" : "");
        }

        if (tick == tick_for_next_update){
            if (logfile.is_open()){
                logfile << "SENDING UPDATE NOTIFICATION AT TICK " << tick << "!!\n";
            }
            fprintf(stderr, "SENDING UPDATE NOTIFICATION AT TICK %d!\n", tick);
            tick_for_ongoing_update = controller.send_update_and_recv_acks(tick);
            fprintf(stderr, "Will update toplogy at time %d\n", tick_for_ongoing_update);
        }
        if (tick == tick_for_ongoing_update){
            if (logfile.is_open()){
                logfile << "UPDATING TOPOLOGY AT TICK " << tick << "!!\n";
            }
            fprintf(stderr, "UPDATING TOPOLOGY AT TICK %d!\n", tick);
            controller.update_schedule(tick);
            controller.complete_schedule_update();
            tick_for_next_update = -1;
            tick_for_ongoing_update = -1;
        }

        read_incoming_flows(tick, nodes);

        // if (USE_FSR) {
        //     std::for_each(std::execution::par, std::begin(nodes), std::end(nodes), [=](auto&& node) {
        //         node->adjust_flow_credit(send_tick);
        //     });
        // }

        for(int cell = 0; cell < CELLS_PER_TIMESLOT; cell++){
            std::for_each(std::execution::par, 
                std::begin(nodes), std::end(nodes), [=](auto&& node) {
                    node->decide_packet_to_send(tick); 
                    node->send_packet(tick);
                    node->send_ctrl_packet(tick);
            });

            std::for_each(std::execution::par, 
                std::begin(nodes), std::end(nodes), [=](auto&& node) {
                    node->receive_packet(tick);
                    node->receive_ctrl_packet(tick);
                    node->process_received_packet(tick); 
            });
        }

        for (auto &node: nodes){
            node->increment_send_tick(tick);
        }
        
        if(tick % 10000 == 0) {
            if (logfile.is_open()) {
                logfile << "Completed tick " << tick << std::endl;
            }
        }
        
        if((tick % 1000000 == 0 || tick == (max_ticks-1))) {
            if (recvd_frames_file.is_open()) recvd_frames_file << tick << "," << total_frames_recvd << std::endl;
            log_queuing(tick, output_dir, nodes);
        }

        // Search for upcoming updates.
        if (tick_for_next_update == -1){
            double next_update_time_s = controller.get_next_update_time();
            if (next_update_time_s != -1){
                tick_for_next_update = ceil(next_update_time_s / SLOT_LENGTH_INCL_GB);
                assert (tick_for_next_update > tick);
            }
        }
        if (tick_for_next_update > 0 && tick_for_next_update == tick+1){
            fprintf(stderr, "PROPAGATING UPDATE SCHEDULED FOR TICK %d\n", tick_for_next_update);
            if (logfile.is_open()) logfile << "Next update tick = " << tick_for_next_update << endl;
                controller.propagate_next_update_to_nodes();
        }
    }


    std::ofstream recvd_traffic_file;
    recvd_traffic_file.open(output_dir + ("/recvd-TM.csv"));
    for (int src = 0; src < NUM_NODES; src++){
        for (int dst = 0; dst < NUM_NODES; dst++){
            recvd_traffic_file << recvd_traffic_matrix[src][dst] << ",";
        }
        recvd_traffic_file << endl;
    }
    recvd_traffic_file.close();

    // Final logging
    std::ofstream max_queue_len_file;
    max_queue_len_file.open(output_dir + ("/max-queue-len.csv"));
    std::ofstream incomplete_flows_file;
    incomplete_flows_file.open(output_dir + ("/incomplete-flows.csv"));
    std::ofstream wasted_slots_file;
    wasted_slots_file.open(output_dir + ("/wasted-slots.csv"));
    for (auto node : nodes) {
        // TODO: fix this stat for cluster update case.
        // node->record_max_enqueued_frames_per_link(max_queue_len_file);
        node->record_incomplete_flows(incomplete_flows_file, tick);
        node->record_wasted_slots(wasted_slots_file);
    }

    max_queue_len_file.close();
    close_output_files();
}