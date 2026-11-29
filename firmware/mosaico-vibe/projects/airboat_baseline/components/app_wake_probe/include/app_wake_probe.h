// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/** Run a bounded, synchronous resource audit; no microphone, output or NVS I/O.
 * Call once from the composition task after the normal services start.
 * Returns NOT_SUPPORTED in the regular profile; full lifetime in README. */
esp_err_t app_wake_probe_run(void);
#ifdef __cplusplus
}
#endif
