set(src_dirs
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            SENSOR_BUS)

set(include_dirs
            .
            ATGM336H
            LED
            DHT11
            MQ-2
            MAX30102
            HLK-LD2410B
            MPU6050
            SENSOR_BUS)

set(requires
            driver
            esp-idf-lib__dht
            esp-idf-lib__i2cdev
            esp-idf-lib__mpu6050
            esp_adc)

idf_component_register(SRC_DIRS ${src_dirs} INCLUDE_DIRS ${include_dirs} REQUIRES ${requires})

component_compile_options(-ffast-math -O3 -Wno-error=format=-Wno-format)
