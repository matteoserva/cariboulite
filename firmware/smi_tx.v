/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 *
 *  SMI read path: the FPGA => host direction. Takes 16 bit samples out of the
 *  RX queue on w_clock_sys and clocks them byte by byte onto the SMI data bus
 *  on the falling edge of soe/se, two bytes per SMI read cycle.
 *  (Moved out of smi_ctrl.v - logic unchanged.)
 */

module smi_tx
(
    input               i_rst_b,
    input               i_sys_clk,        // FPGA Clock

    // FIFO INTERFACE
    output              o_rx_fifo_pull,
    input [15:0]        i_rx_fifo_pulled_data,
    input               i_rx_fifo_empty,

    // SMI INTERFACE
    input               i_smi_soe_se,
    output reg [7:0]    o_smi_data_out,
    output              o_smi_read_req,
    input               i_smi_test);

    reg [4:0] int_cnt_rx;
    reg [7:0] r_smi_test_count;
    reg [31:0] r_fifo_pulled_data;
    reg r_fifo_pull;
    reg r_fifo_pull_1;
    reg r_fifo_pull_2;
    reg w_fifo_pull_trigger;

    wire soe_and_reset;
    assign soe_and_reset = i_rst_b & i_smi_soe_se;
    assign o_smi_read_req = (!i_rx_fifo_empty) || i_smi_test;
    assign o_rx_fifo_pull = (r_fifo_pull_1 ^ r_fifo_pull) && !i_rx_fifo_empty;

    reg [7:0]        r_rx_fifo_pulled_data;
    
    always @(negedge soe_and_reset)
    begin
        if (i_rst_b == 1'b0) begin
            int_cnt_rx <= 5'd0;
            r_smi_test_count <= 8'h56;
            r_fifo_pulled_data <= 32'h00000000;
        end else begin
            
            case (int_cnt_rx[1:0])
                2'b00: begin
                    o_smi_data_out <= i_rx_fifo_pulled_data[7:0];
                    w_fifo_pull_trigger <= 1'b1;
                    r_rx_fifo_pulled_data <= i_rx_fifo_pulled_data[15:8];
                end
                
                2'b01: begin
                    o_smi_data_out <= r_rx_fifo_pulled_data;
                end
                
                2'b10: begin
                    o_smi_data_out <= i_rx_fifo_pulled_data[7:0];
                    w_fifo_pull_trigger <= 1'b0;
                    r_rx_fifo_pulled_data <= i_rx_fifo_pulled_data[15:8];
                end
                
                default: begin
                    o_smi_data_out <= r_rx_fifo_pulled_data;
                    
                end
            
            endcase
            int_cnt_rx <= int_cnt_rx + 1;
            
                
            

        end
    end

    always @(posedge i_sys_clk)
    begin
        if (i_rst_b == 1'b0) begin
            r_fifo_pull <= 1'b0;
            r_fifo_pull_1 <= 1'b0;
            
        end else begin
            r_fifo_pull <= w_fifo_pull_trigger;
            r_fifo_pull_1 <= r_fifo_pull;
            r_fifo_pull_2 <= r_fifo_pull_1;
        end
    end

endmodule // smi_tx
