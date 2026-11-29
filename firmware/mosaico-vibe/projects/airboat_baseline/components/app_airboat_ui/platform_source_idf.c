// SPDX-License-Identifier: Apache-2.0
#include "app_follow_source.h"
#include "sdkconfig.h"

esp_err_t app_follow_source_start(uint32_t epoch, bool preview, app_vision_handle_t *handle)
{
#if CONFIG_AIRBOAT_CAMERA_PREVIEW
    const app_vision_config_t config = {
        .camera_epoch = epoch, .enable_preview = preview, .background = !preview,
    };
    return app_vision_start(&config, handle);
#else
    (void)epoch;
    (void)preview;
    (void)handle;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
