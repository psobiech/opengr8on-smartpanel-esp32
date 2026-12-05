// Host stub: ESP-IDF logging. Every line goes to host_log(), defined by the test (it can check
// what was logged); the format is still checked against the arguments.
#pragma once

void host_log(char level, const char *tag, const char *format, ...) __attribute__((format(printf, 3, 4)));

#define ESP_LOGE(tag, format, ...) host_log('E', tag, format, ##__VA_ARGS__)
#define ESP_LOGW(tag, format, ...) host_log('W', tag, format, ##__VA_ARGS__)
#define ESP_LOGI(tag, format, ...) host_log('I', tag, format, ##__VA_ARGS__)
#define ESP_LOGD(tag, format, ...) host_log('D', tag, format, ##__VA_ARGS__)
