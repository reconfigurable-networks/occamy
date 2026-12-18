import Vector::*;
import FIFO::*;
import FIFOF::*;
import ClientServer::*;
import SpecialFIFOs::*;
import BRAM::*;
import GetPut::*;
import DefaultValue::*;
import Clocks::*;

import Params::*;
import ShaleUtil::*;
import SchedulerTypes::*;
import RingBufferTypes::*;
import RingBuffer::*;
import CellGenerator::*;
import Mac::*;
import PIEOQueue::*;

`include "ConnectalProjectConfig.bsv"

// Forward buffer compiled as its own module, so bsc elaborates it once instead of inlining
// NUM_OF_ALTERA_PORTS * NUM_OF_SERVERS * NUM_TOKEN_BUCKETS copies. This only changes how the
// design is compiled (6 min instead of 25 min at 6 nodes); simulation output is unchanged.
// clear() is never called on the forward buffers, so it is a no-op here; passing it through
// makes bsc reject the boundary (G0095: clear -> read_req -> write_req -> clear rule path).
(* synthesize *)
module mkFwdRingBufferCC(RingBuffer#(ReadReqType, ReadResType, WriteReqType));
    RingBuffer#(ReadReqType, ReadResType, WriteReqType) rb <- mkRingBuffer(valueof(FWD_BUFFER_SIZE)*2, valueof(CELL_SIZE));
    interface read_request = rb.read_request;
    interface write_request = rb.write_request;
    interface read_response = rb.read_response;
    method Bool empty();
        return rb.empty;
    endmethod
    method Bool full();
        return rb.full;
    endmethod
    method Action clear();
        noAction;
    endmethod
    method Bit#(64) elements();
        return rb.elements;
    endmethod
endmodule

interface Scheduler;
    // Responses to stats request?
	interface Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64)))
        time_slots_res;
	interface Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64)))
        received_host_pkt_res;
	interface Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64)))
        received_wrong_dst_pkt_res;
	interface Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64)))
        latency_res;
    interface Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64)))
        max_fwd_buffer_length_res;

    // // Stats
    method Action timeSlotsCount();
	method Action receivedHostPktCount();
	method Action receivedWrongDstPktCount();
    method Action latency();
    method Action max_fwd_buffer_length();

    method Action start(ServerIndex first_host_index, Bit#(8) t);
    method Action stop();
endinterface

module mkScheduler#(Mac mac, Vector#(NUM_OF_ALTERA_PORTS, CellGenerator) cell_generator,
                Clock pcieClock, Reset pcieReset) (Scheduler);

    Bool verbose = True;

    Clock defaultClock <- exposeCurrentClock();
    Reset defaultReset <- exposeCurrentReset();

    Reg#(Bit#(8)) timeslot_len <- mkReg(0);

    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1))) start_flag <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1))) running <- replicateM(mkReg(0));

    // Clock for stats.
    Reg#(Bit#(64)) current_time <- mkReg(0);
    rule clk;
        current_time <= current_time + 1;
    endrule

    /*------------------------------------------------------------------------------*/

                                /* Init Path */
            /* Takes 1 cycles to set coordinates + schedulte table. */

    /*------------------------------------------------------------------------------*/

    // New global topology for Occamy
    // Occamy divides all nodes into k clusters, each cluster has N/k nodes
    // Create a two dimensional array, where the first index is the cluster number, and the second index is the node number within that cluster
    Vector#(NUM_OF_CLUSTERS,
        Vector#(CLUSTER_SIZE, Reg#(ServerIndex))) 
            global_top <- replicateM( replicateM( mkReg(defaultValue) ));

    // Provide mapping from node ID to cluster ID and node ID within cluster.
    Vector#(NUM_OF_SERVERS, Reg#(ServerIndex)) node_cluster_map <- replicateM(mkReg(0));
    Vector#(NUM_OF_SERVERS, Reg#(ServerIndex)) node_id_map <- replicateM(mkReg(0));

    // Node ID for each port.
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex)) host_index
        <- replicateM(mkReg(maxBound));

    // The schedule is a 3D matrix, indexed by host_idx, phase, slot_within_phase.
    // The table need only contain schedules for the nodes on this device.
	Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_PHASES, Vector#(PHASE_SIZE, Reg#(ServerIndex))))
        schedule_table <- replicateM(replicateM(replicateM(mkReg(0))));

    // Create global schedule with length GLOBAL_SCHED_LENGTH
    Vector#(NUM_OF_CLUSTERS,
        Vector#(GLOBAL_SCHED_LENGTH, Reg#(ServerIndex))) 
            global_schedule <- replicateM( replicateM( mkReg(defaultValue) ));

    // Create NUM_OF_CLUSTERS local schedules, one for each cluster
    Vector#(NUM_OF_SERVERS,
        Vector#(LOCAL_SCHED_LENGTH, Reg#(ServerIndex))) 
            local_schedule <- replicateM( replicateM( mkReg(defaultValue) ));

    // For Tx. Destination node of the next local flow we will send out, when there's an opportunity.
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex)) 
        next_local_flow_idx <- replicateM(mkReg(0));

    // Once on receiving start signal (and therefor host_index), set coordinates and load schedule into table for each port.
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1))) is_schedule_set <- replicateM(mkReg(0));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, FIFO#(RecvdTokens))) update_tokens_fifo <- replicateM(replicateM(mkFIFO)); 

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Vector#(NUM_TOKEN_BUCKETS, Reg#(Bit#(TOKEN_COUNT_SIZE))))) 
        tkn_count <- replicateM(replicateM(replicateM(mkReg(fromInteger(valueof(MAX_TOKENS_PER_BUCKET))))));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Reg#(Bit#(1)))) pieo_init_done <- replicateM(replicateM(mkReg(0)));

    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(BUCKET_IDX_BITS)))
        tx_fwd_buffer_idx <- replicateM(mkReg(0));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, FIFO#(Bit#(BUCKET_IDX_BITS))))
        pending_token <- replicateM(replicateM(mkSizedFIFO(5)));

    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(BUCKET_IDX_BITS))) 
        token_to_send <- replicateM(mkReg(fromInteger(valueof(FINAL_DST_BUCKET_IDX))));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(BUCKET_IDX_BITS))) 
        token_to_send_2 <- replicateM(mkReg(fromInteger(valueof(FINAL_DST_BUCKET_IDX))));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Reg#(Bit#(3)))) num_fwd_cells <- replicateM(replicateM(mkReg(0)));

    // Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Reg#(Bit#(16)))) num_cells_generated <- replicateM(replicateM(mkReg(0)));

    // Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(16))) num_cells_generated_min <- replicateM(mkReg(0));

    // function Vector#(6, t) vec6(t a0, t a1, t a2, t a3, t a4, t a5);
    //     Vector#(6, t) v;
    //     v[0]=a0; v[1]=a1; v[2]=a2; v[3]=a3; v[4]=a4; v[5]=a5;
    //     return v;
    // endfunction

    // Vector#(NUM_OF_SERVERS, PIEOQueue) row0 <- replicateM(mkPIEOQueue(1));
    // Vector#(NUM_OF_SERVERS, PIEOQueue) row1 <- replicateM(mkPIEOQueue(0));
    // Vector#(NUM_OF_SERVERS, PIEOQueue) row2 <- replicateM(mkPIEOQueue(0));
    // Vector#(NUM_OF_SERVERS, PIEOQueue) row3 <- replicateM(mkPIEOQueue(0));
    // Vector#(NUM_OF_SERVERS, PIEOQueue) row4 <- replicateM(mkPIEOQueue(0));
    // Vector#(NUM_OF_SERVERS, PIEOQueue) row5 <- replicateM(mkPIEOQueue(0));

    // let fwd_pieo = vec6(row0,row1,row2,row3,row4,row5);

    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        rule populate_schedule_table (start_flag[i] == 1 && is_schedule_set[i] == 0);
            // Init round robin for local flows to send.
            next_local_flow_idx[i] <= fromInteger((i + 1) % valueof(NUM_OF_SERVERS));

            is_schedule_set[i] <= 1;
            host_index[i] <= fromInteger(i);
            
            // State is initialized, so now this port may run rx / tx / reconfig.
            $display("[SCHED %d] Init finished at abs time %d, cell size is %d, number of phases is %d", host_index[i], current_time, valueof(CELL_SIZE), valueof(NUM_OF_PHASES));
        endrule
    end

    // Initialize global_top, node_cluster_map, node_id_map.
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1))) is_global_top_set <- replicateM(mkReg(0));
    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        rule set_global_top (is_global_top_set[i] == 0 && is_schedule_set[i] == 1);
            Bit#(8) c   = truncate(host_index[i] / fromInteger(valueof(CLUSTER_SIZE)));
            Bit#(8) idx = truncate(host_index[i] % fromInteger(valueof(CLUSTER_SIZE)));
            node_cluster_map[i] <= extend(c);
            node_id_map[i]      <= extend(idx);
            global_top[c][idx]  <= host_index[i];

            is_global_top_set[i] <= 1;
            $display("[SCHED %d] Global topology init finished at abs time %d", host_index[i], current_time);
        endrule
    end

    // Initialize the global schedule for each cluster.
    Vector#(NUM_OF_CLUSTERS, Reg#(Bit#(1))) is_global_sched_set <- replicateM(mkReg(0));
    for (Integer i = 0; i < valueof(NUM_OF_CLUSTERS); i = i + 1)
    begin
        rule set_global_sched (is_global_sched_set[i] == 0 && is_global_top_set[i] == 1);
            // TODO: This is a placeholder for intializing the global schedule based on user input
            global_schedule[i][0] <= fromInteger(i);
            global_schedule[i][1] <= fromInteger(i);
            global_schedule[i][2] <= fromInteger((i+1) % valueof(NUM_OF_CLUSTERS));

            is_global_sched_set[i] <= 1;
            
            $display("[SCHED %d] Global schedule init finished at abs time %d", host_index[i], current_time);
        endrule
    end

    // Initialize the local schedule for each node
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1))) is_local_sched_set <- replicateM(mkReg(0));
    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        rule set_local_sched (is_local_sched_set[i] == 0 && is_global_top_set[i] == 1 && is_global_sched_set[i / fromInteger(valueof(CLUSTER_SIZE))] == 1);
            ServerIndex curr_id = node_id_map[host_index[i]];
            ServerIndex curr_cluster = node_cluster_map[host_index[i]];
            for (Integer j = 0; j < valueof(CLUSTER_SIZE) - 1; j = j + 1)
            begin
                ServerIndex curr_neigh_idx = (curr_id + fromInteger(j) + 1) % (fromInteger(valueof(CLUSTER_SIZE)));
                ServerIndex curr_neigh = global_top[curr_cluster][curr_neigh_idx];
                local_schedule[host_index[i]][j] <= curr_neigh;
            end

            is_local_sched_set[i] <= 1;
            $display("[SCHED %d] Local schedule init finished at abs time %d", host_index[i], current_time);

            running[i] <= 1;
        endrule
    end

    /* ---------------- Stats ----------------- */
	Vector#(NUM_OF_ALTERA_PORTS, SyncFIFOIfc#(Bit#(64))) time_slots_fifo
	        <- replicateM(mkSyncFIFO(1, defaultClock, defaultReset, pcieClock));
	Vector#(NUM_OF_ALTERA_PORTS, SyncFIFOIfc#(Bit#(64))) received_host_pkt_fifo
	        <- replicateM(mkSyncFIFO(1, defaultClock, defaultReset, pcieClock));
	Vector#(NUM_OF_ALTERA_PORTS, SyncFIFOIfc#(Bit#(64))) received_wrong_dst_pkt_fifo
	        <- replicateM(mkSyncFIFO(1, defaultClock, defaultReset, pcieClock));
	Vector#(NUM_OF_ALTERA_PORTS, SyncFIFOIfc#(Bit#(64))) latency_fifo
	        <- replicateM(mkSyncFIFO(1, defaultClock, defaultReset, pcieClock));
    Vector#(NUM_OF_ALTERA_PORTS, SyncFIFOIfc#(Bit#(64))) buffer_length_fifo
	        <- replicateM(mkSyncFIFO(1, defaultClock, defaultReset, pcieClock));
	Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64))) num_of_time_slots_used_reg
        <- replicateM(mkReg(0));
	Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        num_of_host_pkt_received_reg <- replicateM(mkReg(0));
	Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        num_of_wrong_dst_pkt_received_reg <- replicateM(mkReg(0));
	Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        latency_reg <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        max_fwd_buffer_length_reg <- replicateM(mkReg(0));

/*------------------------------------------------------------------------------*/

                                /* Reconfigure Path */
            /* 1 cycle to reconfigure, executes every timeslot_len cycles */

/*------------------------------------------------------------------------------*/

    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(8)))
        clock_within_timeslot <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Coordinate))
        current_timeslot <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Phase))
        current_phase <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        current_epoch <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        current_local_ptr <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(64)))
        current_global_ptr <- replicateM(mkReg(0));

    // Tx neighbor.
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex))
        current_neighbor <- replicateM(mkReg(maxBound));

    // Signal FIFO to trigger choice of cell to send.
    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, FIFO#(void)))
        choose_buffer_to_send_from_fifo <- replicateM(replicateM(mkSizedFIFO(6)));
    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, FIFO#(PIEOElement)))
        choose_buffer_to_send_from_2_fifo <- replicateM(replicateM(mkSizedFIFO(6)));

    // Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, FIFO#(PIEOElement))) add_pending_fwd_flow <- replicateM(replicateM(mkFIFO));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Vector#(NUM_TOKEN_BUCKETS, FIFO#(PIEOElement)))) add_pending_fwd_flow <- replicateM(replicateM(replicateM(mkFIFO)));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Vector#(NUM_TOKEN_BUCKETS, FIFOF#(PIEOElement)))) fwd_pieo_sub <- replicateM(replicateM(replicateM(mkSizedFIFOF(8))));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Vector#(NUM_TOKEN_BUCKETS, FIFOF#(Bit#(64))))) fwd_pieo_sub_time <- replicateM(replicateM(replicateM(mkSizedFIFOF(8))));

    // for(Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    // begin
    //     for (Integer j = 0; j < valueof(NUM_OF_SERVERS); j = j + 1)
    //         begin
    //         rule test_pieo_prep (pieo_init_done[i][j] == 0);
    //             pieo_init_done[i][j] <= 1;
    //             fwd_pieo[i][j].reset_queue();
    //             $display("pieo reset method called for %d, %d", i, j);
    //         endrule
    //     end
    // end

    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        
        // Here, clock_within_timeslot counts cycles up to the timeslot length, repeatedly. At the start of
        // each time slot, it updates the neighbor acc to the schedule, and enqueues a signal to choose 
        // the tx cell for the time slot. At the end of a timeslot, it increments the time slot and optionally 
        // the phase & epoch.
        // TODO: In Shoal, the timeslot is incremented when the clock is 0, and the neighbor is also reset.
        // But because the new timeslot will reflect in the next clock cycle, it correctly sets neighbor for
        // current timeslot. BUT if the time_slot value is used by other rules (it isn't currently), 
        // this will be +1 of the current time slot? 
        (* fire_when_enabled *)
        rule set_current_timeslot (running[i] == 1 && is_local_sched_set[i] == 1);
            // $display("[SCHED %d] set_current_timeslot at time %d", i, current_time);
            if (clock_within_timeslot[i] == 0)        // new timeslot
                begin
                    ServerIndex d = fromInteger(0);

                    num_of_time_slots_used_reg[i] <= num_of_time_slots_used_reg[i] + 1;

                    ServerIndex curr_cluster = node_cluster_map[host_index[i]];
                    if (global_schedule[curr_cluster][current_global_ptr[i]] == curr_cluster)
                    begin
                        d = local_schedule[host_index[i]][current_local_ptr[i]];
                        current_neighbor[i] <= d;
                        current_local_ptr[i] <= (current_local_ptr[i] + 1) % fromInteger(valueof(CLUSTER_SIZE) - 1);
                    end
                    else
                    begin
                        ServerIndex tgt_cluster = global_schedule[curr_cluster][current_global_ptr[i]];
                        ServerIndex curr_node_id = node_id_map[host_index[i]];
                        d = global_top[tgt_cluster][curr_node_id];
                        current_neighbor[i] <= d;
                    end

                    if (verbose)
                        $display("[SCHED %d] New time slot at scheduler time %d. Set current_neighbor = %d, current_global_ptr is %d, current_local_ptr is %d",
                            i, current_time, d, current_global_ptr[i], current_local_ptr[i]);

                    // Choose whether to send local or remote cells in this timeslot.
                    choose_buffer_to_send_from_fifo[i][d].enq(?);
                end
            if (clock_within_timeslot[i] == timeslot_len - 1) // last cycle of timeslot
            begin
                clock_within_timeslot[i] <= 0;
                current_global_ptr[i] <= (current_global_ptr[i] + 1) % fromInteger(valueof(GLOBAL_SCHED_LENGTH));
            end
            else // in the middle of a timeslot
                clock_within_timeslot[i] <= clock_within_timeslot[i] + 1;
        endrule
    end

    /*------------------------------------------------------------------------------*/

                                /* Tx Path */

    /*------------------------------------------------------------------------------*/

    // BRAM to store cells to forward.
    // Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS,
    //     RingBuffer#(ReadReqType, ReadResType, WriteReqType)))
    //         fwd_buffer <- replicateM(replicateM
    //             (mkRingBuffer(valueof(FWD_BUFFER_SIZE)*2, valueof(CELL_SIZE))));

    Vector#(NUM_OF_ALTERA_PORTS, Vector#(NUM_OF_SERVERS, Vector#(NUM_TOKEN_BUCKETS,
        RingBuffer#(ReadReqType, ReadResType, WriteReqType))))
            fwd_buffer_cc <- replicateM(replicateM(replicateM
                (mkFwdRingBufferCC)));

    // State to determine next cell to send.
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(BufType))
        buffer_to_send_from <- replicateM(mkReg(HOST));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex))
        host_flow_to_send <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, FIFO#(ReadResType))
        cell_to_send_fifo <- replicateM(mkSizedFIFO(2));
    
    // Header for outgoing cells. 
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(HEADER_SIZE)))
        curr_header <- replicateM(mkReg(0));

    // Tx rules for each port.
    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        // Tx rules for each destination node. At most one req_*_cell rule gets fired per timeslot,
        // depending on buffer_to_send_from type. These rules only get fired on the third clock cycle
        // of each timeslot. It is obvious that these should only fire on a single clock cycle of the timeslot.
        // This is the 3nd cycle because set_current_timeslot and choose_buffer_to_send_from take 1 cycle each to execute.
        // TODO: Check whether bluespec "rules" execute in a single clock cycle? (BSV ref 6.2.2)
        // TODO: Why not just have signal FIFOs to fire these rules, instead of checking clock_within_timeslot ??
        for (Integer j = 0; j < valueof(NUM_OF_SERVERS); j = j + 1)
        begin
            // Get local cells for next local flow to send.
            rule request_local_cell (running[i] == 1 && clock_within_timeslot[i] == 18
                            && buffer_to_send_from[i] == HOST
                            && host_flow_to_send[i] == fromInteger(j));   
                ReadResType new_cell = defaultValue;
                new_cell.data.sop = 1;
                new_cell.data.eop = 1;

                Header h = defaultValue;
                h.src_ip = fromInteger(i);
                h.dst_ip = fromInteger(j);
                h.token1 = fromInteger(valueof(FINAL_DST_BUCKET_IDX));
                h.token2 = fromInteger(valueof(FINAL_DST_BUCKET_IDX));

                Bit#(HEADER_SIZE) hd = pack(h);
                Bit#(BUS_WIDTH) data = {hd, '0};

                new_cell.data.payload = data;

                cell_to_send_fifo[i].enq(new_cell);
            endrule

            // This rule may multiple times, as for each host cell request, the generator responds with
            // packets of size BUS_WIDTH. So, each request triggers this rule CELL_SIZE/BUS_WIDTH times.
            // Same for FWD cell requests.
            // TODO: Should we check that all packets of the cell are transmitted to the same (correct) neighbor.
            
            // rule get_local_cell;
            //     let d <- cell_generator[i].host_cell_res[j].get;          
            //     cell_to_send_fifo[i].enq(d);
            // endrule

            // Get cell to send from FWD buffer of current neighbor.
            rule request_fwd_cell (running[i] == 1 && clock_within_timeslot[i] == 18
                            && buffer_to_send_from[i] == FWD
                            && current_neighbor[i] == fromInteger(j));   
                let bkt_idx = tx_fwd_buffer_idx[i];
                fwd_buffer_cc[i][j][bkt_idx].read_request.put(makeReadReq(READ));
            endrule

            for (Integer k = 0; k < valueof(NUM_TOKEN_BUCKETS); k = k + 1)
            begin
                rule get_fwd_cell;
                    let d <- fwd_buffer_cc[i][j][k].read_response.get;
                    cell_to_send_fifo[i].enq(d);
                endrule
            end

            
        end

        // Stat collection for buffer lengths
        rule get_max_buffer_len (running[i] == 1);
            Bit#(64) total_fwd_buf_len = 0;
            for (Integer j = 0; j < valueof(NUM_OF_SERVERS); j = j + 1)
            begin
                for (Integer k = 0; k < valueof(NUM_TOKEN_BUCKETS); k = k + 1)
                begin
                    total_fwd_buf_len = total_fwd_buf_len + fwd_buffer_cc[i][j][k].elements;    
                end
            end
            if(total_fwd_buf_len > max_fwd_buffer_length_reg[i])
                max_fwd_buffer_length_reg[i] <= total_fwd_buf_len;
        endrule

        rule req_dummy_cell (running[i] == 1 && clock_within_timeslot[i] == 18
                        && buffer_to_send_from[i] == DUMMY);
            if (verbose)
                $display("[SCHED %d] Requesting dummy cell", host_index[i]);
            
                ReadResType new_cell = defaultValue;
            new_cell.data.sop = 1;
            new_cell.data.eop = 1;

            Header h = defaultValue;
            h.dummy_cell_bit = 1;

            Bit#(HEADER_SIZE) hd = pack(h);
            Bit#(BUS_WIDTH) data = {hd, '0};

            new_cell.data.payload = data;

            cell_to_send_fifo[i].enq(new_cell);
            $display("[SCHED %d] Enqueuing dummy cell", host_index[i]);
        endrule

        // Rule to actually send by forwarding cell to lower layers. Only fires once we enq to cell_to_send_fifo.
        rule send_cell (running[i] == 1 && clock_within_timeslot[i] == 22);
            let d <- toGet(cell_to_send_fifo[i]).get;

            ServerIndex dst_ip = d.data.payload[484:476];
            ServerIndex src_ip = d.data.payload[493:485];
            Bit#(14) seq_num = d.data.payload[472:459];

            Bit#(HEADER_SIZE) h = curr_header[i];
            if (d.data.sop == 1) // update header for new cell
            begin
                Bit#(HEADER_SIZE) x = {host_index[i], current_neighbor[i], '0};
                Integer s = valueof(BUS_WIDTH) - 1;
                Integer e = valueof(BUS_WIDTH) - valueof(HEADER_SIZE);
                h = d.data.payload[s:e] | x;
                curr_header[i] <= h;
            end

            // Set mac layer information in header
            // TODO: Was Vishal doing this??
            h[63:55] = host_index[i];         // src_mac
            h[54:46] = current_neighbor[i];   // dst_mac
            // TODO add tokens to include in header
        
            Bit#(BUCKET_IDX_BITS) dummy_tkn = '1;    
            Bit#(BUCKET_IDX_BITS) token_bkt = token_to_send[i];
            if (token_bkt != fromInteger(valueof(FINAL_DST_BUCKET_IDX)))
            begin
                h[27:23] = token_bkt;
                if (verbose)
                    $display("[SCHED %d] Attaching token for bkt %d", 
                        host_index[i], token_bkt);
                token_to_send[i] <= fromInteger(valueof(FINAL_DST_BUCKET_IDX));
            end
            else h[27:23] = dummy_tkn;

            token_bkt = token_to_send_2[i];
            if (token_bkt != fromInteger(valueof(FINAL_DST_BUCKET_IDX)))
            begin
                h[22:18] = token_bkt;
                if (verbose)
                    $display("[SCHED %d] Attaching token for bkt %d", 
                        host_index[i], token_bkt);
                token_to_send_2[i] <= fromInteger(valueof(FINAL_DST_BUCKET_IDX));
            end
            else h[22:18] = dummy_tkn;

            d.data.payload = {h, h, h, h, h, h, h, h};

            Bit#(1) dummy_bit = h[0];

            // Put to MAC interface.
            $display("[SCHED %d] Sending cell dst = %d seq_num=%d sop = %d eop = %d to neighbor %d at time %d from src_ip %d; the dummy_bit value is %d",
                host_index[i], dst_ip, seq_num, d.data.sop, d.data.eop, current_neighbor[i], current_time, src_ip, dummy_bit);
            mac.mac_tx_write_req[i].put(d.data);
            
        endrule
    end

/*------------------------------------------------------------------------------*/

                                /* Rx Path */

/*------------------------------------------------------------------------------*/

    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex))
        curr_src_mac <- replicateM(mkReg(fromInteger(valueof(NUM_OF_SERVERS))));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex))
        curr_dst_mac <- replicateM(mkReg(fromInteger(valueof(NUM_OF_SERVERS))));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex))
        curr_src_ip <- replicateM(mkReg(fromInteger(valueof(NUM_OF_SERVERS))));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(ServerIndex))
        curr_dst_ip <- replicateM(mkReg(fromInteger(valueof(NUM_OF_SERVERS))));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1)))
        curr_dummy_bit <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(HEADER_SIZE)))
        curr_rx_header <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(1)))
        curr_corrupted_cell <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Bit#(16)))
        curr_cell_size <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Phase)) 
        curr_remaining_spray_hops <- replicateM(mkReg(0));
    Vector#(NUM_OF_ALTERA_PORTS, Reg#(Phase)) 
        curr_src_mac_phase <- replicateM(mkReg(0));

    // Module to pick spraying hops.
    RandomHopGenerator rng_hop <-mkRandomHopGenerator;

    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        // rule receive_cell (running[i] == 1);
        rule receive_cell(is_local_sched_set[i] == 1);
            // Get from MAC interface
            let d <- mac.mac_rx_read_res[i].get;

            ServerIndex src_mac = curr_src_mac[i];
            ServerIndex dst_mac = curr_dst_mac[i];
            ServerIndex src_ip = curr_src_ip[i];
            ServerIndex dst_ip = curr_dst_ip[i];
            Bit#(1) dummy_bit = curr_dummy_bit[i];

            Bit#(HEADER_SIZE) hd = curr_rx_header[i];

            Bit#(1) corrupted_cell = curr_corrupted_cell[i];

            // All the indicies assume BUS_WIDTH of 512; change them if you change
            // BUS_WIDTH

            Bit#(16) cell_size_cnt = curr_cell_size[i];

            if (d.sop == 1)
            begin
                corrupted_cell = 0;
                src_mac = d.payload[511:503];
                dst_mac = d.payload[502:494];
                src_ip = d.payload[493:485];
                dst_ip = d.payload[484:476];
                dummy_bit = d.payload[448];

                curr_src_mac[i] <= src_mac;
                curr_dst_mac[i] <= dst_mac;
                curr_src_ip[i] <= src_ip;
                curr_dst_ip[i] <= dst_ip;
                curr_dummy_bit[i] <= dummy_bit;

                hd = d.payload[511:448];
                curr_rx_header[i] <= hd;

                if (dst_mac != host_index[i])
                begin
                    $display("[SCHED %d] GOT WRONG PKT: src_mac=%d dst_mac=%d", 
                                host_index[i], src_mac, dst_mac);
                    corrupted_cell = 1;
                    num_of_wrong_dst_pkt_received_reg[i]
                        <= num_of_wrong_dst_pkt_received_reg[i] + 1;
                end

                cell_size_cnt = fromInteger(valueof(BUS_WIDTH));
                curr_cell_size[i] <= cell_size_cnt;
            end
            else
            begin
                cell_size_cnt = cell_size_cnt + fromInteger(valueof(BUS_WIDTH));
                curr_cell_size[i] <= cell_size_cnt;
            end

            if (d.sop == 1)
                $display("[SCHED %d] Received cell with src_mac=%d; dst_mac=%d; src_ip=%d; dst_ip=%d; dummy_bit=%d; current_time=%d",
                    host_index[i], src_mac, dst_mac, src_ip, dst_ip, dummy_bit, current_time);

            // ------------- Check for corruption + deliver, completely taken from Shoal ------------
            // TODO: Fix all hard-coded indices, define these in RingBufferTypes? 

            // TODO: Assumes header size of 64 and BUS_WIDTH of 512, fixfor different values of these.
            Bit#(BUS_WIDTH) c = {hd, hd, hd, hd, hd, hd, hd, hd};

            if (corrupted_cell == 0)
            begin
                if (d.eop == 0)
                begin
                    // For every packet except last, cell is set to repeated header blocks (in tx path).
                    // If this doesn't match what is receied, packet is corrupted.
                    if (d.payload != c)
                    begin
                        corrupted_cell = 1;
                        $display("[SCHED %d] GOT CORRUPTED un-eop PKT payload=%x   c=%x", host_index[i], d.payload[511:64], c[511:64]);
                    end
                end
                else if (d.eop == 1)
                begin
                    // For last packet, only the last BITS_PER_CYCLE bits will be set to time of sending instead of header, check everything else.
                    if (cell_size_cnt != fromInteger(valueof(CELL_SIZE))
                        || d.payload[447:0] != c[447:0])
                    begin
                        corrupted_cell = 1;
                        $display("[SCHED %d] GOT CORRUPTED PKT payload=%x   c=%x", host_index[i], d.payload[511:64], c[511:64]);
                    end

                    if (corrupted_cell == 0 && dummy_bit == 0 && dst_ip == host_index[i])
                    begin
                        // Collect latency stats for the cell for a single hop at MAC layer (time_recvd - time_sent).
                        // This one-way delay could be skewed for different clocks at different FPGA boards without clock sync. 
                        // TODO: Shoal was counting corrupted packets towards latency stats as well? Also, only one data point, not agg.
                        num_of_host_pkt_received_reg[i] <= num_of_host_pkt_received_reg[i] + 1;
                        $display("[SCHED %d] Received host cell from %d at time %d", host_index[i], src_ip, current_time);
                    end
                end
            end

            // Parse tokens and update token count
            if (d.sop == 1 && corrupted_cell == 0)
            begin
                Token tkn1, tkn2;
                tkn1 = d.payload[475:471];
                tkn2 = d.payload[470:466];
                if (tkn1 < fromInteger(valueof(FINAL_DST_BUCKET_IDX)) ||
                    tkn2 < fromInteger(valueof(FINAL_DST_BUCKET_IDX))
                )
                begin
                    RecvdTokens recv_tkn_info;
                    recv_tkn_info.bkt1 = tkn1;
                    recv_tkn_info.bkt2 = tkn2;
                    update_tokens_fifo[i][src_mac].enq(recv_tkn_info);
                end
            end

            curr_corrupted_cell[i] <= corrupted_cell;

            // --------------------------- Forwarding Logic ------------------------------


            // Put cells to forward in appropriate buffers.
            // TODO: Fix use of valueof and Integer here!
            if (corrupted_cell == 0 && dummy_bit == 0 && dst_ip != host_index[i])
            begin
                ServerIndex next_hop = fromInteger(valueof(NUM_OF_SERVERS) + 1);
                if (node_cluster_map[dst_ip] == node_cluster_map[host_index[i]])
                    // same cluster, so the next hop is dst_ip
                    next_hop = dst_ip;
                else
                    // find the target cluster and the node that has the same id as the current node
                    next_hop = global_top[node_cluster_map[dst_ip]][node_id_map[host_index[i]]];

                $display("[SCHED %d] Rx: Fwd cell to next_hop=%d for dst=%d from src_ip=%d", 
                            host_index[i], next_hop, dst_ip, src_ip);
                
                Token bkt_idx = truncate(dst_ip);
                if (next_hop == dst_ip)
                begin
                    bkt_idx = fromInteger(valueof(FINAL_DST_BUCKET_IDX));
                end

                Bit#(1) written_to_buffer = 0;

                if (!fwd_buffer_cc[i][next_hop][bkt_idx].full)
                begin
                    fwd_buffer_cc[i][next_hop][bkt_idx].write_request.put
                        (makeWriteReq(d.sop, d.eop, d.payload));
                    written_to_buffer = 1;
                end
                else
                    $display("[SCHED %d] FWD BUFFER CC FULL!! next_hop=%d", host_index[i], next_hop);
                
                // write to pieo queue if successfully written to dram
                if (written_to_buffer == 1 && d.eop == 1)
                begin
                    PIEOElement flow;
                    flow.bkt_idx = bkt_idx;
                    flow.src_mac = src_mac;
                    flow.src_ip = src_ip;
                    flow.dst_ip = dst_ip;
                    flow.rank = fromInteger(0);
                    add_pending_fwd_flow[i][next_hop][bkt_idx].enq(flow); // why do we need this?
                    $display("[SCHED %d] Enqueuing bucket idx %d in PIEO, fwd buffer for %d at time=%d", 
                            host_index[i], bkt_idx, next_hop, current_time);
                end
            end
        endrule
    end

/*------------------------------------------------------------------------------*/

                                /* Occamy */

/*------------------------------------------------------------------------------*/

    // For each src dst pair, rule for choosing cell to send between src-dst.
    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        for (Integer j = 0; j < valueof(NUM_OF_SERVERS); j = j + 1)
        begin
        
            (* descending_urgency = "choose_buffer_to_send_from, update_tokens" *)
            (* descending_urgency = "choose_buffer_to_send_from_2, update_tokens" *)
            (* descending_urgency = "choose_buffer_to_send_from_2, receive_cell" *)
            // (* descending_urgency = "choose_buffer_to_send_from, enq_fwd_cell" *)

            // TODO: We do need dummy cells when no local flows either. Also, to select local flow,
            // we want to pick the next flow in round robin that has cells to send. Giceb that we 
            // currently just pick HOST and assume HOST cells exist, this will have to change significantly,  
            // (* fire_when_enabled *)
            rule choose_buffer_to_send_from;
                let d <- toGet(choose_buffer_to_send_from_fifo[i][j]).get;

                // make a PIEOCurrentTime
                PIEOCurrentTime curr_time_in = 1 << fromInteger(valueof(FINAL_DST_BUCKET_IDX));
                for(Integer bkt = 0; bkt < valueof(NUM_TOKEN_BUCKETS); bkt = bkt + 1)
                begin
                    if (tkn_count[i][j][bkt] > 0)
                    begin
                        curr_time_in = curr_time_in | 1 << fromInteger(bkt);
                    end
                end

                // $display("[SCHED %d] choose_buffer_to_send_from, cycle is %d, bitmap %x at time=%d, pieoReady=%0d",
                //             host_index[i], clock_within_timeslot[i], curr_time_in, current_time, fwd_pieo[i][j].deqReady());

                
                Bit#(BUCKET_IDX_BITS) bkt_idx_chosen = fromInteger(valueof(PIEO_NULL_ID));
                Bit#(64) earliest_time = fromInteger(valueof(1000000000000)); // large number
                for (Integer bkt = 0; bkt < valueof(NUM_TOKEN_BUCKETS); bkt = bkt + 1)
                begin
                    if (fwd_pieo_sub_time[i][j][bkt].notEmpty && tkn_count[i][j][bkt] > 0)
                    begin
                        Bit#(64) t = fwd_pieo_sub_time[i][j][bkt].first;
                        if (t < earliest_time)
                        begin
                            earliest_time = t;
                            bkt_idx_chosen = fromInteger(bkt);
                        end
                    end
                end
                $display("[SCHED %d] choose_buffer_to_send_from, cycle is %d, earliest_time %d, bkt_idx_chosen %d at time=%d",
                            host_index[i], clock_within_timeslot[i], earliest_time, bkt_idx_chosen, current_time);

                if (bkt_idx_chosen != fromInteger(valueof(PIEO_NULL_ID)))
                begin
                    PIEOElement x <- toGet(fwd_pieo_sub[i][j][bkt_idx_chosen]).get;
                    let y <- toGet(fwd_pieo_sub_time[i][j][bkt_idx_chosen]).get;
                    choose_buffer_to_send_from_2_fifo[i][j].enq(x);
                end
                else
                begin
                    PIEOElement null_elem;
                    null_elem.src_mac = fromInteger(0);
                    null_elem.src_ip = fromInteger(0);
                    null_elem.dst_ip = fromInteger(0);
                    null_elem.rank = fromInteger(0);
                    null_elem.bkt_idx = fromInteger(valueof(PIEO_NULL_ID));
                    choose_buffer_to_send_from_2_fifo[i][j].enq(null_elem);
                end

                // if (fwd_pieo[i][j].deqReady()) fwd_pieo[i][j].dequeue(extend(curr_time_in));
                // else
                // begin
                //     PIEOElement null_elem;
                //     null_elem.src_mac = fromInteger(0);
                //     null_elem.src_ip = fromInteger(0);
                //     null_elem.dst_ip = fromInteger(0);
                //     null_elem.rank = fromInteger(0);
                //     null_elem.bkt_idx = fromInteger(valueof(PIEO_NULL_ID));
                //     choose_buffer_to_send_from_2_fifo[i][j].enq(null_elem);
                // end

            endrule

            // rule get_deq_result;
            //     let x = fwd_pieo[i][j].get_dequeue_result();
            //     choose_buffer_to_send_from_2_fifo[i][j].enq(x);
            //     $display("[SCHED %d] get_deq_result cycle is %d, result=%d at time=%d for nbr %d", 
            //                 host_index[i], clock_within_timeslot[i], x.bkt_idx, current_time, j);
            // endrule
            
            // (* fire_when_enabled *)
            rule choose_buffer_to_send_from_2 (clock_within_timeslot[i] == 10);
                PIEOElement x <- toGet(choose_buffer_to_send_from_2_fifo[i][j]).get;

                $display("[SCHED %d] choose_buffer_to_send_from_2, time is %d", 
                            host_index[i], current_time);
                
                if (x.bkt_idx != fromInteger(valueof(PIEO_NULL_ID)))
                begin
                    // Send a forward cell
                    Bit#(BUCKET_IDX_BITS) bkt_idx = x.bkt_idx;
                    buffer_to_send_from[i] <= FWD;
                    tx_fwd_buffer_idx[i] <= bkt_idx;
                    $display("[SCHED %d] chose to send FWD cell to nbr %d from bucket %d (%d), dst_ip=%d, time = %d", 
                                host_index[i], j, bkt_idx, x.bkt_idx, x.dst_ip, current_time);

                    if (x.bkt_idx != fromInteger(valueof(FINAL_DST_BUCKET_IDX)))
                    begin
                        tkn_count[i][j][bkt_idx] <= tkn_count[i][j][bkt_idx] - 1;
                        $display("[SCHED %d] Decreasing tokens for bkt %d nbr %d at time=%d",
                                        host_index[i], bkt_idx, j, current_time);
                    end

                    pending_token[i][x.src_mac].enq(fromInteger(j));
                end
                else
                begin
                    Bit#(BUCKET_IDX_BITS) host_bkt_chosen = fromInteger(valueof(PIEO_NULL_ID));
                    ServerIndex host_flow_chosen = fromInteger(valueof(NUM_OF_SERVERS)) + 1;
                    Integer dst_ip = 0;

                    for(Integer k = 0; k < valueof(NUM_OF_SERVERS); k = k + 1)
                        if (next_local_flow_idx[i] == fromInteger(k))
                            dst_ip = k;
                    
                    for(Integer k = 0; k < valueof(NUM_OF_SERVERS); k = k + 1)
                    begin
                        Token relv_bkt = 0;

                        if (dst_ip == j)
                        begin
                            relv_bkt = fromInteger(valueof(FINAL_DST_BUCKET_IDX));
                        end
                        else if (node_cluster_map[host_index[i]] == node_cluster_map[dst_ip]
                                || node_id_map[j] == node_id_map[dst_ip])
                        begin
                            relv_bkt = fromInteger(dst_ip);
                        end
                        else
                        begin
                            ServerIndex tgt_cluster = node_cluster_map[dst_ip];
                            ServerIndex tgt_id = node_id_map[j];
                            relv_bkt = truncate(global_top[tgt_cluster][tgt_id]);
                        end

                        if (
                            dst_ip != i &&
                            host_flow_chosen == fromInteger(valueof(NUM_OF_SERVERS)) + 1 &&
                            (node_cluster_map[j] == node_cluster_map[host_index[i]] || node_cluster_map[j] == node_cluster_map[dst_ip]) && // Only send host flows to neighbors in the same cluster.
                            tkn_count[i][j][relv_bkt] > 0 // Only send host flows if there are tokens available.
                            ) 
                        begin
                            host_flow_chosen = fromInteger(dst_ip);
                            host_bkt_chosen = truncate(relv_bkt);
                        end

                        $display("[SCHED %d] considering dst_ip=%d, relv_bkt=%d, host_flow_chosen=%d, tkn_count=%d",
                            host_index[i], dst_ip, relv_bkt, host_flow_chosen, tkn_count[i][j][relv_bkt]);
                        dst_ip = (dst_ip + 1) % valueof(NUM_OF_SERVERS);
                    end

                    // At least one host flow was ready to be sent, so will choose HOST.
                    if (host_flow_chosen != fromInteger(valueof(NUM_OF_SERVERS) + 1))
                    begin
                        $display("[SCHED %d] chose to send HOST cell to nbr %d, host_flow_chosen=%d, time=%d.", host_index[i], j, host_flow_chosen, current_time);
                        buffer_to_send_from[i] <= HOST;
                        host_flow_to_send[i] <= host_flow_chosen;
                        ServerIndex next_flow_idx = (host_flow_chosen + 1) % fromInteger(valueof(NUM_OF_SERVERS));
                        if (next_flow_idx == fromInteger(i))
                            next_local_flow_idx[i] <= (next_flow_idx + 1) % fromInteger(valueof(NUM_OF_SERVERS));
                        else
                            next_local_flow_idx[i] <= next_flow_idx;

                        // decrease token count
                        if (host_bkt_chosen != fromInteger(valueof(FINAL_DST_BUCKET_IDX)))
                        begin
                            tkn_count[i][j][host_bkt_chosen] <= tkn_count[i][j][host_bkt_chosen] - 1;
                            $display("[SCHED %d] Decreasing tokens for bkt %d nbr %d at time=%d",
                                        host_index[i], host_bkt_chosen, j, current_time);
                        end
                    end
                    else
                    begin
                        buffer_to_send_from[i] <= DUMMY;
                        host_flow_to_send[i] <= fromInteger(valueof(NUM_OF_SERVERS) + 1);
                        $display("[SCHED %d] chose to send dummy cell.", host_index[i]);
                    end
                end
            endrule

            rule get_pending_token (running[i] == 1 && current_neighbor[i] == fromInteger(j)
                                    && clock_within_timeslot[i] == 13);
                let bkt <- toGet(pending_token[i][j]).get;
                token_to_send[i] <= bkt;
                if (verbose)
                    $display("[SCHED %d] getting first pending token bkt %d time=%d", 
                        i, bkt, current_time);
            endrule

            rule get_pending_token_2 (running[i] == 1 && current_neighbor[i] == fromInteger(j)
                                    && clock_within_timeslot[i] == 16);
                let bkt <- toGet(pending_token[i][j]).get;
                token_to_send_2[i] <= bkt;
                if (verbose)
                    $display("[SCHED %d] getting second pending token bkt %d time=%d", 
                        i, bkt, current_time);
            endrule

            rule update_tokens;
                let recv_tkn_info <- toGet(update_tokens_fifo[i][j]).get;
                let tkn_bkt_idx1 = recv_tkn_info.bkt1;
                let tkn_bkt_idx2 = recv_tkn_info.bkt2;
                
                // First token
                let new_count = tkn_count[i][j][tkn_bkt_idx1] + 1;
                if (tkn_bkt_idx1 == tkn_bkt_idx2) new_count = new_count + 1;
                $display("[SCHED %d] Increasing tokens for bkt %d to %d at time=%d", host_index[i], 
                        tkn_bkt_idx1, new_count, current_time);
                tkn_count[i][j][tkn_bkt_idx1] <= new_count;

                // Second token
                if (tkn_bkt_idx1 != tkn_bkt_idx2 && 
                    tkn_bkt_idx2 != fromInteger(valueof(FINAL_DST_BUCKET_IDX))
                    )
                begin
                    $display("[SCHED %d] Increasing tokens for bkt %d to %d at time=%d", host_index[i], 
                        tkn_bkt_idx2, tkn_count[i][j][tkn_bkt_idx2] + 1, current_time);
                    tkn_count[i][j][tkn_bkt_idx2] <= tkn_count[i][j][tkn_bkt_idx2] + 1;
                end

            endrule

            for (Integer k = 0; k < valueof(NUM_TOKEN_BUCKETS); k = k + 1)
            begin
                rule enq_fwd_cell;
                    let flow <- toGet(add_pending_fwd_flow[i][j][k]).get;
                    fwd_pieo_sub[i][j][k].enq(flow);
                    fwd_pieo_sub_time[i][j][k].enq(current_time);
                    num_fwd_cells[i][j] <= num_fwd_cells[i][j] + 1;
                endrule
            end

            // rule enq_fwd_cell;
            //     let flow <- toGet(add_pending_fwd_flow[i][j]).get;
            //     fwd_pieo[i][j].enqueue(flow);
            //     num_fwd_cells[i][j] <= num_fwd_cells[i][j] + 1;
            //     if (num_fwd_cells[i][j] > 4)
            //         $display("[SCHED %d] PIEO IS FULL for nbr=%d!! num_fwd_cells=%d",
            //                 host_index[i], j, num_fwd_cells[i][j]);
            // endrule
        end
    end

/*------------------------------------------------------------------------------*/


/*------------------------------------------------------------------------------*/

                                /* Interface */

/*------------------------------------------------------------------------------*/

// The WAIT_FOR_START_SIG option sets the start flag only on getting a signal from the mac.
// This happens when the Mac receives its first cell.
// TODO: our code might not work with this option, because if start_flag is set on first receive, 
// the receive path is then activated activated. But we need to ensure that coordinates
// and schedule table have been set. May need to add checks for this.
`ifdef WAIT_FOR_START_SIG
    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        rule start_scheduler;
            let d <- mac.start_scheduler[i].get;
            start_flag[i] <= 1;
        endrule
    end
