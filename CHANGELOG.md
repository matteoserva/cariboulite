
## common
- Full TX support
- support cross-compilation from host
- rewrote entire build system 

## firmware

- single megafifo shared for all paths (2304x26, 0.5ms at 4Msps) 
- transmission fixed
- proper swapping of I/Q for different channels
- rewrite of smi slave interface to handle faster rates without losses
- most of the modules moved to sys_clk domain

## driver
- SMI transfer is now re-armed from a interrupt
- DMA rearmed via callbacks
- DMA using bounce buffers allocated by SMI
- sample framing done in the driver
- dma via scatter gather
- tx flush 
- adjusted SMI timings to increase performance

## software
- rx_test for reception
- tx_test for transmission
- flash_fpga tool
- soapy api
- removed dependency from IIR at the cost of removing rates under 400KS/s (can be eventually added later)
