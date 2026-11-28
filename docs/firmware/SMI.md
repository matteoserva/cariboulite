running at 500/4 mhz, 8 ns per beat.
a beat is setup+strobe+hold. pace is effectively 0 because external dreq

timing settings settings for setup/strobe/hold (pace)
write: 3/2/1 (1)
read:  2/3/1 (1)

The pace time should be ignored, its effective value is 0 because the FPGA sends DMA requests

SMI signals (Raspberry -> FPGA) :
2 control signals from raspberry:
- i_smi_swe_srw: goes down when writing. can be sampled on negedge or posedge
- i_smi_soe_se: goes down when reading. the fpga must fill before or at negedge. raspberry reads on positive edge

IMPORTANT! The DMA req signal is for both read and write, the other signal is ACK (see below)

SMI signals, dma requests:
Some external documentation is wrong.
The correct info:
There is only one DMA REQ signal, used to request a write or read depending on configuration.
The second signal is a ACK, not used in current implementation.

TIMINGS:
- during a write (raspberry to fpga) the data signals are valid from the beginning of the setup period
to the end of hold period. sampling at the end of the strobes gives the best margin
- during a read the data should be valid during the strobe period. the raspberry samples at the end of the strobe.
  updating the data at the beginning of the strobe can work but it'd better to update it before

the dma req seems to work properly only if it is updated every 2 beats
