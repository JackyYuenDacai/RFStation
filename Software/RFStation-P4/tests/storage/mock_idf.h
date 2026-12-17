#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_NOT_FOUND, ESP_FAIL, ESP_ERR_INVALID_ARG };
enum {
    GPIO_MODE_INPUT = 1, GPIO_NUM_39 = 39, GPIO_NUM_40, GPIO_NUM_41, GPIO_NUM_42,
    GPIO_NUM_43, GPIO_NUM_44, GPIO_NUM_45,
};
typedef struct { uint64_t pin_bit_mask; int mode; } gpio_config_t;
esp_err_t gpio_config(const gpio_config_t *config);
int gpio_get_level(int pin);

enum {
    SDMMC_HOST_SLOT_0 = 0, SDMMC_SLOT_NO_WP = -1,
    SDMMC_HOST_FLAG_8BIT = 4, SDMMC_HOST_FLAG_DDR = 8,
};
typedef struct { int slot, flags; } sdmmc_host_t;
#define SDMMC_HOST_DEFAULT() { .slot = 1, .flags = 0x1f }
typedef struct { int width, clk, cmd, d0, d1, d2, d3, cd, wp, flags; } sdmmc_slot_config_t;
typedef struct { bool format_if_mount_failed; int max_files; } esp_vfs_fat_mount_config_t;
typedef struct sdmmc_card sdmmc_card_t;
esp_err_t esp_vfs_fat_sdmmc_mount(const char *path, const sdmmc_host_t *host,
                                  const void *slot, const esp_vfs_fat_mount_config_t *mount,
                                  sdmmc_card_t **card);
