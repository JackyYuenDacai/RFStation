/*
 * Si4463 Radio Library for ESP-IDF
 * Ported from AVR/Arduino library by Zak Kemble
 * Original: http://blog.zakkemble.co.uk/si4463-radio-library-avr-arduino/
 * Original License: GNU GPL v3
 */

#include <string.h>
#include <stdint.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "si446x.h"
#include "si446x_config.h"
#include "si446x_defs.h"
#include "radio_config.h"

static const char *TAG = "si446x";

#define IDLE_STATE      SI446X_IDLE_MODE
#define MAX_PACKET_LEN  SI446X_MAX_PACKET_LEN

#define IRQ_PACKET  0
#define IRQ_MODEM   1
#define IRQ_CHIP    2

#define rssi_dBm(val) ((val / 2) - 134)

// ---- Delay helpers ----
#define delay_ms(ms)    vTaskDelay(pdMS_TO_TICKS(ms))
#define delay_us(us)    esp_rom_delay_us(us)

// ---- Per-device state struct ----
typedef struct si446x_dev_s {
    spi_device_handle_t  spi_dev;
    int                  pin_sdn;
    int                  pin_irq;
    int                  pin_cs;
    SemaphoreHandle_t    mutex;
    volatile uint8_t     enabledInterrupts[3];

    /* Callbacks */
    void (*cb_rxcomplete)(si446x_handle_t dev, uint8_t length, int16_t rssi, void *user_data);
    void (*cb_rxinvalid )(si446x_handle_t dev, int16_t rssi,             void *user_data);
    void (*cb_sent      )(si446x_handle_t dev,                           void *user_data);
    void (*cb_rxbegin   )(si446x_handle_t dev, int16_t rssi,             void *user_data);
    void (*cb_wut       )(si446x_handle_t dev,                           void *user_data);
    void (*cb_lowbatt   )(si446x_handle_t dev,                           void *user_data);
    void (*cb_cmdtimeout)(si446x_handle_t dev,                           void *user_data);
    void *user_data;
    const uint8_t *rf_config;   ///< per-instance config array; NULL = use default
} si446x_dev_t;

static const uint8_t config_data[] = RADIO_CONFIGURATION_DATA_ARRAY;

// ---- CS helpers ----
static inline void cs_low (si446x_dev_t *dev) { gpio_set_level(dev->pin_cs, 0); }
static inline void cs_high(si446x_dev_t *dev) { gpio_set_level(dev->pin_cs, 1); }

// ---- Internal SPI communication ----
static uint8_t raw_spi_transfer(si446x_dev_t *dev, uint8_t data)
{
    spi_transaction_t t = {
        .flags = SPI_TRANS_USE_RXDATA | SPI_TRANS_USE_TXDATA,
        .length = 8,
    };
    t.tx_data[0] = data;
    spi_device_polling_transmit(dev->spi_dev, &t);
    return t.rx_data[0];
}

static void raw_spi_transfer_nr(si446x_dev_t *dev, uint8_t data)
{
    raw_spi_transfer(dev, data);
}

// ---- Core communication functions ----
static uint8_t getResponse(si446x_dev_t *dev, void *buff, uint8_t len)
{
    uint8_t cts = 0;
    uint8_t cts_val = 0;

    spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
    cs_low(dev);

    raw_spi_transfer_nr(dev, SI446X_CMD_READ_CMD_BUFF);
    cts_val = raw_spi_transfer(dev, 0xFF);
    cts = (cts_val == 0xFF);

    if (cts) {
        for (uint8_t i = 0; i < len; i++)
            ((uint8_t *)buff)[i] = raw_spi_transfer(dev, 0xFF);
    }

    cs_high(dev);
    spi_device_release_bus(dev->spi_dev);

    static uint8_t first_log = 1;
    if (first_log) {
        ESP_LOGI(TAG, "SPI CTS response: 0x%02X (expect 0xFF)", cts_val);
        first_log = 0;
    }

    return cts;
}

