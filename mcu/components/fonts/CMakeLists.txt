cmake_minimum_required(VERSION 3.22)

idf_component_register(
    SRCS "fingfai.c"
    PRIV_REQUIRES lvgl
)
