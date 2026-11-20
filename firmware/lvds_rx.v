module lvds_rx (
    input             i_rst_b,
    input             i_ddr_clk,
    input             i_sys_clk,      // queue / FPGA clock
    input      [1:0]  i_ddr_data,

    output reg        o_fifo_push,    // one i_sys_clk cycle, sync FIFO write strobe
    output     [25:0] o_fifo_data,    // stable from the cycle before o_fifo_push to the ack
    input             i_sync_input,
    output     [1:0]  o_debug_state
);

  // Internal FSM States
  localparam state_idle = 2'b00, state_i_phase = 2'b01, state_q_sync = 2'b10, state_q_phase = 2'b11;

  // Modem sync symbols
  localparam modem_i_sync = 2'b10, modem_q_sync = 2'b01;

  // Internal Registers
  reg [1:0] r_state_if;
  reg [2:0] r_phase_count;
  reg r_sync_input;
  reg r_sample_done;      // one i_ddr_clk cycle: the frame word below is complete
  assign o_debug_state = r_state_if;

  // Initial conditions
  initial begin
    r_state_if = state_idle;
    r_phase_count = 3'b111;
  end

  reg [35:0] r_fifo_data;
  always @(posedge i_ddr_clk) begin
    r_fifo_data  <= {r_fifo_data[33:0], i_ddr_data};
  end

  wire [25:0] w_frame_word = {r_fifo_data[31:20], r_fifo_data[19],
                              r_fifo_data[15:4],  r_fifo_data[3]};

  // ---- crossing, link side
  reg [25:0] r_hold;         // the sample that crossed, stable until acknowledged
  reg        r_push_toggle;  // one flip per hand off
  reg        r_push_pending; // a hand off is outstanding
  reg        r_overflow;     // sticky: a hand off was dropped for the last one
  reg [2:0]  r_ack_sync;     // acknowledge toggle, two flops plus edge detect
  reg        r_ack_toggle;   // flips on the sys side when a hand off is answered
  wire       w_ack_sbe = r_ack_sync[2] ^ r_ack_sync[1];

  assign o_fifo_data = r_hold;

  // ---- crossing, queue side
  reg [2:0] r_push_sync;     // push toggle, two flops plus edge detect
  wire      w_push_sbe = r_push_sync[2] ^ r_push_sync[1];

  // Main Process
  always @(posedge i_ddr_clk or negedge i_rst_b) begin
    if (i_rst_b == 1'b0) begin
      r_state_if <= state_idle;
      r_sample_done <= 1'b0;
      r_phase_count <= 3'b000;
      r_sync_input <= 1'b0;
      r_hold <= 26'd0;
      r_push_toggle <= 1'b0;
      r_push_pending <= 1'b0;
      r_overflow <= 1'b0;
    end else begin
      r_phase_count <= r_phase_count + 1;
      case (r_state_if)
        state_idle: begin
          if (r_fifo_data[1:0] == modem_i_sync) begin
            r_state_if   <= state_i_phase;
            
            r_sync_input <= i_sync_input;  // mark the sync input for this sample
          end 
          r_phase_count <= 3'b001;
          r_sample_done <= 1'b0;
        end

        state_i_phase: begin
          if (r_phase_count == 3'b111) begin
            r_state_if <= state_q_sync;
          end
          r_sample_done <= 1'b0;
          
        end

        state_q_sync: begin
          if (r_fifo_data[1:0] == modem_q_sync) begin
              r_state_if <= state_q_phase;
          end else begin
              r_state_if <= state_idle;
          end
        end
        
        state_q_phase: begin
          if (r_phase_count == 3'b111) begin
            
            r_state_if  <= state_idle;
            r_sample_done <= 1'b1;
          end else begin
            r_sample_done <= 1'b0;
          end
        end
      endcase

      if (w_ack_sbe) begin
        r_push_pending <= 1'b0;
      end


      if (r_sample_done) begin
        if (!r_push_pending || w_ack_sbe) begin
          r_hold <= w_frame_word;
          r_push_toggle <= ~r_push_toggle;
          r_push_pending <= 1'b1;
        end else begin
          r_overflow <= 1'b1;
        end
      end
    end
  end

  // acknowledge synchronizer, link side
  always @(posedge i_ddr_clk) begin
    r_ack_sync <= {r_ack_toggle, r_ack_sync[2:1]};
  end

  always @(posedge i_sys_clk) begin
    if (i_rst_b == 1'b0) begin
      r_push_sync   <= 3'd0;
      r_ack_toggle  <= 1'b0;
      o_fifo_push   <= 1'b0;
    end else begin
      r_push_sync <= {r_push_toggle, r_push_sync[2:1]};
      o_fifo_push <= w_push_sbe;
      if (o_fifo_push) begin
        r_ack_toggle <= ~r_ack_toggle;
      end
    end
  end

endmodule
