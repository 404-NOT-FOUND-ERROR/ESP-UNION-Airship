#pragma once
#include "host_runtime.h"
#define ESP_RETURN_ON_FALSE(condition, error, tag, ...) do { (void)(tag); if (!(condition)) return (error); } while (0)
#define ESP_RETURN_ON_ERROR(value, tag, ...) do { (void)(tag); esp_err_t e_ = (value); if (e_ != ESP_OK) return e_; } while (0)
size_t strlcpy(char *out, const char *in, size_t size);
