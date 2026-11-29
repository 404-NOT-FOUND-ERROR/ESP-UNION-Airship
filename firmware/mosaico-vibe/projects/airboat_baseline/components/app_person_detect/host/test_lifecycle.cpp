#include "app_person_detect.h"
#include "pedestrian_detect.hpp"
#include <cstdio>

extern const uint8_t model_blob[] asm("_binary_pedestrian_detect_espdl_start");
const uint8_t model_blob[] = {0};

static void empty_owner()
{
    assert(fixture::models == 0 && fixture::preprocessors == 0 && fixture::postprocessors == 0);
}

int main()
{
    app_person_detect_handle_t handle = nullptr;
    assert(app_person_detect_create(nullptr) == ESP_ERR_INVALID_ARG);
    // Reproduce the real failure: a non-null model whose arena is not built.
    // No tensor consumer may be created; the model and owner must be released.
    const fixture::Failure failures[] = {fixture::Failure::arena, fixture::Failure::no_inputs,
        fixture::Failure::null_input, fixture::Failure::no_input_data, fixture::Failure::shape,
        fixture::Failure::dtype, fixture::Failure::no_outputs, fixture::Failure::no_output_data};
    for (auto failure : failures) {
        fixture::failure = failure;
        fixture::model_before_preprocessor = false;
        assert(app_person_detect_create(&handle) == (failure == fixture::Failure::arena ? ESP_ERR_NO_MEM : ESP_ERR_INVALID_STATE));
        assert(handle == nullptr && !fixture::model_before_preprocessor);
        empty_owner();
    }
    fixture::failure = fixture::Failure::none;
    assert(app_person_detect_create(&handle) == ESP_OK);
    assert(handle && fixture::model_before_preprocessor && !fixture::copied_weights);
    assert(app_person_detect_create(&handle) == ESP_ERR_INVALID_ARG);
    int width = 0, height = 0;
    assert(app_person_detect_input_size(handle, &width, &height) == ESP_OK && width == 224 && height == 224);
    app_person_detect_box_t boxes[2]{};
    unsigned char frame = 0;
    int count = 99;
    assert(app_person_detect_run_bgr888(handle, &frame, 180, 320, boxes, 1, &count) == ESP_OK);
    assert(count == 1 && boxes[0].x1 == 1 && boxes[0].y2 == 40);
    assert(fixture::pixel_type == dl::image::DL_IMAGE_PIX_TYPE_BGR888);
    assert(fixture::result_width == 180 && fixture::result_height == 320);
    assert(app_person_detect_run_rgb888(handle, &frame, 270, 480, boxes, 2, &count) == ESP_OK && count == 2);
    assert(fixture::pixel_type == dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    const int calls = fixture::preprocess_calls;
    assert(app_person_detect_run_bgr888(handle, nullptr, 180, 320, boxes, 2, &count) == ESP_ERR_INVALID_ARG && count == 0);
    assert(app_person_detect_run_bgr888(handle, &frame, 65536, 320, boxes, 2, &count) == ESP_ERR_INVALID_ARG);
    fixture::failure = fixture::Failure::arena;
    assert(app_person_detect_run_bgr888(handle, &frame, 180, 320, boxes, 2, &count) == ESP_ERR_INVALID_STATE && count == 0);
    assert(fixture::preprocess_calls == calls);
    assert(app_person_detect_destroy(&handle) == ESP_OK && handle == nullptr);
    empty_owner();
    fixture::failure = fixture::Failure::none;
    assert(app_person_detect_create(&handle) == ESP_OK);
    assert(app_person_detect_destroy(&handle) == ESP_OK);
    empty_owner();
    std::puts("detector: 8 failed-model cases, bounded RGB/BGR boxes, invalid input and reopen passed");
}
