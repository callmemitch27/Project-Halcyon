cmake_minimum_required(VERSION 3.22)

# Trade partner: plays the other end of the link cable in Pokemon Crystal's
# Trade Center. trade_wire.c is the party and its blocks,
# trade_link.c what is said when, trade_session.c the FPGA bridge. Portable C.
idf_component_register(
    SRCS "trade_wire.c" "trade_link.c" "trade_session.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES cwl
)
