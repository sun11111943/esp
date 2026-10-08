set(src_dirs
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            OLED
            SENSOR_BUS
            V100C)

set(include_dirs
            .
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            OLED
            SENSOR_BUS
            V100C)

set(requires
            driver
            json
            esp-idf-lib__dht
            esp-idf-lib__i2cdev
            esp-idf-lib__mpu6050
            esp_adc)

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)