static uint8_t waitForResponse(si446x_dev_t *dev, void *out, uint8_t outLen, uint8_t useTimeout)
{
    uint16_t timeout = 4000;
    while (!getResponse(dev, out, outLen)) {
        delay_ms(1);
        if (useTimeout && !--timeout) {
            ESP_LOGW(TAG, "CTS timeout");
            if (dev->cb_cmdtimeout) dev->cb_cmdtimeout((si446x_handle_t)dev, dev->user_data);
            return 0;
        }
    }
    return 1;
}

static void doAPI(si446x_dev_t *dev, void *data, uint8_t len, void *out, uint8_t outLen)
{
    if (waitForResponse(dev, NULL, 0, 1)) {
        spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
        cs_low(dev);

        for (uint8_t i = 0; i < len; i++)
            raw_spi_transfer_nr(dev, ((uint8_t *)data)[i]);

        cs_high(dev);
        spi_device_release_bus(dev->spi_dev);

        if (((uint8_t *)data)[0] == SI446X_CMD_IRCAL)
            waitForResponse(dev, NULL, 0, 0);
        else if (out != NULL)
            waitForResponse(dev, out, outLen, 1);
    }
}

static void setProperties(si446x_dev_t *dev, uint16_t prop, void *values, uint8_t len)
{
    uint8_t data[16] = {
        SI446X_CMD_SET_PROPERTY,
        (uint8_t)(prop >> 8),
        len,
        (uint8_t)prop
    };
    memcpy(data + 4, values, len);
    doAPI(dev, data, len + 4, NULL, 0);
}

static inline void setProperty(si446x_dev_t *dev, uint16_t prop, uint8_t value)
{
    setProperties(dev, prop, &value, 1);
}

static void getProperties(si446x_dev_t *dev, uint16_t prop, void *values, uint8_t len)
{
    uint8_t data[] = {
        SI446X_CMD_GET_PROPERTY,
        (uint8_t)(prop >> 8),
        len,
        (uint8_t)prop
    };
    doAPI(dev, data, sizeof(data), values, len);
}

static inline uint8_t getProperty(si446x_dev_t *dev, uint16_t prop)
{
    uint8_t val;
    getProperties(dev, prop, &val, 1);
    return val;
}

static uint16_t getADC(si446x_dev_t *dev, uint8_t adc_en, uint8_t adc_cfg, uint8_t part)
{
    uint8_t data[6] = {
        SI446X_CMD_GET_ADC_READING,
        adc_en,
        adc_cfg
    };
    doAPI(dev, data, 3, data, 6);
    return (data[part] << 8 | data[part + 1]);
}

static uint8_t getFRR(si446x_dev_t *dev, uint8_t reg)
{
    uint8_t frr = 0;

    spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
    cs_low(dev);
    raw_spi_transfer_nr(dev, reg);
    frr = raw_spi_transfer(dev, 0xFF);
    cs_high(dev);
    spi_device_release_bus(dev->spi_dev);

    return frr;
}

static int16_t getLatchedRSSI(si446x_dev_t *dev)
{
    return rssi_dBm(getFRR(dev, SI446X_CMD_READ_FRR_A));
}

static si446x_state_t getState(si446x_dev_t *dev)
{
    uint8_t state = getFRR(dev, SI446X_CMD_READ_FRR_B);
    if      (state == SI446X_STATE_TX_TUNE) state = SI446X_STATE_TX;
    else if (state == SI446X_STATE_RX_TUNE) state = SI446X_STATE_RX;
    else if (state == SI446X_STATE_READY2 ) state = SI446X_STATE_READY;
    return (si446x_state_t)state;
}

static void setState(si446x_dev_t *dev, si446x_state_t newState)
{
    uint8_t data[] = { SI446X_CMD_CHANGE_STATE, newState };
    doAPI(dev, data, sizeof(data), NULL, 0);
}

