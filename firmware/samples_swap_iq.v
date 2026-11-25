/*
SAMPLES I/Q SWAP:

  one complex sample word in, one complex sample word out, with the I and Q
  halves exchanged when i_swap is high. The word layout is the one the rest of
  the datapath uses (see samples_fifo_mux.v / smi_rx.v): I in the upper half,
  Q in the lower half, 13 bits each in the default 26 bit configuration.

  Pure combinational, no state, no latency: it can sit on either side of the
  queue or of the cdc bridges without changing their timing contract.
*/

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
