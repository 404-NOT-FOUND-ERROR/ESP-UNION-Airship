idf_component_register(SRCS "app_peripherals.c" "peripheral_core.c" "body_imu.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES esp_common app_motor_control
    PRIV_REQUIRES bmp5_sensorapi espressif__bmi270_sensor esp-mosaico-bsp esp_driver_i2c esp_timer esp_rom freertos log)
