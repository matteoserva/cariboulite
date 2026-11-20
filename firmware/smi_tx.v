/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 *
 */

module smi_tx
(
    input               i_rst_b,
    input               i_sys_clk,        // FPGA Clock

    // FIFO INTERFACE
    output              o_rx_fifo_pull,
    input [25:0]        i_rx_fifo_pulled_data,
    input               i_rx_fifo_empty,

    // SMI INTERFACE
    input               i_smi_soe_se,
    output reg [7:0]    o_smi_data_out,
    output              o_smi_read_req,
    input               i_smi_test);

    reg [4:0] int_cnt_rx;
    reg [7:0] r_smi_test_count;
    reg r_fifo_pull;
    reg r_fifo_pull_1;
    reg r_fifo_pull_2;
    reg w_fifo_pull_trigger;

    wire soe_and_reset;
    assign soe_and_reset = i_rst_b & i_smi_soe_se;
    assign o_smi_read_req = (!i_rx_fifo_empty) || i_smi_test;
    assign o_rx_fifo_pull = (r_fifo_pull_1 ^ r_fifo_pull) && !i_rx_fifo_empty;

    reg [31:0]       r_rx_fifo_pulled_data;
    
    always @(negedge soe_and_reset)
    begin
        if (i_rst_b == 1'b0) begin
            int_cnt_rx <= 5'd0;
            r_smi_test_count <= 8'h56;
            r_rx_fifo_pulled_data <= 32'h00000000;
            w_fifo_pull_trigger <= 1'b0;
        end else begin
            
            case (int_cnt_rx[1:0])
                2'b00: begin
                    // Q half, low byte: payload bits 6:0 over the forced zero
                    o_smi_data_out <= {i_rx_fifo_pulled_data[6:0], 1'b0};
                    r_rx_fifo_pulled_data <=
                        {2'b10, i_rx_fifo_pulled_data[25:13], 1'b0,
                         2'b01, i_rx_fifo_pulled_data[12:0],  1'b0};
                    w_fifo_pull_trigger <= ~w_fifo_pull_trigger;
                end
                
                2'b01: begin
                    // Q half, high byte: the 2'b01 sync over payload bits 12:7
                    o_smi_data_out <= r_rx_fifo_pulled_data[15:8];
                end
                
                2'b10: begin
                    // I half, low byte
                    o_smi_data_out <= r_rx_fifo_pulled_data[23:16];
                end
                
                default: begin
                    // I half, high byte: the 2'b10 sync over payload bits 12:7
                    o_smi_data_out <= r_rx_fifo_pulled_data[31:24];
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
