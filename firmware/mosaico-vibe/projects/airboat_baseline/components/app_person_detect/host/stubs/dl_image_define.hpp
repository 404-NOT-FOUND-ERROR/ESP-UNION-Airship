#pragma once
#include <cstdint>
namespace dl { namespace image {
enum pix_type_t { DL_IMAGE_PIX_TYPE_RGB888, DL_IMAGE_PIX_TYPE_BGR888 };
struct img_t { void *data; uint16_t width; uint16_t height; pix_type_t pix_type; };
} }
