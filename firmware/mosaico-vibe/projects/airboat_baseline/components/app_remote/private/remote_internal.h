// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "app_remote.h"
#include "remote_journal.h"
#include "remote_radio.h"
#include <stddef.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if CONFIG_ESP_WIFI_CSI_ENABLED
#include "app_network_csi.h"
int remote_dispatch_csi(struct app_remote *s, const char *body, size_t bytes,
    char *chunk, size_t capacity, size_t *length);
#endif

#define REMOTE_ID_BYTES 33U
#define REMOTE_REQUEST_BYTES 256U
#define REMOTE_RESPONSE_BYTES 1024U
#define REMOTE_CONTROL_IDLE_MS 5000U
#define REMOTE_TICKET_HISTORY 16U
#define REMOTE_PHOTO_LIMIT (256U * 1024U)
#define REMOTE_PHOTO_CHUNK 4096U

typedef struct remote_os remote_os_t;
typedef struct remote_http remote_http_t;
struct app_remote {
    remote_os_t *os;
    remote_http_t *http;
    app_motor_control_handle_t control;
    app_network_handle_t network;
    app_remote_snapshot_t view;
    app_motor_control_manual_snapshot_t motor;
    app_motor_safety_snapshot_t safety;
    app_network_snapshot_t net;
    char boot[REMOTE_ID_BYTES], token[REMOTE_ID_BYTES], client[REMOTE_ID_BYTES];
    char code[7];
    char session_ip[16]; /* Pairing belongs to the local station address. */
    uint32_t last_contact, ticket, issued_at, sequence, previous_epoch, waiting_since;
    uint32_t failed_at, failed_count;
    struct { uint32_t value, issued_ms; } tickets[REMOTE_TICKET_HISTORY];
    uint8_t ticket_cursor;
    bool desired, stopping, connected, waiting, ready, has_ticket, release_pending;
    app_experience_request_t experience_request;
    app_experience_snapshot_t experience;
    bool experience_pending;
    uint32_t experience_sequence; /* Boot lifetime, independent of phone re-pair. */
    app_remote_performance_request_t performance_request;
    app_remote_performance_snapshot_t performance;
    app_remote_workbench_t workbench;
    uint32_t performance_sequence;
    bool performance_pending;
    uint8_t *photo;
    size_t photo_size;
    uint32_t photo_id, photo_crc, photo_activity;
    remote_journal_t journal;
    app_radio_probe_t *radio; /* Infrequently allocated PSRAM; remote mutex owns it. */
    remote_radio_request_t radio_last_command;
};

remote_os_t *remote_os_create(void);
void remote_os_lock(remote_os_t *os);
void remote_os_unlock(remote_os_t *os);
bool remote_os_start(remote_os_t *os, void (*worker)(void *), void *context);
bool remote_os_join(remote_os_t *os);
void remote_os_destroy(remote_os_t *os);
void remote_os_pause(void);
uint32_t remote_os_now(void);
bool remote_os_random(void *out, size_t bytes);
bool remote_os_simulated(void);
void *remote_os_probe_storage(size_t bytes);
bool remote_http_start(struct app_remote *s);
bool remote_http_stop(struct app_remote *s);
bool remote_http_origin(const char *host, const char *origin);

/* Shared protocol, called only with service lock held. No I/O or per-frame allocation. */
bool remote_core_new_session(struct app_remote *s);
void remote_core_close(struct app_remote *s);
void remote_core_suspend(struct app_remote *s);
void remote_core_tick(struct app_remote *s, uint32_t now);
int remote_core_request(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity, uint32_t now);
int remote_core_stream_request(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity, uint32_t now);
void remote_core_status(struct app_remote *s, char *response, size_t capacity,
    const char *error, bool include_token);
int remote_core_photo_read(struct app_remote *s, const char *body, size_t bytes,
    uint8_t *chunk, size_t *length, uint32_t now);
int remote_dispatch_photo(struct app_remote *s, const char *body, size_t bytes,
    uint8_t *chunk, size_t *length);

/* Adapters call this after validating method, origin and exact body length. */
int remote_dispatch(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity);
int remote_dispatch_stream(struct app_remote *s, const char *body, size_t bytes,
    char *response, size_t capacity);
