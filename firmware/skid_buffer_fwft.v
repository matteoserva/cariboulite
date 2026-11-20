
`ifndef SKID_BUFFER_FWFT_V
`define SKID_BUFFER_FWFT_V

module skid_buffer_fwft #(
	parameter DATA_WIDTH = 26
)
(
	input  wire                  clk_i,
	input  wire                  rst_b_i,    // sync clear, active low

	input  wire                  wr_en_i,
	input  wire [DATA_WIDTH-1:0] wr_data_i,
	output wire                  full_o,

	input  wire                  rd_en_i,
	output wire [DATA_WIDTH-1:0] rd_data_o,
	output wire                  empty_o
);

	reg [DATA_WIDTH-1:0] out_reg;
	reg [DATA_WIDTH-1:0] buf_reg;
	reg                  out_v; // out valid
	reg                  buf_v; // buf valid


	wire w_out_load = (~out_v) | rd_en_i; // o vuoto o si sta svuotando

	assign full_o     = rst_b_i? buf_v: 1'b1;
	assign empty_o    = ~out_v;       
	assign rd_data_o  = out_reg;

	always @(posedge clk_i) begin
		if (rst_b_i == 1'b0) begin
			out_v  <= 1'b0;
			buf_v  <= 1'b0;
		end else begin
			out_v  <= wr_en_i | buf_v | (out_v & ~rd_en_i);
			buf_v  <= (~rd_en_i) & (buf_v | (wr_en_i & out_v) );
		end
	end

	// Data registers intentionally unreset to save area/routing; valid bits guard reads
	always @(posedge clk_i) begin
		if (w_out_load) begin
			out_reg <= buf_v ?  buf_reg : wr_data_i;
		end
	end

	always @(posedge clk_i) begin
		if (~buf_v) begin
			buf_reg <= wr_data_i;
		end
	end

endmodule

`endif // SKID_BUFFER_FWFT_V
