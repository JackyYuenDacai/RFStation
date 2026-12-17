#pragma once

#include <stdint.h>
#include <stdio.h>

typedef void *QueueHandle_t;
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) (ms)
#define ESP_LOGE(...) ((void)0)

int64_t esp_timer_get_time(void);
QueueHandle_t xQueueCreate(unsigned count, unsigned item_size);
void vQueueDelete(QueueHandle_t queue);
int xQueueSend(QueueHandle_t queue, const void *item, uint32_t wait);
int xQueueReceive(QueueHandle_t queue, void *item, uint32_t wait);
int xTaskCreate(void (*task)(void *), const char *name, unsigned stack_size,
                void *arg, unsigned priority, void *handle);

// Always redirect the embedded path into the temporary test directory.
FILE *open_log(const char *name, const char *mode);
#define fopen open_log
