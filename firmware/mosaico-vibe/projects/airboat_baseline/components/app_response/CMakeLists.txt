idf_component_register(SRCS "app_response.c" "app_response_triggers.c"
    INCLUDE_DIRS "include"
    REQUIRES app_companion_state app_expression_timeline)
