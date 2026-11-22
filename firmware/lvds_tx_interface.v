/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 */

`ifndef LVDS_TX_INTERFACE_V
`define LVDS_TX_INTERFACE_V

module lvds_tx_interface (
    input  wire        i_ddr_clk,
    input  wire        i_data_sbe_ddr,
    input  wire [31:0] i_frame,
    output reg  [1:0]  o_ddr_data
);

    reg [32:0] r_fifo_shift;

    always @(posedge i_ddr_clk) begin

            o_ddr_data[1:0] <= {r_fifo_shift[32], r_fifo_shift[31]};
            r_fifo_shift <= {r_fifo_shift[30:0], 2'd0};

            if(i_data_sbe_ddr) begin
                r_fifo_shift[31:0] <= i_frame;
            end

    end

endmodule // lvds_tx_interface

`endif // LVDS_TX_INTERFACE_V
