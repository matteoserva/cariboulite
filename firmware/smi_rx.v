/*
 *  Contribution by matteo serva
 *  https://github.com/matteoserva
 */

module smi_rx
(
    input               i_rst_b,
    input               i_sys_clk,        // FPGA Clock



    
    output              o_tx_fifo_push,
    output reg [25:0]   o_tx_fifo_pushed_data,
    input               i_tx_fifo_full,
    input               i_tx_fifo_almost_full,


    input               i_smi_swe_srw,
    input [7:0]         i_smi_data_in,
    output              o_smi_write_req
    );

    reg o_cond_tx;
    
    // -----------------------------------------
    // TX SIDE
    // -----------------------------------------
    localparam
        tx_state_first  = 2'b00,
        tx_state_second = 2'b01,
        tx_state_third  = 2'b10,
        tx_state_fourth = 2'b11;

    reg [12:0] r_i13;        // I[15:3], assembled over the first two bytes
    reg [4:0] r_mark_low;    // I[7:3] or Q[7:3], held across one byte
    reg [1:0] tx_reg_state;
    reg modem_tx_ctrl;
    reg cond_tx_ctrl;
    reg [2:0] r_fifo_push_toggle_sync;  // w_fifo_push_toggle, in the sys_clk domain
    reg w_fifo_push_toggle;
    wire swe_and_reset;
    
    assign o_smi_write_req = !i_tx_fifo_almost_full;
    assign o_tx_fifo_push = (r_fifo_push_toggle_sync[2] ^ r_fifo_push_toggle_sync[1]);
    assign swe_and_reset = i_rst_b & i_smi_swe_srw;

    always @(negedge swe_and_reset)
    begin
        if (i_rst_b == 1'b0) begin
            tx_reg_state <= tx_state_first;
            w_fifo_push_toggle <= 1'b0;
            r_i13 <= 13'd0;
            r_mark_low <= 5'd0;
            o_tx_fifo_pushed_data <= 26'h000000;
            modem_tx_ctrl <= 1'b0;
            cond_tx_ctrl <= 1'b0;
            //cnt <= 0;
        end else begin
            case (tx_reg_state)
                //----------------------------------------------
                tx_state_first: 
                begin
                    if (i_smi_data_in[0] == 1'b1) begin
                        r_mark_low <= i_smi_data_in[7:3];
                        // the flags the packed variant of the host format would
                        // carry; the active host format (0xfffefffe | 1) puts real
                        // I data in these two bits, so this is a hook, nothing more
                        modem_tx_ctrl <= i_smi_data_in[6];
                        cond_tx_ctrl <= i_smi_data_in[5];
                        tx_reg_state <= tx_state_second;
                    end else begin
                        // if from some reason we are in the first byte stage and we got
                        // a byte without '1' on its MSB, that means that we are not synced
                        // so push a "sync" word into the modem.
                        cond_tx_ctrl <= 1'b0;
                        modem_tx_ctrl <= 1'b0;
                    end
                end
                //----------------------------------------------
                tx_state_second: 
                begin
                        // I[15:3] complete, keep it until the Q half is
                        r_i13 <= {i_smi_data_in[7:0], r_mark_low};
                        tx_reg_state <= tx_state_third;
                end
                //----------------------------------------------
                tx_state_third: 
                begin
                    if (i_smi_data_in[0] == 1'b0) begin
                        r_mark_low <= i_smi_data_in[7:3];
                        tx_reg_state <= tx_state_fourth;
                    end else begin
                        // marker where the third byte should be: out of step, restart
                        tx_reg_state <= tx_state_first;
                    end
                    
                end
                //----------------------------------------------
                tx_state_fourth: 
                begin
                        // one complex sample, 13 bits per component, I in the upper
                        // half: the LVDS frame sends I first, on the I sync bits
                        o_tx_fifo_pushed_data <= {r_i13, i_smi_data_in[7:0], r_mark_low};
                        w_fifo_push_toggle <= ~w_fifo_push_toggle;
                        o_cond_tx <= cond_tx_ctrl;
                        tx_reg_state <= tx_state_first;
                end
            endcase
        end
    end
    
    always @(posedge i_sys_clk)
    begin
        if (i_rst_b == 1'b0) begin
            r_fifo_push_toggle_sync <= 3'b000;
        end else begin
            r_fifo_push_toggle_sync <= {r_fifo_push_toggle_sync[1:0], w_fifo_push_toggle};
        end
    end

endmodule // smi_ctrl
