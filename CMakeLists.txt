cmake_minimum_required(VERSION 3.16)

# RMAKER_PATH must point to your cloned esp-rainmaker repo.
if(DEFINED ENV{RMAKER_PATH})
  file(TO_CMAKE_PATH "$ENV{RMAKER_PATH}" RMAKER_PATH)
  string(STRIP "${RMAKER_PATH}" RMAKER_PATH)
else()
  message(FATAL_ERROR "RMAKER_PATH is not set. Run: export RMAKER_PATH=<path to esp-rainmaker>")
endif()

list(APPEND EXTRA_COMPONENT_DIRS
    "${RMAKER_PATH}/components"
    "${RMAKER_PATH}/examples/common")

set(EXCLUDE_COMPONENTS
    rmaker_matter_controller
    ledc_driver
    gpio_button
    ws2812_led)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Bump this (e.g. 1.0.0 -> 1.1.0) when you build the OTA update image
set(PROJECT_VER "1.0.1")

project(env_monitor)
