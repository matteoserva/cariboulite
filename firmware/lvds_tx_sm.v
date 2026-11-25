/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 *
 *  LVDS TX state machine, link (ddr_clk) domain.
 */
module lvds_tx_sm (
    input             i_ddr_clk,
    input             i_lvds_ready_syncd,
    input             i_data_sbe_ddr,
    input             i_bridge_empty,
    input       [3:0] i_sample_gap,
    output            o_select_data,
    output            o_parallel_load,
    output      [3:0] o_state
);

    localparam
        tx_state_init    = 4'b0000,
        tx_state_wait    = 4'b1000,
        tx_state_sync    = 4'b0001,
        tx_state_bubble  = 4'b0010,
        tx_state_tx      = 4'b0100;

    reg [7:0] r_sync_count;
    reg [3:0] r_state;
    reg       r_parallel_load;

    assign o_select_data   = r_state == tx_state_tx;
    assign o_parallel_load = r_parallel_load;
    assign o_state         = r_state;

    always @(posedge i_ddr_clk) begin
        if (i_lvds_ready_syncd == 1'b0) begin
            r_state <= tx_state_init;
            r_sync_count <= 8'd200;
            r_parallel_load <= 1'b0;
        end else begin
            r_parallel_load <= i_data_sbe_ddr;
            case (r_state)
                tx_state_init:
                    if (!i_bridge_empty) begin
                        r_state <= tx_state_sync;
                    end
                tx_state_wait:
                    if (i_data_sbe_ddr) begin
                        if (r_sync_count > 0) begin
                            r_state <= tx_state_sync;
                        end else if (i_bridge_empty == 1'b1) begin
                            r_state <= tx_state_bubble;
                        end else begin
                            r_state <= tx_state_tx;
                        end
                    end

                tx_state_sync:
                 begin
                        r_sync_count <= r_sync_count - 1;
                        r_state <= tx_state_wait;
                 end
                tx_state_bubble:
                 begin
                        r_state <= tx_state_wait;
                 end

                tx_state_tx:
                 begin
                        r_state <= tx_state_wait;
                        r_sync_count <= {4'd0,i_sample_gap};
                 end

            endcase
        end
    end
endmodule
