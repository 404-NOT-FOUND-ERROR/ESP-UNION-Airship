idf_component_register(
    SRCS "app_person_probe.cpp"
    INCLUDE_DIRS "include"
    REQUIRES app_person_detect esp-dl
    PRIV_REQUIRES esp_timer heap log)

if(CONFIG_AIRBOAT_PERSON_PROBE)
    target_add_binary_data(
        ${COMPONENT_LIB}
        "${PROJECT_DIR}/../../../../research/concept/20261109-person-follow-p0/fixed-pedestrian.jpg"
        BINARY)
endif()
