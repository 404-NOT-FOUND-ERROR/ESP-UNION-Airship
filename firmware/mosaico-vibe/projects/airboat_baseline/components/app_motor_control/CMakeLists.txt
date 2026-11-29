idf_component_register(SRCS "app_motor_control_core.c" "app_motor_control_motion.c" "app_motor_control_manual.c" "app_motor_control_inbox.c"
    "app_motor_control_task_idf.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "private"
    REQUIRES app_motor_safety app_motion_arbiter app_motion_profile
    PRIV_REQUIRES freertos app_motor_drv8833 app_motor_output_gate log esp_timer)
