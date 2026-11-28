`ifndef SAMPLES_SWAP_IQ_V
`define SAMPLES_SWAP_IQ_V

module samples_swap_iq #(
	parameter DATA_WIDTH = 26,					// 13 + 13 for I and Q
	parameter HALF_WIDTH = DATA_WIDTH / 2
)
(
	input wire					i_swap,		// 1 = exchange I and Q, 0 = pass through

	//-------------------------------------------------------------
	// sample in:  I in [DATA_WIDTH-1:HALF_WIDTH], Q in [HALF_WIDTH-1:0]
	//-------------------------------------------------------------
	input wire [DATA_WIDTH-1:0]	i_data,

	//-------------------------------------------------------------
	// sample out: same width, halves swapped when i_swap is set
	//-------------------------------------------------------------
	output wire [DATA_WIDTH-1:0]	o_data
);

	assign o_data = i_swap ? {i_data[HALF_WIDTH-1:0], i_data[DATA_WIDTH-1:HALF_WIDTH]}
	                       : i_data;

endmodule

`endif // SAMPLES_SWAP_IQ_V
