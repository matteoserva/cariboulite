/* 
MEGAFIFO - PUSH SIDE:

  smi_rx (TX)  \
                >-- queue write port
  lvds_rx (RX) /

  One queue, two writers: i_dir picks which of them owns the write port and
  the other one gets full back. Pure routing, no state, no new logic.
*/

`ifndef SAMPLES_FIFO_MUX_V
`define SAMPLES_FIFO_MUX_V

module samples_fifo_mux #(
	parameter DATA_WIDTH = 26
)
(
	input wire			            i_dir,		// 0 = TX pair live, 1 = RX pair live

	//-------------------------------------------------------------
	// port 1 - SMI side, TX direction: smi_rx.v pushes samples in
	//-------------------------------------------------------------
	input wire			            smi_rx_wr_en_i,
	input wire [DATA_WIDTH-1:0]		smi_rx_wr_data_i,
	output wire				        smi_rx_full_o,
	output wire				        smi_rx_almost_full_o,

	//-------------------------------------------------------------
	// port 3 - LVDS side, RX direction: lvds_rx.v pushes samples in
	//-------------------------------------------------------------
	input wire			            lvds_rx_wr_en_i,
	input wire [DATA_WIDTH-1:0]		lvds_rx_wr_data_i,
	output wire				        lvds_rx_full_o,

	//-------------------------------------------------------------
	// write port of the queue (sync_fifo_fwft)
	//-------------------------------------------------------------
	output wire			            o_wr_en,
	output wire [DATA_WIDTH-1:0]	o_wr_data,
	input wire			            i_full,
	input wire			            i_almost_full
);

	assign o_wr_en   = i_dir ? lvds_rx_wr_en_i   : smi_rx_wr_en_i;
	assign o_wr_data = i_dir ? lvds_rx_wr_data_i : smi_rx_wr_data_i;

	assign smi_rx_full_o         = i_dir ? 1'b1      : i_full;
	assign smi_rx_almost_full_o  = i_dir ? 1'b1      : i_almost_full;
	assign lvds_rx_full_o        = i_dir ? i_full    : 1'b1;

endmodule

`endif // SAMPLES_FIFO_MUX_V
