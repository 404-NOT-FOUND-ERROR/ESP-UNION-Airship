#pragma once
#include <array>
#include <cassert>
#include <list>
#include <map>
#include <string>
#include <vector>
#include "dl_image_define.hpp"

namespace fixture {
enum class Failure { none, arena, no_inputs, null_input, no_input_data, shape, dtype, no_outputs, no_output_data };
inline Failure failure = Failure::none;
inline int models, preprocessors, postprocessors, preprocess_calls;
inline bool model_before_preprocessor = false;
inline bool copied_weights = true;
inline dl::image::pix_type_t pixel_type;
inline int result_width, result_height;
}
namespace fbs { enum model_location_type_t { MODEL_LOCATION_IN_FLASH_RODATA }; }
namespace dl {
enum memory_manager_t { MEMORY_MANAGER_GREEDY };
enum data_type_t { DATA_TYPE_INT8, DATA_TYPE_INT16, DATA_TYPE_FLOAT };
struct TensorBase {
    void *data = this;
    std::vector<int> shape{1, 224, 224, 3};
    data_type_t dtype = DATA_TYPE_INT8;
};
class Model {
    TensorBase input, output;
    std::map<std::string, TensorBase *> inputs{{"input", &input}}, outputs{{"output", &output}};
public:
    Model(const char *, const char *, fbs::model_location_type_t, int, memory_manager_t,
          const uint8_t *, bool param_copy) {
        ++fixture::models;
        fixture::copied_weights = param_copy;
        using F = fixture::Failure;
        switch (fixture::failure) {
            case F::no_inputs: inputs.clear(); break;
            case F::null_input: inputs["input"] = nullptr; break;
            case F::no_input_data: input.data = nullptr; break;
            case F::shape: input.shape = {1, 112, 112, 3}; break;
            case F::dtype: input.dtype = DATA_TYPE_FLOAT; break;
            case F::no_outputs: outputs.clear(); break;
            case F::no_output_data: output.data = nullptr; break;
            default: break;
        }
    }
    ~Model() { assert(fixture::preprocessors == 0 && fixture::postprocessors == 0); --fixture::models; }
    bool is_built() const { return fixture::failure != fixture::Failure::arena; }
    auto &get_inputs() { return inputs; }
    auto &get_outputs() { return outputs; }
    void minimize() {}
    void run() { assert(is_built()); }
};
namespace image {
class ImagePreprocessor {
public:
    ImagePreprocessor(Model *model, const std::array<float, 3> &, const std::array<float, 3> &) {
        assert(model->is_built() && model->get_inputs().size() == 1);
        assert(model->get_inputs().begin()->second->data);
        fixture::model_before_preprocessor = true;
        ++fixture::preprocessors;
    }
    ~ImagePreprocessor() { assert(fixture::postprocessors == 0); --fixture::preprocessors; }
    void preprocess(const img_t &image) { ++fixture::preprocess_calls; fixture::pixel_type = image.pix_type; }
};
}
namespace detect {
struct result_t { std::vector<int> box; float score; };
class PicoPostprocessor {
    std::list<result_t> results;
public:
    PicoPostprocessor(Model *, image::ImagePreprocessor *, float, float, int,
                      const std::vector<std::vector<int>> &) { ++fixture::postprocessors; }
    ~PicoPostprocessor() { --fixture::postprocessors; }
    void clear_result() { results.clear(); }
    void postprocess() { results = {{{1, 2, 30, 40}, 0.9f}, {{3, 4, 60, 80}, 0.8f}}; }
    auto &get_result(int width, int height) {
        fixture::result_width = width; fixture::result_height = height; return results;
    }
};
}
}
namespace pedestrian_detect {
struct Pico { static constexpr float default_score_thr = 0.7f; static constexpr float default_nms_thr = 0.5f; };
}
