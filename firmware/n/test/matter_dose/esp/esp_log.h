#pragma once
#include <stdio.h>
#define ESP_LOGE(t, f, ...) printf("LOG E %s: " f "\n", t, ##__VA_ARGS__)
#define ESP_LOGW(t, f, ...) printf("LOG W %s: " f "\n", t, ##__VA_ARGS__)
#define ESP_LOGI(t, f, ...) printf("LOG I %s: " f "\n", t, ##__VA_ARGS__)
