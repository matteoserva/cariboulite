
`ifndef CDC_BRIDGE_FWFT_V
`define CDC_BRIDGE_FWFT_V

module cdc_bridge #(
	parameter DATA_WIDTH = 26
)
(
	// ---- write domain ----
	input  wire                     i_wr_clk,
	input  wire                     i_wr_rst_b,
	input  wire                     i_wr_en,
	input  wire [DATA_WIDTH-1:0]    i_wr_data,
	output wire                     o_full,

	// ---- read domain ----
	input  wire                     i_rd_clk,
	input  wire                     i_rd_rst_b,
	input  wire                     i_rd_en,
	output wire [DATA_WIDTH-1:0]    o_rd_data,
	output wire                     o_empty
);

	
	reg  [DATA_WIDTH-1:0]   r_data = {DATA_WIDTH{1'b0}};

	/* one flip per transaction, so matching toggles means an idle bridge */
	reg                     r_wr_toggle = 1'b0;   // flips on every accepted write
	reg                     r_rd_toggle = 1'b0;   // flips on every accepted read (acknowledge)

	
	reg  [1:0]              r_rd_sync = 2'b00;    
	reg  [1:0]              r_wr_sync = 2'b00;    // r_wr_toggle synced into the write domain

	wire                    w_fifo_full;
	wire                    w_fifo_empty;

	/* ---- write domain ---- */

	// the acknowledge of the reader, settled here
	always @(posedge i_wr_clk) begin
		r_rd_sync <= {r_rd_toggle, r_rd_sync[1]};
	end

	assign w_fifo_full = r_wr_toggle != r_rd_sync[0];

	wire   w_wr_accept = i_wr_en & ~w_fifo_full;

	always @(posedge i_wr_clk) begin
		if (w_wr_accept) begin
			r_data      <= i_wr_data;
			r_wr_toggle <= ~r_wr_toggle;
		end
	end

	assign o_full = i_wr_rst_b ? w_fifo_full : 1'b0;

	/* ---- read domain ---- */

	// the write of the producer, settled here
	always @(posedge i_rd_clk) begin
		r_wr_sync <= {r_wr_toggle, r_wr_sync[1]};
	end

	assign w_fifo_empty = r_rd_toggle == r_wr_sync[0];

	wire   w_rd_accept = i_rd_en & ~w_fifo_empty;

	always @(posedge i_rd_clk) begin
		if (w_rd_accept) begin
			r_rd_toggle <= ~r_rd_toggle;
		end
	end

	assign o_rd_data = r_data;
	assign o_empty   = i_rd_rst_b ? w_fifo_empty : 1'b1;

endmodule

`endif // CDC_BRIDGE_FWFT_V
