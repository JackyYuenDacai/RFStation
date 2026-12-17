#include "sd_storage.h"

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"

esp_err_t sd_storage_mount(void)
{
    // CARD1 has an active-low detect switch and an external pull-up.
    const gpio_config_t detect = {
        .pin_bit_mask = 1ULL << GPIO_NUM_45,
        .mode = GPIO_MODE_INPUT,
    };
    esp_err_t err = gpio_config(&detect);
    if (err != ESP_OK) {
        return err;
    }
    if (gpio_get_level(GPIO_NUM_45)) {
        return ESP_ERR_NOT_FOUND;
    }

    // VDDPST_5 and CARD1 share the fixed 3.3 V rail. Use default speed
    // (20 MHz) without switching the IO voltage or enabling an on-chip LDO.
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.flags &= ~(SDMMC_HOST_FLAG_8BIT | SDMMC_HOST_FLAG_DDR);
    const sdmmc_slot_config_t slot = {
        .width = 4,
        .clk = GPIO_NUM_43,
        .cmd = GPIO_NUM_44,
        .d0 = GPIO_NUM_39,
        .d1 = GPIO_NUM_40,
        .d2 = GPIO_NUM_41,
        .d3 = GPIO_NUM_42,
        .cd = GPIO_NUM_45,
        .wp = SDMMC_SLOT_NO_WP,
    };
    const esp_vfs_fat_mount_config_t mount = {
        .format_if_mount_failed = false,
        .max_files = 5,
    };
    return esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot, &mount, NULL);
}
