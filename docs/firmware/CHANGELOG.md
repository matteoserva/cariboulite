
## transmission_fix — vs. the original project

Makes transmit actually work, and turns the tree into something that can be
built and flashed from an x86 host.

- **TX datapath made functional**: new `smi_rx.v` , `lvds_tx.v`
- **FIFO rewrite**: Two 2048-entry FIFOs (one per direction), 16-bit words
- **Clocking**: moving some modules to sys_clk domain

---

## performance_improvement — vs. transmission_fix

- single megafifo, muxed between directions, 2048x26 bits
- most of the modules moved to sys_clk domain

