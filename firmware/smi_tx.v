/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 *
 *  RX queue => SMI byte stream.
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
    output [7:0]        o_smi_data_out,
    output              o_smi_read_req,
    input               i_smi_test);

    reg [1:0] int_cnt_rx;
    reg [2:0] r_fifo_synchronizer;
    reg w_fifo_pull_trigger;

    reg [23:0] r_rx_fifo_pulled_data;

    assign o_rx_fifo_pull = (r_fifo_synchronizer[2] ^ r_fifo_synchronizer[1]);

    reg r_bypass_data;
    reg r_bypass_req;

    assign o_smi_data_out = r_bypass_data ? r_rx_fifo_pulled_data[7:0]
                                     : {i_rx_fifo_pulled_data[17:13], 2'b00, 1'b1};

    assign o_smi_read_req = r_bypass_req ? 1'b1 : ~i_rx_fifo_empty;



    always @(negedge i_rst_b or posedge i_smi_soe_se)
    begin
        if (i_rst_b == 1'b0) begin
            int_cnt_rx <= 2'd0;
            w_fifo_pull_trigger <= 1'b0;
            r_bypass_data <= 1'b0;
            r_bypass_req <= 1'b0;
        end else begin
            r_bypass_req <= 1'b0;
            case (int_cnt_rx[1:0]) 
                2'b00: begin
                    r_bypass_data <= 1'b1;
                end

                2'b01: begin
                    r_bypass_req <= 1'b1;
                end

                2'b10: begin
                   r_bypass_req <= 1'b0;
                end

                default: begin
                    r_bypass_data <= 1'b0;
                end 
                
            endcase



            if (int_cnt_rx[1:0] == 2'd0) begin
                r_rx_fifo_pulled_data <= {i_rx_fifo_pulled_data[12:5],
                                          i_rx_fifo_pulled_data[4:0], 3'b000,
                                          i_rx_fifo_pulled_data[25:18]};
                w_fifo_pull_trigger <= ~w_fifo_pull_trigger;
               
            end else begin
                 r_rx_fifo_pulled_data <= {1'b0, r_rx_fifo_pulled_data[23:8]};
            end

            int_cnt_rx <= int_cnt_rx + 1;
        end
    end

    always @(posedge i_sys_clk)
    begin
        if (i_rst_b == 1'b0) begin
            r_fifo_synchronizer <= 3'b000;
        end else begin
            r_fifo_synchronizer <= {r_fifo_synchronizer[1:0], w_fifo_pull_trigger};
        end
    end

endmodule // smi_tx
