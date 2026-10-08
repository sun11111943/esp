idf_component_register(
    SRCS "src/amap_service.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server BSP WIFI freertos
)
