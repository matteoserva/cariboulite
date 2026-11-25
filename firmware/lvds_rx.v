`include "cdc_bridge_fwft.v"

module lvds_rx (
    input             i_rst_b,
    input             i_ddr_clk,      // link clock, the DDR data clock
    input             i_sys_clk,      // queue clock, read side of the crossing
    input      [1:0]  i_ddr_data,

    output            o_rx_fifo_push,
    output     [25:0] o_rx_fifo_data,
    input             i_rx_fifo_full,

    input             i_sync_input,
    output     [1:0]  o_debug_state
);



  reg [3:0] r_phase_count;

  reg [35:0] r_fifo_data;
  always @(posedge i_ddr_clk) begin
    r_fifo_data  <= {r_fifo_data[33:0], i_ddr_data};
  end

  wire [25:0] w_frame_word = {r_fifo_data[29:17],r_fifo_data[13:1]};

  reg r_sample_ready;

  wire        w_link_push;
  wire [25:0] w_link_data;
  wire        w_bridge_full;
  wire        w_bridge_empty;
  wire [25:0] w_bridge_data;

  assign w_link_data = w_frame_word;
  assign w_link_push = r_sample_ready;

  cdc_bridge #(
      .DATA_WIDTH(26)
  ) rx_cdc_bridge (
      .i_wr_clk    (i_ddr_clk),
      .i_wr_rst_b  (i_rst_b),
      .i_wr_en     (w_link_push),
      .i_wr_data   (w_link_data),
      .o_full      (w_bridge_full),

      .i_rd_clk    (i_sys_clk),
      .i_rd_rst_b  (i_rst_b),
      .i_rd_en     (~i_rx_fifo_full),
      .o_rd_data   (w_bridge_data),
      .o_empty     (w_bridge_empty)
  );

  assign o_rx_fifo_data = w_bridge_data;
  assign o_rx_fifo_push = ~w_bridge_empty;

  // bus synchronizer
always @(posedge i_ddr_clk or negedge i_rst_b) begin
    if (i_rst_b == 1'b0) begin
      r_phase_count <= 4'b0000;
      r_sample_ready <= 1'b0;
    end else begin
      r_phase_count <= r_phase_count + 1;
      r_sample_ready <= 1'b0;
      // check phase
      if (r_phase_count[2:0] == 3'b000) begin
        if ( i_ddr_data != {~r_phase_count[3],r_phase_count[3]} ) begin
          r_phase_count <= 0;
        end
      end
      if ( r_phase_count == 4'b1111) begin
         r_sample_ready <= 1'b1;
      end

    end
  end



endmodule
