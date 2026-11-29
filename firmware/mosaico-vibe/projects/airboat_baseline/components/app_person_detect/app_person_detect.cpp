#include "app_person_detect.h"

#include <algorithm>
#include <cstdint>
#include <list>
#include <memory>
#include <new>

#include "dl_image_define.hpp"
#include "esp_log.h"
#include "pedestrian_detect.hpp"

extern const uint8_t pedestrian_detect_espdl[] asm("_binary_pedestrian_detect_espdl_start");

struct app_person_detect_context {
    std::unique_ptr<dl::Model> model;
    std::unique_ptr<dl::image::ImagePreprocessor> preprocessor;
    std::unique_ptr<dl::detect::PicoPostprocessor> postprocessor;
};

static const char *TAG = "app_person_detect";
static constexpr int MODEL_INPUT_SIZE = 224;
static constexpr char MODEL_NAME[] = "pedestrian_detect_pico_s8_v1.espdl";

static esp_err_t initialize_model(app_person_detect_context *context)
{
    // The upstream lazy wrapper builds its preprocessor even after a failed
    // model build. Check the official model before creating any tensor consumer.
    context->model.reset(new (std::nothrow) dl::Model(
        reinterpret_cast<const char *>(pedestrian_detect_espdl), MODEL_NAME,
        fbs::MODEL_LOCATION_IN_FLASH_RODATA, 0, dl::MEMORY_MANAGER_GREEDY, nullptr, false));
    if (!context->model || !context->model->is_built()) {
        ESP_LOGE(TAG, "Model arena allocation failed; detector remains closed");
        return ESP_ERR_NO_MEM;
    }
    auto &inputs = context->model->get_inputs();
    auto &outputs = context->model->get_outputs();
    if (inputs.size() != 1U || outputs.empty()) return ESP_ERR_INVALID_STATE;
    const auto *input = inputs.begin()->second;
    if (!input || !input->data || input->shape.size() != 4U || input->shape[0] != 1 ||
        input->shape[1] != MODEL_INPUT_SIZE || input->shape[2] != MODEL_INPUT_SIZE || input->shape[3] != 3 ||
        (input->dtype != dl::DATA_TYPE_INT8 && input->dtype != dl::DATA_TYPE_INT16))
        return ESP_ERR_INVALID_STATE;
    for (const auto &output : outputs) {
        if (!output.second || !output.second->data) return ESP_ERR_INVALID_STATE;
    }
    context->model->minimize();
    context->preprocessor.reset(new (std::nothrow) dl::image::ImagePreprocessor(
        context->model.get(), {0, 0, 0}, {1, 1, 1}));
    if (!context->preprocessor) return ESP_ERR_NO_MEM;
    context->postprocessor.reset(new (std::nothrow) dl::detect::PicoPostprocessor(
        context->model.get(), context->preprocessor.get(), pedestrian_detect::Pico::default_score_thr,
        pedestrian_detect::Pico::default_nms_thr, 10, {{8, 8, 4, 4}, {16, 16, 8, 8}, {32, 32, 16, 16}}));
    return context->postprocessor ? ESP_OK : ESP_ERR_NO_MEM;
}

extern "C" esp_err_t app_person_detect_create(app_person_detect_handle_t *out_handle)
{
    if (out_handle == nullptr || *out_handle != nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    auto *context = new (std::nothrow) app_person_detect_context{};
    if (context == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t error = initialize_model(context);
    if (error != ESP_OK) {
        delete context;
        return error;
    }
    *out_handle = context;
    ESP_LOGI(TAG, "Pedestrian model ready: input=224x224 weights=flash param_copy=0");
    return ESP_OK;
}

extern "C" esp_err_t app_person_detect_destroy(app_person_detect_handle_t *handle)
{
    if (handle == nullptr || *handle == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    delete *handle;
    *handle = nullptr;
    return ESP_OK;
}

extern "C" esp_err_t app_person_detect_input_size(app_person_detect_handle_t handle, int *width, int *height)
{
    if (handle == nullptr || !handle->model || width == nullptr || height == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    *width = MODEL_INPUT_SIZE;
    *height = MODEL_INPUT_SIZE;
    return ESP_OK;
}

static esp_err_t run_frame(app_person_detect_handle_t handle,
                           const unsigned char *data, int width, int height,
                           dl::image::pix_type_t pixel_type,
                           app_person_detect_box_t *results, int capacity,
                           int *result_count)
{
    if (result_count) *result_count = 0;
    if (handle == nullptr || !handle->model || !handle->preprocessor || !handle->postprocessor ||
        data == nullptr || width <= 0 || height <= 0 ||
        width > UINT16_MAX || height > UINT16_MAX ||
        results == nullptr || capacity <= 0 || result_count == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    dl::image::img_t image = {
        .data = const_cast<unsigned char *>(data),
        .width = static_cast<uint16_t>(width),
        .height = static_cast<uint16_t>(height),
        .pix_type = pixel_type,
    };
    if (!handle->model->is_built()) return ESP_ERR_INVALID_STATE;
    handle->preprocessor->preprocess(image);
    handle->model->run();
    handle->postprocessor->clear_result();
    handle->postprocessor->postprocess();
    auto &detections = handle->postprocessor->get_result(image.width, image.height);
    const int count = std::min<int>(capacity, detections.size());
    int index = 0;
    for (const auto &detection : detections) {
        if (index >= count) {
            break;
        }
        results[index] = {
            .x1 = detection.box[0],
            .y1 = detection.box[1],
            .x2 = detection.box[2],
            .y2 = detection.box[3],
            .score = detection.score,
        };
        ++index;
    }
    *result_count = count;
    return ESP_OK;
}

extern "C" esp_err_t app_person_detect_run_rgb888(app_person_detect_handle_t handle,
                                                  const unsigned char *data,
                                                  int width, int height,
                                                  app_person_detect_box_t *results,
                                                  int capacity, int *result_count)
{
    return run_frame(handle, data, width, height, dl::image::DL_IMAGE_PIX_TYPE_RGB888,
                     results, capacity, result_count);
}

extern "C" esp_err_t app_person_detect_run_bgr888(app_person_detect_handle_t handle,
                                                  const unsigned char *data,
                                                  int width, int height,
                                                  app_person_detect_box_t *results,
                                                  int capacity, int *result_count)
{
    return run_frame(handle, data, width, height, dl::image::DL_IMAGE_PIX_TYPE_BGR888,
                     results, capacity, result_count);
}
