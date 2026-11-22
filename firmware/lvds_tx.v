/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 * 
 */
`include "lvds_clock_sync.v"
`include "lvds_tx_interface.v"
module lvds_tx (
    input        i_rst_b,
    input        i_ddr_clk,
    input        i_sys_clk,        // queue / FPGA clock, probed by lvds_clock_sync
    output       [1:0] o_ddr_data,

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
        tx_state_wait    = 4'b1000,
        tx_state_sync    = 4'b0001,
        tx_state_bubble  = 4'b0010,
        tx_state_tx      = 4'b0100; 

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
    wire [31:0] r_fifo_data;
    reg        r_parallel_load; // load data in the deserializer


    // the payload states are only entered with a sample on the port, so the
    // link side is idle whenever the queue is
    assign o_tx_state_bit = 1'b0;
    assign o_sync_state_bit = 1'b0;

    // one cycle consume strobe, issued exactly where the word is built into
    // the frame: tx_state_pretx lasts a single clock, and it is only entered
    // with the bridge non empty
    assign o_fifo_pull = (r_state == tx_state_tx);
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

    // LVDS bus output, the serializer that drives the pair
    lvds_tx_interface lvds_tx_interface_inst (
        .i_ddr_clk     (i_ddr_clk),
        .i_data_sbe_ddr(r_parallel_load),
        .i_frame       (r_fifo_data),
        .o_ddr_data    (o_ddr_data)
    );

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

  wire [31:0] w_data_frame;
  assign w_data_frame = {({2'b00, i_fifo_data[25:13], 1'b0} | sync_frame[31:16]),
                                    ({2'b00, i_fifo_data[12:0],  1'b0} | sync_frame[15:0])};

  assign r_fifo_data = (r_state == tx_state_tx)? w_data_frame : zero_frame;

  always @(posedge i_ddr_clk) begin
    if (lvds_ready_syncd == 1'b0) begin
            r_state <= tx_state_init;            
            r_sync_count <= 8'd200;
            r_parallel_load <= 1'b0;
    end else begin
        r_parallel_load <= w_data_sbe_ddr;
        case (r_state)
            tx_state_init:
                if( !i_fifo_empty) begin
                    r_state <= tx_state_sync;
                end
            tx_state_wait:
                if (w_data_sbe_ddr) begin
                    if (r_sync_count > 0) begin
                        r_state <= tx_state_sync;
                    end else if ( i_fifo_empty == 1'b1) begin
                        r_state <= tx_state_bubble;
                    end else begin
                        r_state <= tx_state_tx;
                    end
                end

            tx_state_sync:
             begin   
                    r_sync_count <= r_sync_count - 1;  
                    r_state <= tx_state_wait;
             end
            tx_state_bubble:
             begin
                    r_state <= tx_state_wait;  
             end

            tx_state_tx:
             begin                    
                    r_state <= tx_state_wait;
                    r_sync_count <= {4'd0,i_sample_gap};
             end

        endcase
   end

  end

endmodule
