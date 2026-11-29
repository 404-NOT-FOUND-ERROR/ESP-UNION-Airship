// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_radio_probe.h"

typedef enum { REMOTE_RADIO_STATUS, REMOTE_RADIO_START, REMOTE_RADIO_MARK,
    REMOTE_RADIO_STOP, REMOTE_RADIO_GET } remote_radio_operation_t;
typedef struct {
    remote_radio_operation_t operation;
    uint32_t command, run, arg0, arg1;
} remote_radio_request_t;
struct app_remote;
int remote_radio_request(struct app_remote *s, const remote_radio_request_t *request,
    char *response, size_t capacity, uint32_t now);
void remote_radio_unlabel(struct app_remote *s);
