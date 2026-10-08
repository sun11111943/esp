idf_component_register(
    SRCS "src/ydlidar.c" "src/obstacle_detect.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_driver_uart
)
