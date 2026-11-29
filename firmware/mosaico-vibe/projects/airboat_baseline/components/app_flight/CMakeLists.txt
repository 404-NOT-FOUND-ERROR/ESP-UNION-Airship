idf_component_register(SRCS "app_flight.c" "flight_math.c" "flight_preview.c" "flight_observer.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES app_imu PRIV_REQUIRES esp_timer log freertos)
