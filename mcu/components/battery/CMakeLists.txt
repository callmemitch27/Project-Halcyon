cmake_minimum_required(VERSION 3.22)

idf_component_register(SRCS "battery.c" "battery_level.c"
                    INCLUDE_DIRS "."
                    REQUIRES common lvgl mutex)
