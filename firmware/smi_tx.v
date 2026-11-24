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
    reg r_fifo_pull;
    reg r_fifo_pull_1;
    reg r_fifo_pull_2;
    reg w_fifo_pull_trigger;

    wire soe_and_reset;
    assign soe_and_reset = i_rst_b & i_smi_soe_se;
	wire w_smi_read_req;
	assign w_smi_read_req = (!i_rx_fifo_empty) || (int_cnt_rx[1:0] == 2'b10);
    assign o_smi_read_req = r_smi_read_req;
    assign o_rx_fifo_pull = (r_fifo_pull_1 ^ r_fifo_pull) ;

	reg       r_smi_read_req;
	always @(posedge i_sys_clk or negedge i_rst_b) begin
		  if (i_rst_b == 1'b0) begin
			  r_smi_read_req       <= 1'b0;
		  end else begin
			  r_smi_read_req       <= w_smi_read_req;
		  end
	end

    reg [31:0]       r_rx_fifo_pulled_data;
    
    always @(negedge soe_and_reset)
    begin
        if (i_rst_b == 1'b0) begin
            int_cnt_rx <= 5'd0;
            w_fifo_pull_trigger <= 1'b0;
        end else begin
            
            case (int_cnt_rx[1:0])
                2'b00: begin
                    o_smi_data_out <= {i_rx_fifo_pulled_data[17:13], 2'b00, 1'b1};
                    r_rx_fifo_pulled_data <=
                        {i_rx_fifo_pulled_data[12:0], 3'b000,
                         i_rx_fifo_pulled_data[25:13],3'b001};
                    w_fifo_pull_trigger <= ~w_fifo_pull_trigger;
                end
                
                2'b01: begin
                    o_smi_data_out <= r_rx_fifo_pulled_data[15:8];
                end
                
                2'b10: begin
                    o_smi_data_out <= r_rx_fifo_pulled_data[23:16];
                end
                
                default: begin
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
