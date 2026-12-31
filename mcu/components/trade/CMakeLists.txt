cmake_minimum_required(VERSION 3.22)

# Trade partner: plays the other end of the link cable in Pokemon Crystal's
# Trade Center. trade_wire.c is the party and its blocks. Portable C.
idf_component_register(
    SRCS "trade_wire.c"
    INCLUDE_DIRS "."
)
