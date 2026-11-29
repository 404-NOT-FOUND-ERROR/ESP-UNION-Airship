// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_flight.h"
#include "app_imu.h"
#include "esp_err.h"

/* Read-only adapter: borrows the existing IMU, owns one estimator/task.
 * It never submits targets or calls the motor owner. Stop before IMU stop. */
typedef struct app_flight_observer *app_flight_observer_handle_t;
esp_err_t app_flight_observer_start(app_imu_handle_t imu,
                                   app_flight_observer_handle_t *out);
esp_err_t app_flight_observer_read(app_flight_observer_handle_t observer,
                                  app_flight_snapshot_t *out);
esp_err_t app_flight_observer_stop(app_flight_observer_handle_t observer,
                                  uint32_t timeout_ms);
