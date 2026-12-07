cmake_minimum_required(VERSION 3.16)

# RMAKER_PATH must point to your cloned esp-rainmaker repo
#   export RMAKER_PATH=~/esp-rainmaker
if(DEFINED ENV{RMAKER_PATH})
  set(RMAKER_PATH $ENV{RMAKER_PATH})
else()
  message(FATAL_ERROR "RMAKER_PATH is not set. Run: export RMAKER_PATH=<path to esp-rainmaker>")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

set(EXTRA_COMPONENT_DIRS
    ${RMAKER_PATH}/components
    ${RMAKER_PATH}/examples/common)

set(EXCLUDE_COMPONENTS
    rmaker_matter_controller
    ledc_driver
    gpio_button
    ws2812_led)

# Bump this (e.g. 1.0.0 -> 1.1.0) when you build the OTA update image
set(PROJECT_VER "1.0.0")

project(env_monitor)