static void clearFIFO(si446x_dev_t *dev)
{
    static const uint8_t clearFifo[] = {
        SI446X_CMD_FIFO_INFO,
        SI446X_FIFO_CLEAR_RX | SI446X_FIFO_CLEAR_TX
    };
    doAPI(dev, (uint8_t *)clearFifo, sizeof(clearFifo), NULL, 0);
}

static void interrupt_dev(si446x_dev_t *dev, void *buff)
{
    uint8_t data = SI446X_CMD_GET_INT_STATUS;
    doAPI(dev, &data, sizeof(data), buff, 8);
}

static void interrupt2(si446x_dev_t *dev, void *buff,
                       uint8_t clearPH, uint8_t clearMODEM, uint8_t clearCHIP)
{
    uint8_t data[] = {
        SI446X_CMD_GET_INT_STATUS,
        clearPH,
        clearMODEM,
        clearCHIP
    };
    doAPI(dev, data, sizeof(data), buff, 8);
}

static void resetDevice(si446x_dev_t *dev)
{
    if (dev->pin_sdn >= 0) {
        gpio_set_level(dev->pin_sdn, 1);
        delay_ms(50);
        gpio_set_level(dev->pin_sdn, 0);
        delay_ms(50);
    }
}

static void applyStartupConfig(si446x_dev_t *dev)
{
    const uint8_t *cfg = dev->rf_config ? dev->rf_config : config_data;
    /* Walk the length-prefixed command list until a zero-length terminator */
    uint8_t buff[17];
    for (uint16_t i = 0; cfg[i] != 0; ) {
        uint8_t cmd_len = cfg[i];
        memcpy(buff, &cfg[i], cmd_len + 1u);
        doAPI(dev, &buff[1], buff[0], NULL, 0);
        i += cmd_len + 1u;
    }
}

// ---- Public API ----

