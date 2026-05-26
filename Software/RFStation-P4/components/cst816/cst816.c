/*
 * CST816 Capacitive Touch Controller Driver for ESP-IDF
 * Uses hardware I2C master driver (new API)
 */

#include <string.h>
#include "cst816.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "cst816";

static esp_err_t cst816_read_reg(cst816_handle_t *handle, uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(handle->dev_handle, &reg, 1, data, len, 100);
}

static esp_err_t cst816_write_reg(cst816_handle_t *handle, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(handle->dev_handle, buf, 2, 100);
}

esp_err_t cst816_init(cst816_handle_t *handle, const cst816_config_t *config)
{
    memset(handle, 0, sizeof(*handle));
    handle->pin_rst = config->pin_rst;
    handle->pin_int = config->pin_int;

    // Configure reset pin
    if (config->pin_rst >= 0) {
        gpio_config_t rst_conf = {
            .pin_bit_mask = 1ULL << config->pin_rst,
            .mode = GPIO_MODE_OUTPUT,
        };
        gpio_config(&rst_conf);

        // Hardware reset
        gpio_set_level(config->pin_rst, 0);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(config->pin_rst, 1);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    // Configure interrupt pin
    if (config->pin_int >= 0) {
        gpio_config_t int_conf = {
            .pin_bit_mask = 1ULL << config->pin_int,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        gpio_config(&int_conf);
    }

    // Initialize I2C bus
    i2c_master_bus_config_t bus_config = {
        .i2c_port = config->i2c_port,
        .sda_io_num = config->pin_sda,
        .scl_io_num = config->pin_scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t ret = i2c_new_master_bus(&bus_config, &handle->bus_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    handle->bus_created = true;

    // Add CST816 device
    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CST816_I2C_ADDR,
        .scl_speed_hz = config->i2c_speed_hz > 0 ? config->i2c_speed_hz : 400000,
    };
    ret = i2c_master_bus_add_device(handle->bus_handle, &dev_config, &handle->dev_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2C device add failed: %s", esp_err_to_name(ret));
        return ret;
    }

    // Disable auto-sleep
    ret = cst816_write_reg(handle, CST816_REG_AUTO_SLEEP, 0x01);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Failed to disable auto-sleep: %s", esp_err_to_name(ret));
        // Continue anyway - chip might not support this register
    }

    // Read and log chip ID
    uint8_t chip_id = 0;
    ret = cst816_get_chip_id(handle, &chip_id);
    if (ret == ESP_OK) {
        const char *name = "unknown";
        if (chip_id == 0xB4) name = "CST816S";
        else if (chip_id == 0xB5) name = "CST816T";
        else if (chip_id == 0xB6) name = "CST816D";
        ESP_LOGI(TAG, "Touch chip ID: 0x%02X (%s)", chip_id, name);
    } else {
        ESP_LOGE(TAG, "Failed to read chip ID: %s", esp_err_to_name(ret));
        return ret;
    }

    uint8_t fw_ver = 0;
    if (cst816_get_fw_version(handle, &fw_ver) == ESP_OK) {
        ESP_LOGI(TAG, "Firmware version: 0x%02X", fw_ver);
    }

    ESP_LOGI(TAG, "CST816 initialized");
    return ESP_OK;
}

esp_err_t cst816_read(cst816_handle_t *handle, cst816_touch_t *touch)
{
    uint8_t data[6];
    esp_err_t ret = cst816_read_reg(handle, CST816_REG_GESTURE, data, 6);
    if (ret != ESP_OK) {
        touch->touched = false;
        return ret;
    }

    // data[0] = gesture
    // data[1] = finger_num
    // data[2] = xpos_h (bits 3:0)
    // data[3] = xpos_l
    // data[4] = ypos_h (bits 3:0)
    // data[5] = ypos_l
    touch->gesture = (cst816_gesture_t)data[0];
    touch->touched = (data[1] != 0);
    touch->x = ((data[2] & 0x0F) << 8) | data[3];
    touch->y = ((data[4] & 0x0F) << 8) | data[5];

    return ESP_OK;
}

esp_err_t cst816_get_chip_id(cst816_handle_t *handle, uint8_t *chip_id)
{
    return cst816_read_reg(handle, CST816_REG_CHIP_ID, chip_id, 1);
}

esp_err_t cst816_get_fw_version(cst816_handle_t *handle, uint8_t *fw_ver)
{
    return cst816_read_reg(handle, CST816_REG_FW_VER, fw_ver, 1);
}
