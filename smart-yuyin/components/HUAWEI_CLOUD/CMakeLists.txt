idf_component_register(
    SRCS "src/huawei_cloud.c" "src/huawei_hmac.c"
    INCLUDE_DIRS "include"
    REQUIRES mqtt BSP freertos mbedtls
)