si446x_handle_t Si446x_init(const si446x_config_t *config)
{
    si446x_dev_t *dev = calloc(1, sizeof(si446x_dev_t));
    if (!dev) {
        ESP_LOGE(TAG, "Out of memory");
        return NULL;
    }

    dev->pin_sdn = config->pin_sdn;
    dev->pin_irq = config->pin_irq;
    dev->pin_cs  = config->pin_cs;

    dev->cb_rxcomplete = config->cb_rxcomplete;
    dev->cb_rxinvalid  = config->cb_rxinvalid;
    dev->cb_sent       = config->cb_sent;
    dev->cb_rxbegin    = config->cb_rxbegin;
    dev->cb_wut        = config->cb_wut;
    dev->cb_lowbatt    = config->cb_lowbatt;
    dev->cb_cmdtimeout = config->cb_cmdtimeout;
    dev->user_data     = config->user_data;
    dev->rf_config     = config->rf_config;  // NULL → default config_data

    // Configure SDN pin
    if (dev->pin_sdn >= 0) {
        gpio_config_t sdn_conf = {
            .pin_bit_mask = 1ULL << dev->pin_sdn,
            .mode = GPIO_MODE_OUTPUT,
        };
        gpio_config(&sdn_conf);
        gpio_set_level(dev->pin_sdn, 0);
    }

    // Configure CS pin (manual control)
    gpio_config_t cs_conf = {
        .pin_bit_mask = 1ULL << dev->pin_cs,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&cs_conf);
    gpio_set_level(dev->pin_cs, 1);

    // Configure IRQ pin
    if (dev->pin_irq >= 0) {
        gpio_config_t irq_conf = {
            .pin_bit_mask = 1ULL << dev->pin_irq,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        gpio_config(&irq_conf);
    }

    // Initialize SPI bus
    spi_bus_config_t buscfg = {
        .mosi_io_num   = config->pin_mosi,
        .miso_io_num   = config->pin_miso,
        .sclk_io_num   = config->pin_sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 256,
    };

    esp_err_t ret = spi_bus_initialize(config->spi_host, &buscfg, SPI_DMA_DISABLED);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(ret));
        free(dev);
        return NULL;
    }

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = config->spi_clock_speed_hz > 0 ? config->spi_clock_speed_hz : 8000000,
        .mode           = 0,
        .spics_io_num   = -1,
        .queue_size     = 1,
    };

    ret = spi_bus_add_device(config->spi_host, &devcfg, &dev->spi_dev);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SPI device add failed: %s", esp_err_to_name(ret));
        free(dev);
        return NULL;
    }

    dev->mutex = xSemaphoreCreateRecursiveMutex();

    cs_high(dev);
    resetDevice(dev);
    delay_ms(100);

    ESP_LOGI(TAG, "Testing SPI connectivity...");
    {
        spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
        cs_low(dev);
        uint8_t byte0 = raw_spi_transfer(dev, 0x44);
        uint8_t byte1 = raw_spi_transfer(dev, 0xFF);
        uint8_t byte2 = raw_spi_transfer(dev, 0xFF);
        cs_high(dev);
        spi_device_release_bus(dev->spi_dev);
        ESP_LOGI(TAG, "SPI raw test: TX=0x44 -> RX: 0x%02X 0x%02X 0x%02X",
                 byte0, byte1, byte2);

        spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
        cs_low(dev);
        uint8_t nop_rx = raw_spi_transfer(dev, 0x00);
        cs_high(dev);
        spi_device_release_bus(dev->spi_dev);
        ESP_LOGI(TAG, "SPI NOP: TX=0x00 -> RX: 0x%02X", nop_rx);
    }

    ESP_LOGI(TAG, "MISO (GPIO%d) level: %d",
             config->pin_miso, gpio_get_level(config->pin_miso));

    ESP_LOGI(TAG, "Applying startup config...");
    applyStartupConfig(dev);
    interrupt_dev(dev, NULL);
    Si446x_sleep((si446x_handle_t)dev);

    dev->enabledInterrupts[IRQ_PACKET] =
        (1 << SI446X_PACKET_RX_PEND) | (1 << SI446X_CRC_ERROR_PEND);

    ESP_LOGI(TAG, "Si446x initialized");
    return (si446x_handle_t)dev;
}

void Si446x_deinit(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    if (!dev) return;
    spi_bus_remove_device(dev->spi_dev);
    vSemaphoreDelete(dev->mutex);
    free(dev);
}

void Si446x_getInfo(si446x_handle_t handle, si446x_info_t *info)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    uint8_t data[8] = { SI446X_CMD_PART_INFO };
    doAPI(dev, data, 1, data, 8);

    info->chipRev   = data[0];
    info->part      = (data[1] << 8) | data[2];
    info->partBuild = data[3];
    info->id        = (data[4] << 8) | data[5];
    info->customer  = data[6];
    info->romId     = data[7];

    data[0] = SI446X_CMD_FUNC_INFO;
    doAPI(dev, data, 1, data, 6);

    info->revExternal = data[0];
    info->revBranch   = data[1];
    info->revInternal = data[2];
    info->patch       = (data[3] << 8) | data[4];
    info->func        = data[5];
}

int16_t Si446x_getRSSI(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY);
    uint8_t data[3] = { SI446X_CMD_GET_MODEM_STATUS, 0xFF };
    doAPI(dev, data, 2, data, 3);
    int16_t rssi = rssi_dBm(data[2]);
    xSemaphoreGiveRecursive(dev->mutex);
    return rssi;
}

si446x_state_t Si446x_getState(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY);
    si446x_state_t state = getState(dev);
    xSemaphoreGiveRecursive(dev->mutex);
    return state;
}

void Si446x_setTxPower(si446x_handle_t handle, uint8_t pwr)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    setProperty(dev, SI446X_PA_PWR_LVL, pwr);
}

void Si446x_setLowBatt(si446x_handle_t handle, uint16_t voltage)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    setProperty(dev, SI446X_GLOBAL_LOW_BATT_THRESH, (voltage / 50) - 30);
}

