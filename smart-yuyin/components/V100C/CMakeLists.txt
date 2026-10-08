idf_component_register(
    SRCS "v100c.c"
    INCLUDE_DIRS "."
    REQUIRES
        driver
        BSP
        espressif__cjson
)
