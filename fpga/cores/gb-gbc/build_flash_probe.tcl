# Builds the flash probe TEST image: the GB/GBC core plus a read-only probe of
# the FPGA's configuration flash (flash_probe/README.md). Load it into FPGA
# SRAM over JTAG only; never write it to flash. Run from this directory:
#   gw_sh build_flash_probe.tcl
# It reuses build.tcl unchanged, with four substitutions checked below. The
# last sets placement option 1: with the probe the core is too full to route
# or meet timing with option 3 (see flash_probe/README.md).
set f [open build.tcl]; set script [read $f]; close $f
set f [open src/board/evt1_x2/evt1_x2.cst]; set cst [read $f]; close $f
set f [open flash_probe/flash_probe.cst]; append cst "\n" [read $f]; close $f
file mkdir flash_probe/build
set f [open flash_probe/build/evt1_x2_flash_probe.cst w]; puts -nonewline $f $cst; close $f
set substitutions [list \
    {"src/board/evt1_x2/evt1_x2.cst"} {"flash_probe/build/evt1_x2_flash_probe.cst"} \
    {-output_base_name magic_trick_gb_gbc} {-output_base_name halcyon_gb_flash_probe} \
    {source sources.tcl} "add_file -type verilog \"flash_probe/flash_probe_define.v\"\nsource sources.tcl\nadd_file -type verilog \"flash_probe/flash_probe.sv\"" \
    {run all} "set_option -place_option 1\nrun all"]
foreach {from to} $substitutions {
    if {[string first $from $script] < 0} { error "build.tcl no longer contains: $from" }
}
eval [string map $substitutions $script]