void Si446x_setupWUT(si446x_handle_t handle, uint8_t r, uint16_t m,
                     uint8_t ldc, uint8_t config)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    if (!(config & (SI446X_WUT_RUN | SI446X_WUT_BATT | SI446X_WUT_RX)))
        return;

    setProperty(dev, SI446X_GLOBAL_WUT_CONFIG, 0);

    uint8_t doRun  = !!(config & SI446X_WUT_RUN);
    uint8_t doBatt = !!(config & SI446X_WUT_BATT);
    uint8_t doRx   = (config & SI446X_WUT_RX);

    uint8_t intChip = 0;
    intChip |= doBatt << SI446X_INT_CTL_CHIP_LOW_BATT_EN;
    intChip |= doRun  << SI446X_INT_CTL_CHIP_WUT_EN;
    dev->enabledInterrupts[IRQ_CHIP] = intChip;
    setProperty(dev, SI446X_INT_CTL_CHIP_ENABLE, intChip);

    if (getProperty(dev, SI446X_GLOBAL_CLK_CFG) != SI446X_DIVIDED_CLK_32K_SEL_RC) {
        setProperty(dev, SI446X_GLOBAL_CLK_CFG, SI446X_DIVIDED_CLK_32K_SEL_RC);
        delay_us(300);
    }

    uint8_t properties[5];
    properties[0]  = doRx   ? SI446X_GLOBAL_WUT_CONFIG_WUT_LDC_EN_RX : 0;
    properties[0] |= doBatt << SI446X_GLOBAL_WUT_CONFIG_WUT_LBD_EN;
    properties[0] |= 1 << SI446X_GLOBAL_WUT_CONFIG_WUT_EN;
    properties[1]  = m >> 8;
    properties[2]  = m;
    properties[3]  = r | SI446X_LDC_MAX_PERIODS_TWO | (1 << SI446X_WUT_SLEEP);
    properties[4]  = ldc;
    setProperties(dev, SI446X_GLOBAL_WUT_CONFIG, properties, sizeof(properties));
}

void Si446x_disableWUT(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    setProperty(dev, SI446X_GLOBAL_WUT_CONFIG, 0);
    setProperty(dev, SI446X_GLOBAL_CLK_CFG, 0);
}

void Si446x_setupCallback(si446x_handle_t handle, uint16_t callbacks, uint8_t state)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    uint8_t data[2];
    getProperties(dev, SI446X_INT_CTL_PH_ENABLE, data, sizeof(data));

    if (state) {
        data[0] |=  callbacks >> 8;
        data[1] |=  callbacks;
    } else {
        data[0] &= ~(callbacks >> 8);
        data[1] &= ~callbacks;
    }

    dev->enabledInterrupts[IRQ_PACKET] = data[0];
    dev->enabledInterrupts[IRQ_MODEM]  = data[1];
    setProperties(dev, SI446X_INT_CTL_PH_ENABLE, data, sizeof(data));
}

uint8_t Si446x_sleep(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    if (getState(dev) == SI446X_STATE_TX)
        return 0;
    setState(dev, SI446X_STATE_SLEEP);
    return 1;
}

void Si446x_read(si446x_handle_t handle, void *buff, uint8_t len)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY);
    spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
    cs_low(dev);

    raw_spi_transfer_nr(dev, SI446X_CMD_READ_RX_FIFO);
    for (uint8_t i = 0; i < len; i++)
        ((uint8_t *)buff)[i] = raw_spi_transfer(dev, 0xFF);

    cs_high(dev);
    spi_device_release_bus(dev->spi_dev);
    xSemaphoreGiveRecursive(dev->mutex);
}

uint8_t Si446x_TX(si446x_handle_t handle, void *packet, uint8_t len,
                  uint8_t channel, si446x_state_t onTxFinish)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
#if SI446X_FIXED_LENGTH
    ((void)(len));
