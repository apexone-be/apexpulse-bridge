cmake_minimum_required(VERSION 3.16)

# This proof of concept intentionally targets the original ESP32.
set(IDF_TARGET "esp32" CACHE STRING "ESP-IDF target")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(apexpulse_bridge)
