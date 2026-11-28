module smi_ctrl
(
    input               i_rst_b,
    input               i_sys_clk,        // FPGA Clock

    input [4:0]         i_ioc,
    input [7:0]         i_data_in,
    output reg [7:0]    o_data_out,
    input               i_cs,
    input               i_fetch_cmd,
    input               i_load_cmd,

    // FIFO STATUS ONLY
    input               i_rx_fifo_empty,
    input               i_tx_fifo_full,
    input               i_smi_test,

    // CONFIGURATION
    output              o_channel,
    output              o_dir,
    output              o_fifo_flush_b);

    // ---------------------------------

    // MODULE SPECIFIC IOC LIST
    // ---------------------------------
    localparam
        ioc_module_version  = 5'b00000,     // read only
        ioc_fifo_status     = 5'b00001,     // read-only
        ioc_channel_select  = 5'b00010,
        ioc_dir_select      = 5'b00011;

    // ---------------------------------
    // MODULE SPECIFIC PARAMS
    // ---------------------------------
    localparam
        module_version  = 8'b00000001;

    // ---------------------------------------
    // MODULE CONTROL
    // ---------------------------------------
    assign o_channel = r_channel;
    assign o_dir     = r_dir;

    reg r_channel;
    reg r_dir;

    always @(posedge i_sys_clk or negedge i_rst_b)
    begin
        if (i_rst_b == 1'b0) begin
            r_dir <= 1'b0;
            r_channel <= 1'b0;
        end else begin
            if (i_cs == 1'b1) begin
                //=============================================
                // READ OPERATIONS
                //=============================================
                if (i_fetch_cmd == 1'b1) begin
                    case (i_ioc)
                        //----------------------------------------------
                        ioc_module_version: o_data_out <= module_version; // Module Version

                        //----------------------------------------------
                        // bits [7:4] reserved: they read 0, which is what the
                        // overlapping [7:4] and [4] writes of the older body
                        // resolved to (last write won), and what the software
                        // struct calls reserved
                        ioc_fifo_status: o_data_out <= {4'b0000,
                                                        i_smi_test,
                                                        r_channel,
                                                        i_tx_fifo_full,
                                                        i_rx_fifo_empty};
                    endcase
                end
                //=============================================
                // WRITE OPERATIONS
                //=============================================
                else if (i_load_cmd == 1'b1) begin
                    case (i_ioc)
                        //----------------------------------------------
                        ioc_channel_select: begin
                            r_channel <= i_data_in[0];
                        end
                        //----------------------------------------------
                        ioc_dir_select: begin
                            r_dir <= i_data_in[0];
                        end
                    endcase
                end
            end
        end
    end

  // One flush pulse on the change edge of the direction bit: the live queue
  // changes hands, and whatever the idle side still carries is stale by then.
  reg r_smi_data_direction_sync;
  reg [2:0] r_fifo_flush_count;
  assign o_fifo_flush_b = (r_fifo_flush_count == 3'd0);

  always @(posedge i_sys_clk) begin
    if (i_rst_b == 1'b0) begin
      r_smi_data_direction_sync <= 1'b0;
      r_fifo_flush_count <= 3'd0;
    end else begin
      r_smi_data_direction_sync <= r_dir;
      if (r_dir != r_smi_data_direction_sync) begin
        r_fifo_flush_count <= 3'd3;
      end else if (r_fifo_flush_count != 3'd0) begin
        r_fifo_flush_count <= r_fifo_flush_count - 3'd1;
      end
    end
  end


endmodule // smi_ctrl
