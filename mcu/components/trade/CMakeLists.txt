cmake_minimum_required(VERSION 3.22)

# Trade partner: plays the other end of the link cable in Pokemon Crystal's
# Trade Center. trade_wire.c is the party and its blocks,
# trade_link.c what is said when, trade_session.c the FPGA bridge, trade_deal.c
# what is given, trade_pk2.c files. Portable C.
# trade_data.c holds all facts about species and moves. Without that one file,
# trade_make.c and the menu's creator are left out.
set(MAKE_SRCS)
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/trade_data.c")
    set(MAKE_SRCS "trade_data.c" "trade_make.c")
endif()
idf_component_register(
    SRCS "trade_wire.c" "trade_link.c" "trade_session.c" "trade_deal.c" "trade_pk2.c" ${MAKE_SRCS}
    INCLUDE_DIRS "."
    PRIV_REQUIRES cwl
)
if(MAKE_SRCS)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC TRADE_HAS_DATA=1)
endif()
