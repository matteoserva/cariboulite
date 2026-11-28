/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 *
 */

module lvds_rx_interface #(
    parameter INVERT = 1'b0  // 1 when the constrained pin is the 'n' side of the pair
) (
    input        i_d0,        // D_IN_0 of the pair's SB_IO, the 0 degree half
    input        i_d1,        // D_IN_1 of that same SB_IO, the 180 degree half
    output [1:0] o_ddr_data   // {0 degree, 180 degree}, corrected for line polarity
);

  assign o_ddr_data = INVERT ? {~i_d0, ~i_d1} : {i_d0, i_d1};

endmodule
