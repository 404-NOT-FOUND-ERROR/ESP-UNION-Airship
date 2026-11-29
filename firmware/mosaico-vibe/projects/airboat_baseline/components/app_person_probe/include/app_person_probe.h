#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Run the fixed-image first/steady detector probe when enabled. */
esp_err_t app_person_probe_run(void);

#ifdef __cplusplus
}
#endif
