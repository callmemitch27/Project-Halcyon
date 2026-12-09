// Read first by build_flash_probe.tcl: turns on the flash probe in top.v and
// system_monitor.sv. The normal build (build.tcl) never reads this file.
`define HALCYON_FLASH_PROBE
