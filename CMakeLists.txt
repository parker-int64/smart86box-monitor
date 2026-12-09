cmake_minimum_required(VERSION 3.16)

# mooncake-ui: C++20 UI toolkit, vendored under third_party (submodule style clone)
list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/third_party/mooncake_ui")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(smart86box_monitor)

if(CONFIG_ESP32P4_SELECTS_REV_LESS_V3 AND CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ GREATER 360)
    message(FATAL_ERROR
        "ESP32-P4 rev < 3.0 keeps CPLL at 360 MHz, only 90/180/360 MHz are valid. "
        "400 MHz needs the rev >= 3.0 400 MHz CPLL calibration.")
endif()
