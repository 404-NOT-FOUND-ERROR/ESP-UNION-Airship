#pragma once
#include "host_runtime.h"
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
void *heap_caps_calloc_prefer(size_t count, size_t size, size_t caps, ...);
void heap_caps_free(void *value);
