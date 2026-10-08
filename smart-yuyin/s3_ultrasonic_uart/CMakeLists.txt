cmake_minimum_required(VERSION 3.16)

set(IDF_TARGET "esp32s3")
add_compile_options(-fdiagnostics-color=always)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(s3_ultrasonic_uart)
