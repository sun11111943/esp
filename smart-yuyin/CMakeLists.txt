# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS
    components/Middlewares
    D:/ESP-Project/ESP-SR/esp-sr
)

# Build local sensor collection, WiFi ping test, Huawei Cloud upload, and offline voice.
set(COMPONENTS main BSP WIFI LOCAL_SERVER VOICE_DIALOG HUAWEI_CLOUD WRISTBAND K230_NAV S3_ULTRASONIC V100C hardware_driver espressif__esp_hosted esp-sr)

add_compile_options(-fdiagnostics-color=always)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(smart)
