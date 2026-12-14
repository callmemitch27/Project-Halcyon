cmake_minimum_required(VERSION 3.22)

# Wireless link cable: the CWL2 protocol core (cwl_proto.c, from Shiny Relay
# 1.1.15), its local-radio framing (cwl_lx.c, Shiny Relay f38b41d), Halcyon's
# FPGA / LAN glue (cwl_bridge.c) and the four-player adapter (dmg07.c). Portable C.
idf_component_register(
    SRCS "cwl_proto.c" "cwl_bridge.c" "cwl_lx.c" "dmg07.c"
    INCLUDE_DIRS "."
)
