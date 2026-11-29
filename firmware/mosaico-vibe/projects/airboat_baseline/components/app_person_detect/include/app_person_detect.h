#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct app_person_detect_context *app_person_detect_handle_t;

typedef struct {
    int x1;
    int y1;
    int x2;
    int y2;
    float score;
} app_person_detect_box_t;

/** Load and validate the model; returns an error before any inference on allocation failure. */
esp_err_t app_person_detect_create(app_person_detect_handle_t *out_handle);

/** Destroy a detector that is no longer used by the owning camera task. */
esp_err_t app_person_detect_destroy(app_person_detect_handle_t *handle);

/** Return the current model input size used by the fixed PICO pedestrian model. */
esp_err_t app_person_detect_input_size(app_person_detect_handle_t handle, int *width, int *height);

/** Run one RGB888 frame and copy up to capacity detections into caller storage. */
esp_err_t app_person_detect_run_rgb888(app_person_detect_handle_t handle,
                                       const unsigned char *data,
                                       int width,
                                       int height,
                                       app_person_detect_box_t *results,
                                       int capacity,
                                       int *result_count);

/** Run a packed BGR888 frame, as produced by the S31 PPA conversion path. */
esp_err_t app_person_detect_run_bgr888(app_person_detect_handle_t handle,
                                      const unsigned char *data,
                                      int width,
                                      int height,
                                      app_person_detect_box_t *results,
                                      int capacity,
                                      int *result_count);

#ifdef __cplusplus
}
#endif
