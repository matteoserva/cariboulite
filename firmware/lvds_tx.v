/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 * 
 */
`include "lvds_clock_sync.v"
module lvds_tx (
    input        i_rst_b,
    input        i_ddr_clk,
    input        i_sys_clk,        // queue / FPGA clock, probed by lvds_clock_sync
    output reg[1:0] o_ddr_data,

    // Link-domain FWFT port, fed by the cdc_bridge instance in top.v. The
    // sys -> link crossing lives in that bridge, so from here the queue looks
    // like an ordinary FIFO contract port in the i_ddr_clk domain: a word
    // stands on i_fifo_data while i_fifo_empty is low, it is stable until
    // consumed, and one o_fifo_pull cycle consumes it (doc/FIFO_CONTRACT.md).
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

  // Initial conditions
  initial begin
        r_fifo_data <= zero_frame;
  end

    // the payload states are only entered with a sample on the port, so the
    // link side is idle whenever the queue is
    assign o_tx_state_bit = 1'b0;
    assign o_sync_state_bit = 1'b0;

    // one cycle consume strobe, issued exactly where the word is built into
    // the frame: tx_state_pretx lasts a single clock, and it is only entered
    // with the bridge non empty
    assign o_fifo_pull = (r_state == tx_state_pretx);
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


  always @(posedge i_ddr_clk) begin
    if (lvds_ready_syncd == 1'b0) begin
            r_state <= tx_state_init;
            r_fifo_data <= zero_frame;
            r_sync_count <= 8'd200;
    end else begin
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
                                // the burst has data and the sync run is over,
                                // and the sample it needs is on the port already
                                r_state <= tx_state_pretx;
                        end else if (w_data_sbe_ddr) begin
                            r_sync_count <= r_sync_count - 1;
                        end

             end
             tx_state_pretx:
             begin
                    r_state <= tx_state_tx;
                    r_fifo_data <= {({2'b00, i_fifo_data[25:13], 1'b0} | sync_frame[31:16]),
                                    ({2'b00, i_fifo_data[12:0],  1'b0} | sync_frame[15:0])};
             end

             tx_state_tx:
             begin
                    r_state <= tx_state_debugtx;
             end

             tx_state_debugtx:
             begin


                if (w_data_sbe_ddr) begin
                    r_state <= tx_state_sync;
                end
                r_sync_count <= {4'd0,i_sample_gap};
             end


        endcase
   end

  end

endmodule
