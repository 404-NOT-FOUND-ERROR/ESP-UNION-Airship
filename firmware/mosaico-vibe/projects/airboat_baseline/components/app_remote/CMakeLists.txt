idf_component_register(SRCS "remote_service.c" "remote_protocol.c" "remote_journal.c" "remote_radio.c" "remote_http_idf.c" "platform_idf.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES app_motor_control app_network app_experience app_radio_probe
    PRIV_REQUIRES esp_http_server esp_timer esp_hw_support lwip
    EMBED_TXTFILES "remote.html")
