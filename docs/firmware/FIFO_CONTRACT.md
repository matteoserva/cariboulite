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

