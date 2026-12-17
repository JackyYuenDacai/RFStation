#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "sd_storage.h"

static esp_err_t gpio_status, mount_status;
static int cd_level, detect_reads, mount_calls;

esp_err_t gpio_config(const gpio_config_t *config)
{
    assert(config->mode == GPIO_MODE_INPUT && config->pin_bit_mask == (1ULL << 45));
    return gpio_status;
}

int gpio_get_level(int pin)
{
    assert(pin == 45);
    ++detect_reads;
    return cd_level;
}

esp_err_t esp_vfs_fat_sdmmc_mount(const char *path, const sdmmc_host_t *host,
                                  const void *config, const esp_vfs_fat_mount_config_t *mount,
                                  sdmmc_card_t **card)
{
    (void)card;
    const sdmmc_slot_config_t *slot = config;
    assert(strcmp(path, "/sdcard") == 0);
    assert(host->slot == 0 && !(host->flags & (SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR)));
    assert(slot->width == 4 && !slot->flags && slot->cd == 45 && slot->wp == SDMMC_SLOT_NO_WP);
    assert(slot->clk == 43 && slot->cmd == 44);
    assert(slot->d0 == 39 && slot->d1 == 40 && slot->d2 == 41 && slot->d3 == 42);
    assert(!mount->format_if_mount_failed && mount->max_files > 0);
    ++mount_calls;
    return mount_status;
}

int main(void)
{
    gpio_status = ESP_ERR_INVALID_ARG;
    assert(sd_storage_mount() == ESP_ERR_INVALID_ARG);
    assert(detect_reads == 0 && mount_calls == 0);

    gpio_status = ESP_OK;
    cd_level = 1;
    assert(sd_storage_mount() == ESP_ERR_NOT_FOUND);
    assert(detect_reads == 1 && mount_calls == 0);

    cd_level = 0;
    mount_status = ESP_FAIL;
    assert(sd_storage_mount() == ESP_FAIL && mount_calls == 1);
    mount_status = ESP_OK;
    assert(sd_storage_mount() == ESP_OK && mount_calls == 2);
    puts("microSD: GPIO failure, empty slot, mount failure and FAT mount passed");
    return 0;
}
