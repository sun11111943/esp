idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES BSP WIFI LOCAL_SERVER VOICE_DIALOG HUAWEI_CLOUD WRISTBAND K230_NAV S3_ULTRASONIC V100C hardware_driver)
