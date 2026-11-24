module lvds_rx (
    input             i_rst_b,
    input             i_ddr_clk,      // link clock, the DDR data clock
    input      [1:0]  i_ddr_data,

    output            o_fifo_push,    // one i_ddr_clk cycle, bridge write strobe
    output     [25:0] o_fifo_data,    // the frame word, held along with the strobe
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

  assign o_fifo_data = w_frame_word;
  assign o_fifo_push = r_sample_ready;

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