`endif

    Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64))) temp1;
    Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64))) temp4;
    Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64))) temp7;
    Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64))) temp8;
    Vector#(NUM_OF_ALTERA_PORTS, Get#(Bit#(64))) temp9;

    for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
    begin
        temp1[i] = toGet(time_slots_fifo[i]);
        temp4[i] = toGet(received_host_pkt_fifo[i]);
        temp7[i] = toGet(received_wrong_dst_pkt_fifo[i]);
        temp8[i] = toGet(latency_fifo[i]);
        temp9[i] = toGet(buffer_length_fifo[i]);
    end

    // Should prob change name from first_host_index to fpga_idx or altera_idx
    method Action start(ServerIndex first_host_index, Bit#(8) t);
        timeslot_len <= t;
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
        begin
            host_index[i] <= (first_host_index
                * fromInteger(valueof(NUM_OF_ALTERA_PORTS))) + fromInteger(i);
`ifndef WAIT_FOR_START_SIG
            start_flag[i] <= 1;
`endif
        end
    endmethod

    method Action stop();
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
        begin
            start_flag[i] <= 0;
            running[i] <= 0;
        end
    endmethod

    // Stat Methods
    method Action timeSlotsCount();
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
            time_slots_fifo[i].enq(num_of_time_slots_used_reg[i]);
    endmethod

	method Action receivedHostPktCount();
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
            received_host_pkt_fifo[i].enq(num_of_host_pkt_received_reg[i]);
	endmethod

	method Action receivedWrongDstPktCount();
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
            received_wrong_dst_pkt_fifo[i].enq
                (num_of_wrong_dst_pkt_received_reg[i]);
	endmethod

	method Action latency();
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
            latency_fifo[i].enq(latency_reg[i]);
	endmethod

    method Action max_fwd_buffer_length();
        for (Integer i = 0; i < valueof(NUM_OF_ALTERA_PORTS); i = i + 1)
            buffer_length_fifo[i].enq(max_fwd_buffer_length_reg[i]);
    endmethod

	interface Get time_slots_res = temp1;
	interface Get received_host_pkt_res = temp4;
	interface Get received_wrong_dst_pkt_res = temp7;
	interface Get latency_res = temp8;
    interface Get max_fwd_buffer_length_res = temp9;
endmodule
