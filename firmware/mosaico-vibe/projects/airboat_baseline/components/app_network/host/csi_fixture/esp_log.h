#pragma once
#include <stdio.h>
#define ESP_LOGI(tag, ...) do { (void)(tag); fprintf(stderr,__VA_ARGS__); fputc('\n',stderr); } while (0)
#define ESP_LOGW ESP_LOGI
const char *esp_err_to_name(int);
