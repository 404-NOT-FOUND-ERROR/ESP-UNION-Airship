idf_component_register(SRCS "app_network.c" "network_policy.c" "network_portal.c" "network_scan.c" "network_link.c" "network_csi.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES esp_netif esp_event esp_wifi esp_http_server nvs_flash esp_timer lwip
    PRIV_REQUIRES esp_hw_support esp_app_format cjson app_csi_probe
    EMBED_TXTFILES "portal.html")
