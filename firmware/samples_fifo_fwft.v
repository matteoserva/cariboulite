/* 
MEGAFIFO:
 
  push ports -> samples_fifo_mux -> i/q swap -> queue -> queue(256) -> skid -> samples_fifo_demux -> pull ports

*/

`ifndef SAMPLES_FIFO_FWFT_V
`define SAMPLES_FIFO_FWFT_V
`include "sync_fifo_fwft.v"
`include "samples_fifo_mux.v"
`include "samples_fifo_demux.v"
`include "samples_swap_iq.v"
`include "skid_buffer_fwft.v"

module samples_fifo_fwft #(
	parameter ADDR_WIDTH = 11,		// the whole queue, not one core of two
	parameter DATA_WIDTH = 26,
	parameter AFULL_KEEP_FREE = 64
)
(
	input wire			            clk_i,
	input wire			            rst_b_i,
	input wire			            i_flush_b,		// sync clear, active low
	input wire			            i_dir,		// 0 = TX pair live, 1 = RX pair live
	input wire			            i_swap,		// 1 = I and Q exchanged on the way in

	//-------------------------------------------------------------
	// port 1 - SMI side, TX direction: smi_rx.v pushes samples in
	//-------------------------------------------------------------
	input wire			            smi_rx_wr_en_i,
	input wire [DATA_WIDTH-1:0]		smi_rx_wr_data_i,
	output wire				        smi_rx_full_o,
	output wire				        smi_rx_almost_full_o,

	//-------------------------------------------------------------
	// port 2 - LVDS side, TX direction: lvds_tx.v pulls samples out
	//-------------------------------------------------------------
	input wire			            lvds_tx_rd_en_i,
	output wire [DATA_WIDTH-1:0]	lvds_tx_rd_data_o,
	output wire				        lvds_tx_empty_o,

	//-------------------------------------------------------------
	// port 3 - LVDS side, RX direction: lvds_rx.v pushes samples in
	//-------------------------------------------------------------
	input wire			            lvds_rx_wr_en_i,
	input wire [DATA_WIDTH-1:0]		lvds_rx_wr_data_i,
	output wire				        lvds_rx_full_o,

	//-------------------------------------------------------------
	// port 4 - SMI side, RX direction: smi_tx.v pulls samples out
	//-------------------------------------------------------------
	input wire			            smi_tx_rd_en_i,
	output wire [DATA_WIDTH-1:0]	smi_tx_rd_data_o,
	output wire				        smi_tx_empty_o
);

	// second queue stage: fixed size, invisible to the push side backpressure
	localparam AUX_ADDR_WIDTH = 8;		// 256 entries
	localparam AUX_DATA_WIDTH = 26;		// one I/Q pair

	wire			            v_wr_en;
	wire [DATA_WIDTH-1:0]		v_wr_data;
	wire			            v_full;
	wire			            v_almost_full;

	// queue write data: v_wr_data with the halves exchanged when i_swap is set
	wire [DATA_WIDTH-1:0]		v_q_wr_data;

	wire			            v_rd_en;
	wire [DATA_WIDTH-1:0]		v_rd_data;
	wire			            v_empty;

	// read port of the main queue, feeding the aux queue
	wire			            v_q_empty;
	wire [DATA_WIDTH-1:0]		v_q_rd_data;

	// read port of the aux queue, one skid stage away from the demux
	wire			            v_aux_empty;
	wire [DATA_WIDTH-1:0]		v_aux_rd_data;
	wire			            v_aux_full;
	wire			            v_skid_full;

	// the two push ports and the queue write port, merged one level down
	samples_fifo_mux #(
		.DATA_WIDTH      (DATA_WIDTH)
	) u_push_mux (
		.i_dir                (i_dir),

		.smi_rx_wr_en_i       (smi_rx_wr_en_i),
		.smi_rx_wr_data_i     (smi_rx_wr_data_i),
		.smi_rx_full_o        (smi_rx_full_o),
		.smi_rx_almost_full_o (smi_rx_almost_full_o),

		.lvds_rx_wr_en_i      (lvds_rx_wr_en_i),
		.lvds_rx_wr_data_i    (lvds_rx_wr_data_i),
		.lvds_rx_full_o       (lvds_rx_full_o),

		.o_wr_en              (v_wr_en),
		.o_wr_data            (v_wr_data),
		.i_full               (v_full),
		.i_almost_full        (v_almost_full)
	);

	samples_swap_iq #(
		.DATA_WIDTH      (DATA_WIDTH)
	) u_swap (
		.i_swap              (i_swap),
		.i_data              (v_wr_data),
		.o_data              (v_q_wr_data)
	);

	// the two pull ports and the queue read port, merged one level down
	samples_fifo_demux #(
		.DATA_WIDTH      (DATA_WIDTH)
	) u_pull_demux (
		.i_dir             (i_dir),

		.lvds_tx_rd_en_i   (lvds_tx_rd_en_i),
		.lvds_tx_rd_data_o (lvds_tx_rd_data_o),
		.lvds_tx_empty_o   (lvds_tx_empty_o),

		.smi_tx_rd_en_i    (smi_tx_rd_en_i),
		.smi_tx_rd_data_o  (smi_tx_rd_data_o),
		.smi_tx_empty_o    (smi_tx_empty_o),

		.o_rd_en           (v_rd_en),
		.i_rd_data         (v_rd_data),
		.i_empty           (v_empty)
	);

	// output register stage between the aux queue and the pull mux
	skid_buffer_fwft #(
		.DATA_WIDTH      (DATA_WIDTH)
	) u_skid (
		.clk_i           (clk_i),
		.rst_b_i         (rst_b_i & i_flush_b),

		.wr_en_i         (~v_aux_empty),
		.wr_data_i       (v_aux_rd_data),
		.full_o          (v_skid_full),

		.rd_en_i         (v_rd_en),
		.rd_data_o       (v_rd_data),
		.empty_o         (v_empty)
	);

	sync_fifo_fwft #(
		.ADDR_WIDTH      (ADDR_WIDTH),
		.DATA_WIDTH      (DATA_WIDTH),
		.AFULL_KEEP_FREE (AFULL_KEEP_FREE)
	) u_queue (
		.clk          (clk_i),
		.reset_n      (rst_b_i & i_flush_b),

		.wr_en_i      (v_wr_en),
		.wr_data_i    (v_q_wr_data),

		.rd_en_i      (~v_aux_full),
		.rd_data_o    (v_q_rd_data),

		.full_o       (v_full),
		.almost_full_o(v_almost_full),
		.empty_o      (v_q_empty)
	);

	// second queue stage: fixed 256 x 26, takes what the main queue pops and feeds the skid
	sync_fifo_fwft #(
		.ADDR_WIDTH      (AUX_ADDR_WIDTH),
		.DATA_WIDTH      (AUX_DATA_WIDTH)
	) u_queue_aux (
		.clk          (clk_i),
		.reset_n      (rst_b_i & i_flush_b),

		.wr_en_i      (~v_q_empty),
		.wr_data_i    (v_q_rd_data),

		.rd_en_i      (~v_skid_full),
		.rd_data_o    (v_aux_rd_data),

		.full_o       (v_aux_full),
		.almost_full_o(),
		.empty_o      (v_aux_empty)
	);

endmodule

`endif // SAMPLES_FIFO_FWFT_V
