
/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 * 
 */
`include "lvds_clock_sync.v"
module lvds_tx (
    input        i_rst_b,
    input        i_ddr_clk,
    input        i_sys_clk,        // queue / FPGA clock
    output reg[1:0] o_ddr_data,

    input             i_fifo_empty,
    output            o_fifo_pull,
    input      [25:0] i_fifo_data,
    input [3:0]     i_sample_gap,
    input             i_tx_state,
    input             i_sync_input,
    input           i_debug_lb,
    output          o_tx_state_bit,
    output          o_sync_state_bit,
    output          o_heartbeat,
    output    [7:0] o_debug_word,
    input [7:0]    i_tx_control_word
);

    // STATES and PARAMS
    localparam
        tx_state_init    = 4'b0000,
        tx_state_sync    = 4'b0001,
        tx_state_pretx   = 4'b0010,
        tx_state_tx      = 4'b0100,
        tx_state_debugtx = 4'b1000;

    localparam sync_duration_frames = 8'd10;   // at least 2.5usec
    localparam zero_frame =   32'b00000000_00000000_00000000_00000000;
    localparam lb_frame =     32'b10000000_00000000_01000000_00000000;
    localparam sync_frame =   32'b10000000_00000001_01000000_00000000;
    // both payload bits and the two sync symbols, for reference. 13 payload bits per
    // half, one forced zero under them, two sync bits over them
    localparam data_mask =    32'b00111111_11111110_00111111_11111110;
    localparam test_frame =   32'b00100000_00000000_00010000_00000000;
  // Internal Registers
    reg [7:0] r_sync_count;
    reg [3:0] r_state;

    // the frame being assembled, link domain
    reg [31:0] r_fifo_data;
    // a sample is in r_hold, waiting for the next payload frame to take it
    reg r_sample_valid;

    // ---- crossing, link side
    reg       r_req_toggle;    // one flip per wanted sample
    reg       r_req_pending;   // a request is outstanding
    reg [2:0] r_ack_sync;      // acknowledge toggle, two flops plus edge detect

    // ---- crossing, queue side
    reg [2:0] r_req_sync;      // request toggle, two flops plus edge detect
    reg       r_want = 1'b0;   // requested, queue was empty, waiting to be filled
    reg       r_pull;          // the one cycle pull strobe this generates
    reg       r_ack_toggle;    // flips when a word has landed in r_hold
    reg [25:0] r_hold;         // the word that crossed, stable until the next pull

    reg [3:0] reset_shift;

    //bus state check
    reg [9:0] lvds_start_delay_counter;
    reg [6:0] lvds_timeout_counter;
    reg lvds_heartbeat;
    wire lvds_ready;
    reg [2:0] lvds_heartbeat_synchronizer;
    wire lvds_heartbeat_sbe;
    wire lvds_hearbeat_lost;

  // Initial conditions
  initial begin
        r_fifo_data <= zero_frame;
  end

    // the payload states are only entered with a non empty queue and a sample in
    // hand, so the link side is idle whenever the queue is
    assign o_tx_state_bit = 1'b0;
    assign o_sync_state_bit = 1'b0;

    assign o_fifo_pull = r_pull;
    assign o_debug_word = {i_sample_gap,r_state};

    wire lvds_ready_syncd;
    wire w_data_sbe_ddr;
    lvds_clock_sync  lvds_clock_inst (
      .i_rst_b(i_rst_b),
      .i_ddr_clk(i_ddr_clk),
      .i_sys_clk(i_sys_clk),
      .o_lvds_ready_ddr(lvds_ready_syncd),
      .o_data_sbe_ddr(w_data_sbe_ddr)
    );

    /*
        LVDS BUS OUTPUT
    */

    reg [32:0] r_fifo_shift;
    always @(posedge i_ddr_clk) begin

            o_ddr_data[1:0] <= {r_fifo_shift[32], r_fifo_shift[31]};
            r_fifo_shift <= {r_fifo_shift[30:0], 2'd0};

            if(w_data_sbe_ddr) begin
                r_fifo_shift[31:0] <= r_fifo_data;
                lvds_heartbeat <= !lvds_heartbeat;
            end

    end



    /*
        HEARTBEAT
    */
    reg [31:0] r_clock_count;
    reg r_heartbeat;
    always @(posedge i_ddr_clk) begin
        begin
            r_clock_count <= r_clock_count + 1;
            r_heartbeat <= r_clock_count[20] && r_clock_count[21] && r_clock_count[22] && r_clock_count[23] && r_clock_count[24] && r_clock_count[25];
        end
    end
    assign o_heartbeat = r_heartbeat;


    /*
        ---------------- crossing, queue side ----------------
        One request edge is one pull. The pull is not issued into an empty queue
        (the FIFO would perform no read on it) but the request is not forgotten
        either: r_want holds it and the pull happens the cycle the queue has
        something, which is the cheapest way to keep the head of a restarted burst
        from having to wait for a second request.
    */
    wire w_req_sbe = r_req_sync[2] ^ r_req_sync[1];
    wire w_ack_sbe = r_ack_sync[2] ^ r_ack_sync[1];

    always @(posedge i_sys_clk) begin
        if (i_rst_b == 1'b0) begin
            r_req_sync <= 3'd0;
            r_pull <= 1'b0;
        end else begin
            r_req_sync <= {r_req_toggle, r_req_sync[2:1]};
            // one cycle strobe, never back to back: while a pull is up its request
            // is being serviced, and a second read in the next cycle would be a
            // second request the link has not made
            r_pull <= (r_want | w_req_sbe) & ~r_pull & ~i_fifo_empty;
        end
    end

    /*
        The cycle the pull is up is the cycle the FIFO contract says the word on
        rd_data_o is consumed: park it here, and only then acknowledge. r_hold
        cannot be written again before the link has taken this acknowledge and
        requested a new sample, so the link may read it at leisure.
    */
    always @(posedge i_sys_clk) begin
        if (i_rst_b == 1'b0) begin
            r_want <= 1'b0;
            r_hold <= 26'd0;
            r_ack_toggle <= 1'b0;
        end else begin
            if (w_req_sbe) begin
                r_want <= 1'b1;
            end
            if (r_pull) begin
                r_hold <= i_fifo_data;
                r_ack_toggle <= ~r_ack_toggle;
                // a request edge coinciding with this pull is kept: it cannot
                // happen with one request outstanding, and losing one would
                // stall the transmitter for good
                r_want <= w_req_sbe;
            end
        end
    end

    /*
        ---------------- crossing, link side ----------------
    */
    always @(posedge i_ddr_clk) begin
            r_ack_sync <= {r_ack_toggle, r_ack_sync[2:1]};
    end

    // SYNC AND MANAGEMENT
    // r_take_ack / r_reask are the two crossing decisions, taken in the state
    // machine and applied after it, so that an answer landing on the same cycle as
    // the re-request is taken first and the request that follows it wins the flag.
  reg r_take_ack;
  reg r_reask;
  always @(posedge i_ddr_clk) begin
    r_take_ack = 1'b0;
    r_reask    = 1'b0;
    if (lvds_ready_syncd == 1'b0) begin
            r_state <= tx_state_init;
            r_fifo_data <= zero_frame;
            r_sample_valid <= 1'b0;
            r_req_toggle <= 1'b0;
            r_req_pending <= 1'b0;
            // r_ack_sync is driven by the synchronizer above and has no reset of its
            // own: its input is the queue side acknowledge toggle, which is reset in
            // its own domain, so the chain drains on its own within three link clocks
            r_sync_count <= 8'd200;
    end else begin
        // an answer is always taken, wherever the state machine happens to be: a
        // request is only outstanding while it has not been answered, so there is
        // no point in the link side of this design at which an answer can arrive
        // that must be ignored. The payload states are entered only with a sample
        // already in hand, so an answer can as little split a frame in two.
        r_take_ack = w_ack_sbe;

        case (r_state)
            tx_state_init:
                if( !i_fifo_empty) begin
                    r_state <= tx_state_sync;
                end
             tx_state_sync:
             begin
                        r_fifo_data <= zero_frame;

                        if( i_fifo_empty == 1'b1 /*&& i_debug_lb == 1'b0*/  ) begin
                            r_sync_count <= sync_duration_frames;
                        end else if (r_sync_count == 8'd0) begin
                                if (r_sample_valid) begin
                                    r_state <= tx_state_pretx;
                                end else if (!r_req_pending) begin
                                    // nothing in hand and nothing in flight, so this
                                    // is the first sample of a burst: ask for it now,
                                    // so that it is ready well before the frame of it
                                    // is built
                                    r_reask = 1'b1;
                                end
                        end else if (w_data_sbe_ddr) begin
                            r_sync_count <= r_sync_count - 1;
                        end

             end
             tx_state_pretx:
             begin
                    r_state <= tx_state_tx;
                    // One 32 bit load of the whole frame, straight from the hold
                    // register: I on the I sync bits (2'b10, the first half of the
                    // frame, the same symbol lvds_rx.v looks for in the other
                    // direction), Q on the Q sync ones (2'b01). Each payload is the
                    // 13 stored bits shifted up by the one forced zero underneath
                    // them, so the two bits above and the one below are zero by
                    // construction and data_mask has nothing left to clear.
                    r_fifo_data <= {({2'b00, r_hold[25:13], 1'b0} | sync_frame[31:16]),
                                    ({2'b00, r_hold[12:0],  1'b0} | sync_frame[15:0])};
             end

             tx_state_tx:
             begin
                    r_state <= tx_state_debugtx;
                    // this sample is spent and the frame carrying it is on its way
                    // out, so ask for the one the next payload frame will carry. An
                    // answer may be landing right on this cycle: take it, and treat
                    // it as the answer to the request that is being handed out here.
                    r_sample_valid <= 1'b0;
                    r_reask = !r_req_pending || w_ack_sbe;
             end

             tx_state_debugtx:
             begin


                if (w_data_sbe_ddr) begin
                    r_state <= tx_state_sync;
                end
                r_sync_count <= {4'd0,i_sample_gap};
             end


        endcase

        // take delivery of an answer. r_hold has been stable since the queue parked
        // it, and will not move again until this request is followed by a new pull.
        if (r_take_ack) begin
            r_sample_valid <= 1'b1;
            r_req_pending <= 1'b0;
        end
        // and hand out the next request, if the state above decided to
        if (r_reask) begin
            r_req_toggle <= ~r_req_toggle;
            r_req_pending <= 1'b1;
        end
   end

  end

endmodule
