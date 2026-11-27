# CaribouLite Software
Containing all the software side for:
- `libcariboulite`: SDR APIs library - including SoapySDR
- `devicetrees`: linux device-trees overlays sources and binaries
- `utils`: various utilities
- `flash_fpga`: FPGA .bin uploader (test-app [3]->[2] flow as a tool,
  see [flash_fpga/README.md](flash_fpga/README.md))
- `tx_test`: TX stream tester (never flashes; CDONE-checked,
  see [tx_test/README.md](tx_test/README.md))
- `rx_test`: RX stream tester (never flashes; CDONE-checked,
  see [rx_test/README.md](rx_test/README.md))
  The three tools link the shared `libcariboulite.so` with a `$ORIGIN` RUNPATH
  (`cmake/cariboulite-link.cmake`), so they run straight from `release/`.
- `examples`: Example code - mainly C/C++ and python. Coming soon!

# License
<a rel="license" href="http://creativecommons.org/licenses/by/4.0/"><img alt="Creative Commons License" style="border-width:0" src="https://i.creativecommons.org/l/by/4.0/88x31.png" /></a><br />This work is licensed under a <a rel="license" href="http://creativecommons.org/licenses/by/4.0/">Creative Commons Attribution 4.0 International License</a>.