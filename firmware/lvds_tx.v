/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 * 
 */
`include "lvds_clock_sync.v"
`include "lvds_tx_interface.v"
`include "lvds_tx_sm.v"
`include "cdc_bridge_fwft.v"
module lvds_tx (
    input        i_rst_b,
    input        i_ddr_clk,
    input        i_sys_clk,        // queue / FPGA clock, probed by lvds_clock_sync
    output       [1:0] o_ddr_data,

    input             i_tx_fifo_empty,
    output            o_tx_fifo_pull,
    input      [25:0] i_tx_fifo_data,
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

    // PARAMS
    localparam sync_duration_frames = 8'd10;   // at least 2.5usec
    localparam zero_frame =   32'b00000000_00000000_00000000_00000000;
    localparam lb_frame =     32'b10000000_00000000_01000000_00000000;
    localparam sync_frame =   32'b10000000_00000001_01000000_00000000;
    // both payload bits and the two sync symbols, for reference. 13 payload bits per
    // half, one forced zero under them, two sync bits over them
    localparam data_mask =    32'b00111111_11111110_00111111_11111110;
    localparam test_frame =   32'b00100000_00000000_00010000_00000000;
  // Internal Registers
    // state machine outputs (see lvds_tx_sm)
    wire [3:0] w_sm_state;
    wire       w_select_data;
    wire       r_parallel_load; // load data in the deserializer

    // the frame being assembled, link domain
    wire [31:0] r_fifo_data;


    // the payload states are only entered with a sample on the port, so the
    // link side is idle whenever the queue is
    assign o_tx_state_bit = 1'b0;
    assign o_sync_state_bit = 1'b0;

    // TX queue -> link crossing. Pops the queue whenever the bridge has room,
    // takes a word in whenever the state machine consumes one.
    wire        w_bridge_full;
    wire        w_bridge_empty;
    wire        w_bridge_pull;
    wire [25:0] w_bridge_data;

    cdc_bridge #(
        .DATA_WIDTH(26)
    ) tx_cdc_bridge (
        .i_wr_clk    (i_sys_clk),
        .i_wr_rst_b  (i_rst_b),
        .i_wr_en     (~i_tx_fifo_empty),
        .i_wr_data   (i_tx_fifo_data),
        .o_full      (w_bridge_full),

        // same clock the serializer and the state machine run on
        .i_rd_clk    (i_ddr_clk),
        .i_rd_rst_b  (i_rst_b),
        .i_rd_en     (w_bridge_pull),
        .o_rd_data   (w_bridge_data),
        .o_empty     (w_bridge_empty)
    );

    assign o_tx_fifo_pull = ~w_bridge_full;

    // one cycle consume strobe, issued exactly where the word is built into
    // the frame: tx_state_tx lasts a single clock, and it is only entered
    // with the bridge non empty
    assign w_bridge_pull = w_select_data;
    assign o_debug_word = {i_sample_gap,w_sm_state};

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
  assign w_data_frame = {({2'b00, w_bridge_data[25:13], 1'b0} | sync_frame[31:16]),
                                    ({2'b00, w_bridge_data[12:0],  1'b0} | sync_frame[15:0])};

  assign r_fifo_data = w_select_data? w_data_frame : zero_frame;

  lvds_tx_sm tx_sm_inst (
      .i_ddr_clk         (i_ddr_clk),
      .i_lvds_ready_syncd(lvds_ready_syncd),
      .i_data_sbe_ddr    (w_data_sbe_ddr),
      .i_bridge_empty    (w_bridge_empty),
      .i_sample_gap      (i_sample_gap),
      .o_select_data     (w_select_data),
      .o_parallel_load   (r_parallel_load),
      .o_state           (w_sm_state)
  );

endmodule
