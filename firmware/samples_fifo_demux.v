/* 
MEGAFIFO - PULL SIDE:

  queue read port >-- smi_tx (RX)
                  \-- lvds_tx (TX)

  One queue, two readers: i_dir picks which of them owns the read port and
  the other one gets empty back. Pure routing, no state, no new logic.
*/

`ifndef SAMPLES_FIFO_DEMUX_V
`define SAMPLES_FIFO_DEMUX_V

module samples_fifo_demux #(
	parameter DATA_WIDTH = 26
)
(
	input wire			            i_dir,		// 0 = TX pair live, 1 = RX pair live

	//-------------------------------------------------------------
	// port 2 - LVDS side, TX direction: lvds_tx.v pulls samples out
	//-------------------------------------------------------------
	input wire			            tx_lvds_rd_en_i,
	output wire [DATA_WIDTH-1:0]	tx_lvds_rd_data_o,
	output wire				        tx_lvds_empty_o,

	//-------------------------------------------------------------
	// port 4 - SMI side, RX direction: smi_tx.v pulls samples out
	//-------------------------------------------------------------
	input wire			            rx_smi_rd_en_i,
	output wire [DATA_WIDTH-1:0]	rx_smi_rd_data_o,
	output wire				        rx_smi_empty_o,

	//-------------------------------------------------------------
	// read port of the queue (sync_fifo_fwft)
	//-------------------------------------------------------------
	output wire			            o_rd_en,
	input wire [DATA_WIDTH-1:0]		i_rd_data,
	input wire			            i_empty
);

	assign o_rd_en = i_dir ? rx_smi_rd_en_i : tx_lvds_rd_en_i;

	assign tx_lvds_empty_o      = i_dir ? 1'b1    : i_empty;
	assign rx_smi_empty_o       = i_dir ? i_empty : 1'b1;
	assign tx_lvds_rd_data_o    = i_rd_data;
	assign rx_smi_rd_data_o     = i_rd_data;

endmodule

`endif // SAMPLES_FIFO_DEMUX_V
