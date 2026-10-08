idf_component_register(
    SRCS "k230_nav.c"
    INCLUDE_DIRS "."
    REQUIRES
        BSP
        VOICE_DIALOG
        driver
)
