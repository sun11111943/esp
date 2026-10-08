# ESP32-S3 HC-SR04 UART Transmitter

Minimal firmware for ESP32-S3-N16R8. It measures one front-facing HC-SR04 sensor, prints the distance to the ESP-IDF monitor, and sends the same distance to ESP32-P4 over one-way UART.

## Wiring

HC-SR04:

```text
HC-SR04 VCC   -> 5V
HC-SR04 GND   -> ESP32-S3 GND
HC-SR04 TRIG  -> ESP32-S3 GPIO7
HC-SR04 ECHO  -> voltage divider -> ESP32-S3 GPIO8
```

Use a divider on ECHO because HC-SR04 ECHO is usually 5V and ESP32-S3 GPIO is 3.3V only:

```text
HC-SR04 ECHO -- 10k --+-- ESP32-S3 GPIO8
                      |
                     20k
                      |
                     GND
```

S3 to P4:

```text
ESP32-S3 GPIO17 TX -> ESP32-P4 GPIO47 RX
ESP32-S3 GND       -> ESP32-P4 GND
```

## UART Frame

Every measurement sends one line at 115200 baud:

```text
US:123.4
US:-1
```

`US:-1` means timeout or invalid measurement.

## Build and Flash

Run from an ESP-IDF shell:

```powershell
cd D:\ESP-Project\s3_ultrasonic_uart
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

Expected monitor output:

```text
I (...) S3_ULTRASONIC: front distance: 83.4 cm, sent: US:83.4
```
