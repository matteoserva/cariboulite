FIFOs should have a AXI style handshake.

example port definition for a fifo:
- wr_en
- wr_data
- fifo_full
- rd_en
- rd_data
- fifo_empty


So, the writer can assert wr_en but the write is accepted only when !full.
the fifo data becomes immediately visible at output port (FWFT show-ahead behavior) when !empty.
a read is executed when !empty & rd_en.

fifo rd_data must stay stable as long as rd_en is deasserted. So rd_data can be used even in another clock domain while rd_en is deasserted. 

at rd_en assertion with !empty the rd_data is considered read (like a AXI beat), rd_data is updated the next cycle 

a write on the fifo side can take multiple clock cycles before it is visible at read side


while wr_en==1 && fifo_full==1:
   - wr_data must be held stable
   - wr_en can be deasserted. (Deviation from AXI)
   
while empty==0 && rd_en==0
   - rd_data is guaranteed stable
   - !empty is guaranteed stable as long no read is performed

while empty==1 && rd_en==1:
   - rd_data can change
   - no transaction is performed
   
IMPORTANT! on the read side the rd_en signal should never depend combinationally on empty
           on the write side, the wr_en signal should never depend combinationally on full

// --- AGENTS: Only add notes below this line, even to contradict what's above ----
## sync_fifo_fwft: how full_o is computed

`used` is a plain binary counter one bit wider than the pointers, so it can hold
DEPTH (the whole ring) and `full_o` closes on the last slot instead of one early.
Because FULL_AT is DEPTH = (1 << ADDR_WIDTH), "used_next >= FULL_AT" is exactly
bit ADDR_WIDTH of used_next - the carry out of that counter - so the flag is
written as `used_next[ADDR_WIDTH]`. Same truth table as `>=` for every value the
12-bit used_next can take, and no magnitude comparator in the flag path.

Measured on the lp1k (yosys synth_ice40 -abc2 + nextpnr, this cone alone,
ADDR_WIDTH=11): >= 131 MHz, == 115 MHz, MSB 165 MHz. The queue's LUT4 count:
>= 61, == 66, MSB 61. Top level: 1227 cells with >=, 1223 with the MSB form.

`used_next == FULL_AT` is equivalent here, but only because w_wr is gated by
full_o, which keeps used inside [0, DEPTH]; it is the same function only while
that gating holds, and it costs 5 more LUTs. Out-of-range occupancy (power-up,
a flipped bit, a later edit that widens the reachable set) makes == report not
full while >= and the MSB bit still report full, so the bit is the safer form.

almost_full_o still compares against DEPTH-AFULL_KEEP_FREE, which is not a power
of two. Measured in isolation that is not the tight cone (~155-165 MHz), and
rewriting it as a free-slot down counter compared on its top bits measured
worse (~116-122 MHz), so it stays as a plain >=.

Regression bench: firmware/tb/tb_sync_fifo_fwft.v (iverilog). It soaks the ring
from empty to hard full and asserts exactly DEPTH pushes are accepted, then runs
seeded random traffic checking that no sample is lost or swallowed and that
rd_data_o holds while !empty_o and rd_en_i is low.
