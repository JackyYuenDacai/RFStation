#pragma once

#include "esp_err.h"

// Call once at boot. An empty slot returns ESP_ERR_NOT_FOUND.
esp_err_t sd_storage_mount(void);
