#pragma once
void observer_test_log(const char *tag, const char *format, ...);
#define ESP_LOGI(...) observer_test_log(__VA_ARGS__)
#define ESP_LOGW(...) observer_test_log(__VA_ARGS__)