#endif

    xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY);
    if (getState(dev) == SI446X_STATE_TX) {
        xSemaphoreGiveRecursive(dev->mutex);
        return 0;
    }

    setState(dev, IDLE_STATE);
    clearFIFO(dev);
    interrupt2(dev, NULL, 0, 0, 0xFF);

    spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY);
    cs_low(dev);

    raw_spi_transfer_nr(dev, SI446X_CMD_WRITE_TX_FIFO);
#if !SI446X_FIXED_LENGTH
    raw_spi_transfer_nr(dev, len);
    for (uint8_t i = 0; i < len; i++)
        raw_spi_transfer_nr(dev, ((uint8_t *)packet)[i]);
#else
    for (uint8_t i = 0; i < SI446X_FIXED_LENGTH; i++)
        raw_spi_transfer_nr(dev, ((uint8_t *)packet)[i]);
#endif

    cs_high(dev);
    spi_device_release_bus(dev->spi_dev);

#if !SI446X_FIXED_LENGTH
    setProperty(dev, SI446X_PKT_FIELD_2_LENGTH_LOW, len);
#endif

    uint8_t data[] = {
        SI446X_CMD_START_TX,
        channel,
        (uint8_t)(onTxFinish << 4),
        0,
        SI446X_FIXED_LENGTH,
        0,
        0
    };
    doAPI(dev, data, sizeof(data), NULL, 0);

#if !SI446X_FIXED_LENGTH
    setProperty(dev, SI446X_PKT_FIELD_2_LENGTH_LOW, MAX_PACKET_LEN);
#endif

    xSemaphoreGiveRecursive(dev->mutex);
    return 1;
}

void Si446x_RX(si446x_handle_t handle, uint8_t channel)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY);
    setState(dev, IDLE_STATE);
    clearFIFO(dev);
    interrupt2(dev, NULL, 0, 0, 0xFF);

    uint8_t data[] = {
        SI446X_CMD_START_RX,
        channel,
        0,
        0,
        SI446X_FIXED_LENGTH,
        SI446X_STATE_NOCHANGE,
        IDLE_STATE,
        SI446X_STATE_SLEEP
    };
    doAPI(dev, data, sizeof(data), NULL, 0);
    xSemaphoreGiveRecursive(dev->mutex);
}

uint16_t Si446x_adc_gpio(si446x_handle_t handle, uint8_t pin)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    return getADC(dev, SI446X_ADC_CONV_GPIO | pin,
                  (SI446X_ADC_SPEED << 4) | SI446X_ADC_RANGE_3P6, 0);
}

uint16_t Si446x_adc_battery(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    uint16_t result = getADC(dev, SI446X_ADC_CONV_BATT, (SI446X_ADC_SPEED << 4), 2);
    return ((uint32_t)result * 75) / 32;
}

float Si446x_adc_temperature(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    float result = (float)getADC(dev, SI446X_ADC_CONV_TEMP, (SI446X_ADC_SPEED << 4), 4);
    return (899.0f / 4096.0f) * result - 293.0f;
}

void Si446x_writeGPIO(si446x_handle_t handle, si446x_gpio_t pin, uint8_t value)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    uint8_t data[] = {
        SI446X_CMD_GPIO_PIN_CFG,
        SI446X_GPIO_MODE_DONOTHING,
        SI446X_GPIO_MODE_DONOTHING,
        SI446X_GPIO_MODE_DONOTHING,
        SI446X_GPIO_MODE_DONOTHING,
        SI446X_NIRQ_MODE_DONOTHING,
        SI446X_SDO_MODE_DONOTHING,
        SI446X_GPIO_DRV_HIGH
    };
    data[pin + 1] = value;
    doAPI(dev, data, sizeof(data), NULL, 0);
}

uint8_t Si446x_readGPIO(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    uint8_t data[4] = { SI446X_CMD_GPIO_PIN_CFG };
    doAPI(dev, data, 1, data, sizeof(data));
    return data[0] >> 7
         | (data[1] & 0x80) >> 6
         | (data[2] & 0x80) >> 5
         | (data[3] & 0x80) >> 4;
}

