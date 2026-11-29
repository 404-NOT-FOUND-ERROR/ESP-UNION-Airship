idf_component_register(SRCS "app_motor_drv8833.c" "platform_idf.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES app_motor_output_gate
    PRIV_REQUIRES esp_driver_gpio esp_driver_ledc esp-mosaico-bsp log)
