idf_component_register(
    SRCS "s3_ultrasonic.c"
    INCLUDE_DIRS "."
    REQUIRES
        BSP
        K230_NAV
        VOICE_DIALOG
        driver
)
