#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_INVALID_STATE, ESP_FAIL };
static inline const char *esp_err_to_name(esp_err_t err)
{
    return err == ESP_OK ? "OK" : "error";
}
static inline void mock_log(const char *tag, const char *fmt, ...)
{
    (void)tag;
    (void)fmt;
}
#define ESP_LOGI mock_log
#define ESP_LOGW mock_log
#define ESP_LOGE mock_log

typedef unsigned *SemaphoreHandle_t;
typedef uint32_t TickType_t;
#define pdTRUE 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(TickType_t ticks);
TickType_t xTaskGetTickCount(void);
void esp_rom_delay_us(uint32_t us);
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void);
int xSemaphoreTakeRecursive(SemaphoreHandle_t mutex, TickType_t timeout);
int xSemaphoreGiveRecursive(SemaphoreHandle_t mutex);
void vSemaphoreDelete(SemaphoreHandle_t mutex);

typedef struct {
    uint64_t pin_bit_mask;
    int mode, pull_up_en;
} gpio_config_t;
enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT, GPIO_PULLUP_ENABLE };
esp_err_t gpio_set_level(int pin, uint32_t level);
int gpio_get_level(int pin);
esp_err_t gpio_config(const gpio_config_t *config);

typedef int spi_host_device_t;
typedef struct mock_radio *spi_device_handle_t;
typedef struct {
    int mosi_io_num, miso_io_num, sclk_io_num, quadwp_io_num, quadhd_io_num, max_transfer_sz;
} spi_bus_config_t;
typedef struct {
    int clock_speed_hz, mode, spics_io_num, queue_size;
} spi_device_interface_config_t;
typedef struct {
    int flags, length;
    uint8_t tx_data[4], rx_data[4];
} spi_transaction_t;
enum { SPI_DMA_DISABLED = 0, SPI_TRANS_USE_RXDATA = 1, SPI_TRANS_USE_TXDATA = 2 };
esp_err_t spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *config, int dma);
esp_err_t spi_bus_add_device(spi_host_device_t host, const spi_device_interface_config_t *config,
                             spi_device_handle_t *out);
esp_err_t spi_bus_remove_device(spi_device_handle_t device);
esp_err_t spi_bus_free(spi_host_device_t host);
esp_err_t spi_device_acquire_bus(spi_device_handle_t device, TickType_t timeout);
void spi_device_release_bus(spi_device_handle_t device);
esp_err_t spi_device_polling_transmit(spi_device_handle_t device, spi_transaction_t *transaction);
