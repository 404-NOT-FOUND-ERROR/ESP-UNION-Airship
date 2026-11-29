cmake_minimum_required(VERSION 3.20)
project(app_motor_control_host LANGUAGES C)

add_executable(app_motor_control_test
    ../app_motor_control_manual.c ../app_motor_control_motion.c
    ../../app_motion_profile/app_motion_profile.c ../../app_motion_arbiter/app_motion_arbiter.c
    ../../app_flight/app_flight.c ../../app_flight/flight_math.c ../../app_flight/flight_preview.c
    ../app_motor_control_core.c
    ../app_motor_control_inbox.c
    ../app_motor_control_task_pc.c
    ../../app_motor_safety/app_motor_safety.c
    ../../app_motor_output_gate/app_motor_output_gate.c
    ../../app_motor_drv8833/app_motor_drv8833.c ../../app_motor_drv8833/host/platform_pc.c
    test_app_motor_control.c)
target_include_directories(app_motor_control_test PRIVATE
    ../../app_motion_profile/include ../../app_motion_arbiter/include ../../app_imu/include
    ../../app_flight/include ../../app_flight/private
    ../include ../private ../../app_motor_safety/include
    ../../app_motor_output_gate/include ../../app_motor_drv8833/include ../../app_motor_drv8833/private)
