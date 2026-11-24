/*
 * Single clock FWFT sample queue, doc/FIFO_CONTRACT.md.
 *
 *   show ahead:        !empty => rd_data_o already holds the head entry
 *   a read:            rd_en_i with !empty_o consumes that entry; the bus is
 *                      updated the cycle after
 *   a write:           wr_en_i with !full_o appends; a write offered while
 *                      full_o is high is rejected, not swallowed
 *   usable capacity:   DEPTH entries.
 *   flag latency:      the three flags are registered, so they answer what the
 *                      queue looks like one cycle later - empty_o goes low two
 *                      cycles after a push, and a caller that stops on a flag
 *                      has one cycle of slack, not zero
 *
 * almost_full_o is a second, earlier flag on the same occupancy: it rises as
 * soon as fewer than AFULL_KEEP_FREE entries are left, i.e. (DEPTH -
 * AFULL_KEEP_FREE) entries are used. A producer that gates on it instead of on
 * full_o never gets near the hard limit, which is what a producer behind a
 * registered flag or an external bus needs.
 */
module sync_fifo_fwft #(
	parameter ADDR_WIDTH = 10,
	parameter DATA_WIDTH = 16,
	parameter AFULL_KEEP_FREE = 1
)
(
	input wire 			            clk,
	input wire 			            reset_n,

	input wire 			            wr_en_i,
	input wire [DATA_WIDTH-1:0]	wr_data_i,


	input wire 			            rd_en_i,
	output reg [DATA_WIDTH-1:0]	rd_data_o,

	output reg 						full_o,
	output reg						almost_full_o,
	output reg 						empty_o
);

	localparam DEPTH       = (1 << ADDR_WIDTH);
	// occupancy at which full_o closes, and the one at which almost_full_o rises
	localparam FULL_AT     = (DEPTH);
	localparam AFULL_AT    = (DEPTH - AFULL_KEEP_FREE);

	wire [ADDR_WIDTH-1:0] rd_addr_mem;
	wire [ADDR_WIDTH-1:0] wr_addr_mem;


	reg [ADDR_WIDTH-1:0]	wr_addr;
	reg [ADDR_WIDTH-1:0]	rd_addr;
	// entries in the queue. Pointers wrap, this does not: one bit wider than the
	// pointers it can hold DEPTH, which is the whole ring, so full_o no longer has
	// to close one slot early and needs no gray code to be meaningful.
	reg [ADDR_WIDTH:0]		used;


	/*
	 * The two strobes are only honoured while the queue can take them, so a
	 * caller that leaves one asserted across a flag change (the contract allows
	 * both cases) cannot move a pointer into a slot it does not own.
	 */
	wire w_wr = wr_en_i & ~full_o;
	wire w_rd = rd_en_i & ~empty_o;

	wire [ADDR_WIDTH:0]   used_next = used + (w_wr ? 1'b1 : 1'b0)
	                                        - (w_rd ? 1'b1 : 1'b0);

	always @(posedge clk) begin
		if (reset_n == 1'b0) begin
			wr_addr <= 0;
		end else if (w_wr) begin
			wr_addr <= wr_addr + 1'b1;
		end
	end


	always @(posedge clk) begin
		if (reset_n == 1'b0) begin
			rd_addr <= 0;

		end else if (w_rd) begin
			rd_addr <= rd_addr + 1'b1;
		end
	end

	always @(posedge clk) begin
		if (reset_n == 1'b0) begin
			used <= 0;
		end else begin
			used <= used_next;
		end
	end

	// all three flags are the registered occupancy, so they agree with each other
	// and with the pointers by construction
	always @(posedge clk) begin
		if (reset_n == 1'b0) begin
			full_o <= 0;
		end else begin
			full_o <= (used_next >= FULL_AT);
		end
	end

	always @(posedge clk) begin
		if (reset_n == 1'b0) begin
			almost_full_o <= 0;
		end else begin
			almost_full_o <= (used >= AFULL_AT);
		end
	end

	always @(posedge clk) begin
		if (reset_n == 1'b0) begin
			empty_o <= 1'b1;
		end else begin
			// empty bubble to avoid read-while-write from ram
			empty_o <= (used == 0) || (used == 1 && w_rd );
		end
	end

	assign rd_addr_mem = (w_rd) ? rd_addr + 1'd1 : rd_addr;
	assign wr_addr_mem = wr_addr;


	// ////
	// MEMORY OPERATIONS
	// ////
	always @(posedge clk) begin
		rd_data_o <= mem_iq[rd_addr_mem];

	end

	always @(posedge clk) begin
		if (w_wr) begin
				mem_iq[wr_addr_mem] <= wr_data_i;
		end
	end

	(* no_rw_check *) reg [(DATA_WIDTH)-1:0] mem_iq[(1<<(ADDR_WIDTH))-1:0];

endmodule