uint8_t Si446x_dump(si446x_handle_t handle, void *buff, uint8_t group)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    static const uint8_t groupSizes[] = {
        SI446X_PROP_GROUP_GLOBAL,       0x0A,
        SI446X_PROP_GROUP_INT,          0x04,
        SI446X_PROP_GROUP_FRR,          0x04,
        SI446X_PROP_GROUP_PREAMBLE,     0x0E,
        SI446X_PROP_GROUP_SYNC,         0x06,
        SI446X_PROP_GROUP_PKT,          0x40,
        SI446X_PROP_GROUP_MODEM,        0x60,
        SI446X_PROP_GROUP_MODEM_CHFLT,  0x24,
        SI446X_PROP_GROUP_PA,           0x07,
        SI446X_PROP_GROUP_SYNTH,        0x08,
        SI446X_PROP_GROUP_MATCH,        0x0C,
        SI446X_PROP_GROUP_FREQ_CONTROL, 0x08,
        SI446X_PROP_GROUP_RX_HOP,       0x42,
        SI446X_PROP_GROUP_PTI,          0x04
    };

    uint8_t length = 0;
    for (uint8_t i = 0; i < sizeof(groupSizes); i += 2) {
        if (groupSizes[i] == group) { length = groupSizes[i + 1]; break; }
    }

    if (buff == NULL) return length;

    for (uint8_t i = 0; i < length; i += 16) {
        uint8_t count = length - i;
        if (count > 16) count = 16;
        getProperties(dev, (group << 8) | i, ((uint8_t *)buff) + i, count);
    }

    return length;
}

void Si446x_SERVICE(si446x_handle_t handle)
{
    si446x_dev_t *dev = (si446x_dev_t *)handle;
    xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY);

    uint8_t interrupts[8];
    interrupt_dev(dev, interrupts);

    interrupts[2] &= dev->enabledInterrupts[IRQ_PACKET];
    interrupts[4] &= dev->enabledInterrupts[IRQ_MODEM];
    interrupts[6] &= dev->enabledInterrupts[IRQ_CHIP];

    if (interrupts[4] & (1 << SI446X_SYNC_DETECT_PEND)) {
        if (dev->cb_rxbegin)
            dev->cb_rxbegin(handle, getLatchedRSSI(dev), dev->user_data);
    }

    if (interrupts[2] & (1 << SI446X_PACKET_RX_PEND)) {
#if !SI446X_FIXED_LENGTH
        uint8_t len = 0;
        Si446x_read(handle, &len, 1);
#else
        uint8_t len = SI446X_FIXED_LENGTH;
#endif
        if (dev->cb_rxcomplete)
            dev->cb_rxcomplete(handle, len, getLatchedRSSI(dev), dev->user_data);
    }

    if (interrupts[2] & (1 << SI446X_CRC_ERROR_PEND)) {
#if IDLE_STATE == SI446X_STATE_READY
        if (getState(dev) == SI446X_STATE_SPI_ACTIVE)
            setState(dev, IDLE_STATE);
#endif
        if (dev->cb_rxinvalid)
            dev->cb_rxinvalid(handle, getLatchedRSSI(dev), dev->user_data);
    }

    if (interrupts[2] & (1 << SI446X_PACKET_SENT_PEND)) {
        if (dev->cb_sent) dev->cb_sent(handle, dev->user_data);
    }

    if (interrupts[6] & (1 << SI446X_LOW_BATT_PEND)) {
        if (dev->cb_lowbatt) dev->cb_lowbatt(handle, dev->user_data);
    }

    if (interrupts[6] & (1 << SI446X_WUT_PEND)) {
        if (dev->cb_wut) dev->cb_wut(handle, dev->user_data);
    }

    xSemaphoreGiveRecursive(dev->mutex);
}

