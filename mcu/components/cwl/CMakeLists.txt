cmake_minimum_required(VERSION 3.22)

# Wireless link cable: the CWL2 protocol core (cwl_proto.c, from Shiny Relay
# 1.1.15) and Halcyon's FPGA / LAN glue (cwl_bridge.c). Portable C.
idf_component_register(
    SRCS "cwl_proto.c" "cwl_bridge.c"
    INCLUDE_DIRS "."
)
