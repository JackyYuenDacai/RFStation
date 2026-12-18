/*
 * Si4463 Radio Library for ESP-IDF
 * Ported from AVR/Arduino library by Zak Kemble
 * Original: http://blog.zakkemble.co.uk/si4463-radio-library-avr-arduino/
 * Original License: GNU GPL v3
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#include "si446x.h"
#include "si446x_defs.h"
#include "radio_config.h"

static const char *TAG = "si446x";
static const uint8_t config_data[] = RADIO_CONFIGURATION_DATA_ARRAY;

#define IDLE_STATE SI446X_IDLE_MODE
#define CHIP_ERRORS ((1u << SI446X_CMD_ERROR_PEND) | (1u << SI446X_FIFO_ERROR_PEND))
#define MAX_CMD_LENGTH 16
#define CTS_TIMEOUT_MS 100
// Even the longest 10 ksymbol/s frame takes under 60 ms with these profiles.
#define PACKET_TIMEOUT_TICKS pdMS_TO_TICKS(250)

typedef struct si446x_dev_s {
    si446x_config_t config;
    spi_device_handle_t spi_dev;
    SemaphoreHandle_t mutex;
    bool owns_bus;
    uint16_t callbacks;
    bool tx_pending;
    bool rx_started;
    TickType_t tx_start;
    TickType_t rx_start;
    uint8_t payload_remaining;
    uint8_t fixed_len;
    bool profile_dirty;
    bool frequency_dirty;
    uint32_t carrier_hz;
    uint8_t modulation;
} si446x_dev_t;

// Callbacks may read the FIFO and re-arm the same device synchronously.
static bool lock(si446x_dev_t *dev)
{
    return dev && dev->mutex && xSemaphoreTakeRecursive(dev->mutex, portMAX_DELAY) == pdTRUE;
}

static void unlock(si446x_dev_t *dev)
{
    xSemaphoreGiveRecursive(dev->mutex);
}

static bool transferByte(si446x_dev_t *dev, uint8_t tx, uint8_t *rx)
{
    spi_transaction_t t = {
        .flags = SPI_TRANS_USE_RXDATA | SPI_TRANS_USE_TXDATA,
        .length = 8,
    };
    t.tx_data[0] = tx;
    if (spi_device_polling_transmit(dev->spi_dev, &t) != ESP_OK) return false;
    if (rx) *rx = t.rx_data[0];
    return true;
}

// Keep CS asserted over a command and its immediate data, including the
// conditional response following CTS. Always release the bus after an error.
static bool exchange(si446x_dev_t *dev, const uint8_t *tx, size_t tx_len,
                     uint8_t *rx, size_t rx_len)
{
    if (spi_device_acquire_bus(dev->spi_dev, portMAX_DELAY) != ESP_OK) return false;
    bool ok = gpio_set_level(dev->config.pin_cs, 0) == ESP_OK;
    for (size_t i = 0; ok && i < tx_len; ++i) {
        ok = transferByte(dev, tx[i], NULL);
    }
    for (size_t i = 0; ok && i < rx_len; ++i) {
        ok = transferByte(dev, 0xFF, &rx[i]);
        if (ok && tx[0] == SI446X_CMD_READ_CMD_BUFF && i == 0 && rx[0] != 0xFF) break;
    }
    if (gpio_set_level(dev->config.pin_cs, 1) != ESP_OK) ok = false;
    spi_device_release_bus(dev->spi_dev);
    return ok;
}

static bool waitForResponse(si446x_dev_t *dev, void *out, uint8_t len)
{
    const uint8_t cmd = SI446X_CMD_READ_CMD_BUFF;
    uint8_t reply[MAX_CMD_LENGTH + 1];
    if (len > MAX_CMD_LENGTH) return false;
    // Most commands take only a few microseconds. After a few fast polls yield
    // to FreeRTOS, including for POWER_UP and IRCAL, with a finite retry budget.
    for (unsigned i = 0; i < 4u + pdMS_TO_TICKS(CTS_TIMEOUT_MS); ++i) {
        if (!exchange(dev, &cmd, 1, reply, len + 1)) return false;
        if (reply[0] == 0xFF) {
            if (len) memcpy(out, &reply[1], len);
            return true;
        }
        if (i < 4) esp_rom_delay_us(10);
        else vTaskDelay(1);
    }
    ESP_LOGW(TAG, "CTS timeout on CS %d", dev->config.pin_cs);
    if (dev->config.cb_cmdtimeout) dev->config.cb_cmdtimeout(dev, dev->config.user_data);
    return false;
}

static bool doAPI(si446x_dev_t *dev, const uint8_t *data, uint8_t len, void *out, uint8_t out_len)
{
    if (!waitForResponse(dev, NULL, 0) || !exchange(dev, data, len, NULL, 0)) return false;
    // Reading CTS immediately after SLEEP would wake the device.
    if (data[0] == SI446X_CMD_CHANGE_STATE && len == 2 && data[1] == SI446X_STATE_SLEEP) {
        return true;
    }
    return waitForResponse(dev, out, out_len);
}

static bool setProperties(si446x_dev_t *dev, uint16_t prop, const uint8_t *values, uint8_t len)
{
    uint8_t data[MAX_CMD_LENGTH] = {
        SI446X_CMD_SET_PROPERTY, (uint8_t)(prop >> 8), len, (uint8_t)prop
    };
    if (len > sizeof(data) - 4) return false;
    memcpy(data + 4, values, len);
    return doAPI(dev, data, len + 4, NULL, 0);
}

static bool setProperty(si446x_dev_t *dev, uint16_t prop, uint8_t value)
{
    return setProperties(dev, prop, &value, 1);
}

static bool getProperties(si446x_dev_t *dev, uint16_t prop, void *values, uint8_t len)
{
    const uint8_t cmd[] = {
        SI446X_CMD_GET_PROPERTY, (uint8_t)(prop >> 8), len, (uint8_t)prop
    };
    return doAPI(dev, cmd, sizeof(cmd), values, len);
}

static int16_t rssi_dBm(uint8_t value)
{
    return value / 2 - 134;
}

static si446x_state_t getState(si446x_dev_t *dev)
{
    const uint8_t cmd = SI446X_CMD_READ_FRR_B;
    uint8_t state;
    if (!exchange(dev, &cmd, 1, &state, 1) || state > SI446X_STATE_RX) {
        return SI446X_STATE_NOCHANGE;
    }
    if (state == SI446X_STATE_TX_TUNE) return SI446X_STATE_TX;
    if (state == SI446X_STATE_RX_TUNE) return SI446X_STATE_RX;
    if (state == SI446X_STATE_READY2) return SI446X_STATE_READY;
    return (si446x_state_t)state;
}

static bool setState(si446x_dev_t *dev, si446x_state_t newState)
{
    const uint8_t data[] = { SI446X_CMD_CHANGE_STATE, newState };
    return doAPI(dev, data, sizeof(data), NULL, 0);
}

static bool readInterrupts(si446x_dev_t *dev, uint8_t status[8])
{
    // Zeroes clear the pending bits after reading them.
    const uint8_t cmd[] = { SI446X_CMD_GET_INT_STATUS, 0, 0, 0 };
    if (!doAPI(dev, cmd, sizeof(cmd), status, 8)) return false;
    if (status[6] & CHIP_ERRORS) {
        ESP_LOGW(TAG, "Si446x command or FIFO error on CS %d (0x%02x)",
                 dev->config.pin_cs, status[6]);
        return false;
    }
    return true;
}

static bool applyStartupConfig(si446x_dev_t *dev, const uint8_t *cfg, size_t size)
{
    // A WDS profile starts with POWER_UP and ends in a zero length byte.
    if (size < 9 || cfg[0] != 7 || cfg[1] != SI446X_CMD_POWER_UP) return false;
    for (size_t i = 0; i < size; ) {
        uint8_t len = cfg[i++];
        if (!len) return i == size;
        if (len > MAX_CMD_LENGTH || len > size - i) return false;
        if (!doAPI(dev, &cfg[i], len, NULL, 0)) return false;
        i += len;
    }
    return false;
}

static bool configurePins(const si446x_config_t *config)
{
    if (config->pin_cs < 0 || config->pin_cs >= 64 ||
        config->pin_sdn >= 64 || config->pin_irq >= 64) return false;

    gpio_config_t gpio = {
        .pin_bit_mask = 1ULL << config->pin_cs,
        .mode = GPIO_MODE_OUTPUT,
    };
    if (gpio_config(&gpio) != ESP_OK || gpio_set_level(config->pin_cs, 1) != ESP_OK) return false;

    if (config->pin_sdn >= 0) {
        gpio.pin_bit_mask = 1ULL << config->pin_sdn;
        if (gpio_config(&gpio) != ESP_OK || gpio_set_level(config->pin_sdn, 1) != ESP_OK) return false;
        vTaskDelay(pdMS_TO_TICKS(50));
        if (gpio_set_level(config->pin_sdn, 0) != ESP_OK) return false;
    }
    if (config->pin_irq >= 0) {
        gpio.pin_bit_mask = 1ULL << config->pin_irq;
        gpio.mode = GPIO_MODE_INPUT;
        gpio.pull_up_en = GPIO_PULLUP_ENABLE;
        if (gpio_config(&gpio) != ESP_OK) return false;
    }
    return true;
}

si446x_handle_t Si446x_init(const si446x_config_t *config)
{
    if (!config || config->spi_clock_speed_hz > 10000000 ||
        (config->rf_config && !config->rf_config_size)) return NULL;

    si446x_dev_t *dev = calloc(1, sizeof(*dev));
    if (!dev) return NULL;
    dev->config = *config;
    dev->config.rf_config = NULL;  // The profile buffer only has to outlive this call.
    dev->config.rf_config_size = 0;
    dev->mutex = xSemaphoreCreateRecursiveMutex();
    if (!dev->mutex || !configurePins(config)) goto fail;

    spi_bus_config_t buscfg = {
        .mosi_io_num = config->pin_mosi,
        .miso_io_num = config->pin_miso,
        .sclk_io_num = config->pin_sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64,
    };
    // Keep the radios on non-DMA SPI while LCD DMA is active.
    esp_err_t ret = spi_bus_initialize(config->spi_host, &buscfg, SPI_DMA_DISABLED);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) goto fail;
    dev->owns_bus = ret == ESP_OK;

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = config->spi_clock_speed_hz > 0 ? config->spi_clock_speed_hz : 8000000,
        .mode = 0,
        .spics_io_num = -1,
        .queue_size = 1,
    };
    if (spi_bus_add_device(config->spi_host, &devcfg, &dev->spi_dev) != ESP_OK) goto fail;

    vTaskDelay(pdMS_TO_TICKS(100));
    const uint8_t *cfg = config->rf_config ? config->rf_config : config_data;
    size_t size = config->rf_config ? config->rf_config_size : sizeof(config_data);
    si446x_info_t info;
    uint8_t status[8];
    if (!applyStartupConfig(dev, cfg, size) || !Si446x_getInfo(dev, &info) ||
        !readInterrupts(dev, status) || !setState(dev, SI446X_STATE_SLEEP)) goto fail;

    if (config->cb_sent) dev->callbacks |= SI446X_CBS_SENT;
    if (config->cb_rxbegin) dev->callbacks |= SI446X_CBS_RXBEGIN;
    ESP_LOGI(TAG, "Si4464 initialized on CS %d", config->pin_cs);
    return dev;

fail:
    ESP_LOGE(TAG, "Radio initialization failed on CS %d", config->pin_cs);
    Si446x_deinit(dev);
    return NULL;
}

void Si446x_deinit(si446x_handle_t dev)
{
    if (!dev) return;
    if (dev->spi_dev) spi_bus_remove_device(dev->spi_dev);
    if (dev->owns_bus) spi_bus_free(dev->config.spi_host);
    if (dev->mutex) vSemaphoreDelete(dev->mutex);
    free(dev);
}

uint8_t Si446x_getInfo(si446x_handle_t dev, si446x_info_t *info)
{
    if (!info) return 0;
    *info = (si446x_info_t){0};
    if (!lock(dev)) return 0;
    const uint8_t part_cmd = SI446X_CMD_PART_INFO;
    const uint8_t func_cmd = SI446X_CMD_FUNC_INFO;
    uint8_t part[8], func[6];
    // A floating MISO can look like permanent CTS (all ones). Verify the
    // expected part on every query, including diagnostics after startup.
    bool ok = doAPI(dev, &part_cmd, 1, part, sizeof(part)) &&
              part[1] == 0x44 && part[2] == 0x64 &&
              doAPI(dev, &func_cmd, 1, func, sizeof(func));
    if (ok) {
        info->chipRev = part[0];
        info->part = (part[1] << 8) | part[2];
        info->partBuild = part[3];
        info->id = (part[4] << 8) | part[5];
        info->customer = part[6];
        info->romId = part[7];
        info->revExternal = func[0];
        info->revBranch = func[1];
        info->revInternal = func[2];
        info->patch = (func[3] << 8) | func[4];
        info->func = func[5];
    }
    unlock(dev);
    return ok;
}

int16_t Si446x_getRSSI(si446x_handle_t dev)
{
    if (!lock(dev)) return SI446X_RSSI_INVALID;
    const uint8_t cmd[] = { SI446X_CMD_GET_MODEM_STATUS, 0xFF };
    uint8_t data[3];
    bool ok = doAPI(dev, cmd, sizeof(cmd), data, sizeof(data));
    unlock(dev);
    return ok ? rssi_dBm(data[2]) : SI446X_RSSI_INVALID;
}

si446x_state_t Si446x_getState(si446x_handle_t dev)
{
    if (!lock(dev)) return SI446X_STATE_NOCHANGE;
    si446x_state_t state = getState(dev);
    unlock(dev);
    return state;
}

uint8_t Si446x_setupCallback(si446x_handle_t dev, uint16_t callbacks, uint8_t state)
{
    if (!lock(dev)) return 0;
    // The driver needs both events even if the application disables callbacks.
    if (state) dev->callbacks |= callbacks;
    else dev->callbacks &= ~callbacks;
    unlock(dev);
    return 1;
}

static bool canRetune(si446x_dev_t *dev)
{
    if (dev->tx_pending) return false;
    si446x_state_t state = getState(dev);
    return state != SI446X_STATE_NOCHANGE && state != SI446X_STATE_TX;
}

static bool prepareRadio(si446x_dev_t *dev)
{
    const uint8_t clear[] = { SI446X_CMD_FIFO_INFO, SI446X_FIFO_CLEAR_RX | SI446X_FIFO_CLEAR_TX };
    uint8_t status[8];
    if (!canRetune(dev) || !setState(dev, IDLE_STATE)) return false;
    dev->rx_started = false;
    dev->payload_remaining = 0;
    return doAPI(dev, clear, sizeof(clear), NULL, 0) && readInterrupts(dev, status);
}

// Si4464 rev 1.4 §5.3.1. Both RFStation WDS profiles have a 30 MHz XO,
// high-performance (x2) synthesizer and fixed -468.75 kHz RX IF.
static uint32_t pllWord(uint32_t hz, uint8_t divider)
{
    return ((uint64_t)hz * divider * (1u << 19) + 30000000u) / 60000000u;
}

uint8_t Si446x_setFrequency(si446x_handle_t dev, uint32_t hz)
{
    uint8_t divider = Si446x_frequencyDivider(hz);
    if (!divider || !lock(dev)) return 0;
    if (dev->tx_pending) {
        unlock(dev);
        return 0;
    }
    if (!dev->frequency_dirty && hz == dev->carrier_hz) {
        unlock(dev);
        return 1;
    }
    if (!prepareRadio(dev)) {
        unlock(dev);
        return 0;
    }
    if (!dev->modulation) {
        uint8_t mode;
        if (!getProperties(dev, 0x2000, &mode, 1) || (mode != 1 && mode != 2)) {
            unlock(dev);
            return 0;
        }
        dev->modulation = mode;  // OOK or 20 kHz deviation 2FSK
    }
    uint8_t band = divider == 24 ? 5 : divider == 16 ? 4 :
                   divider == 12 ? 3 : divider == 8 ? 2 : 0;
    // PRO2 modem calculator gain/limiter words for our 10 ksym/s WDS filters.
    // The estimator scale depends on PLL resolution. Preserve the R1 gain flag
    // and leave AFC feedback off on both radios. BAND 1 (/6) is unsupported.
    static const uint16_t afc[2][6][2] = {
        { [0] = {0x002c, 0x0ceb}, [2] = {0x0057, 0x0d11}, [3] = {0x0083, 0x0d04},
          [4] = {0x00af, 0x0cfe}, [5] = {0x0106, 0x0d04} },
        { [0] = {0x800f, 0x16fe}, [2] = {0x801d, 0x17c9}, [3] = {0x802c, 0x1783},
          [4] = {0x803a, 0x17c9}, [5] = {0x8057, 0x17c9} },
    };
    const uint16_t *scale = afc[dev->modulation - 1][band];
    const uint8_t estimator[] = { scale[0] >> 8, scale[0], scale[1] >> 8, scale[1] };
    uint32_t word = pllWord(hz, divider);
    // The fractional term must be in [1,2), including at integer boundaries.
    uint32_t fraction = 0x80000u | (word & 0x7ffffu);
    const uint8_t synth[] = {
        (word >> 19) - 1, fraction >> 16, fraction >> 8, fraction,
        0, 0, 0x20, (uint8_t)(-(divider / 4))
    };
    uint32_t if_word = (0x40000u - 4096u * divider) & 0x3ffffu;
    uint32_t dev_word = dev->modulation == 2 ? pllWord(20000, divider) : 0;
    const uint8_t rx_if[] = { if_word >> 16, if_word >> 8, if_word };
    const uint8_t deviation[] = { dev_word >> 16, dev_word >> 8, dev_word };
    // Write each channel as an absolute carrier. This avoids accumulated
    // channel-step rounding error and handles crossing a divider boundary.
    uint8_t status[8], verify[sizeof(synth)], clk, read_if[sizeof(rx_if)], read_dev[sizeof(deviation)];
    bool change_band = dev->frequency_dirty || Si446x_frequencyDivider(dev->carrier_hz) != divider;
    bool ok = (!change_band ||
               (setProperty(dev, 0x2051, 0x08 | band) &&
                setProperties(dev, 0x201b, rx_if, sizeof(rx_if)) &&
                setProperties(dev, 0x200a, deviation, sizeof(deviation)) &&
                setProperties(dev, 0x202e, estimator, sizeof(estimator)) &&
                getProperties(dev, 0x201b, read_if, sizeof(read_if)) &&
                getProperties(dev, 0x200a, read_dev, sizeof(read_dev)) &&
                !memcmp(read_if, rx_if, sizeof(rx_if)) &&
                !memcmp(read_dev, deviation, sizeof(deviation)))) &&
              setProperties(dev, 0x4000, synth, sizeof(synth)) &&
              getProperties(dev, 0x4000, verify, sizeof(verify)) &&
              getProperties(dev, 0x2051, &clk, 1) && readInterrupts(dev, status) &&
              !memcmp(verify, synth, sizeof(synth)) && clk == (0x08 | band);
    dev->frequency_dirty = !ok;
    if (ok) dev->carrier_hz = hz;
    unlock(dev);
    return ok;
}

uint8_t Si446x_setPacketProfile(si446x_handle_t dev, uint8_t fixed_len, uint16_t sync_word)
{
    if (fixed_len > SI446X_MAX_PACKET_LEN || !lock(dev)) return 0;
    if (!prepareRadio(dev)) {
        unlock(dev);
        return 0;
    }

    // AN626: field 1 holds either the length or the entire fixed payload.
    // TX and RX have separate field lengths. Start the CRC on field 1,
    // and send/check it only at the end of the last active field.
    const uint8_t sync[] = { (uint8_t)(sync_word >> 8), (uint8_t)sync_word };
    const uint8_t length[] = { fixed_len ? 0 : 0x0A, fixed_len ? 0 : 1 };
    const uint8_t tx_fields[] = {
        0, fixed_len ? fixed_len : 1, 0x04, fixed_len ? 0xA2 : 0x82,
        0, fixed_len ? 0 : SI446X_MAX_PACKET_LEN, 0, fixed_len ? 0 : 0x22
    };
    const uint8_t rx_fields[] = {
        0, fixed_len ? fixed_len : 1, 0x04, fixed_len ? 0x8A : 0x82,
        0, fixed_len ? 0 : SI446X_MAX_PACKET_LEN, 0, fixed_len ? 0 : 0x0A
    };
    uint8_t status[8];
    bool ok = setProperties(dev, 0x1101, sync, sizeof(sync)) &&
              setProperties(dev, PKT_PROP(0x08), length, sizeof(length)) &&
              setProperties(dev, SI446X_PKT_FIELD_1_LENGTH, tx_fields, sizeof(tx_fields)) &&
              setProperties(dev, PKT_PROP(0x21), rx_fields, sizeof(rx_fields)) &&
              readInterrupts(dev, status);
    // No traffic is safe after partial writes until a complete profile is set.
    dev->profile_dirty = !ok;
    if (ok) dev->fixed_len = fixed_len;
    unlock(dev);
    return ok;
}

uint8_t Si446x_sleep(si446x_handle_t dev)
{
    if (!lock(dev)) return 0;
    bool ok = canRetune(dev) && setState(dev, SI446X_STATE_SLEEP);
    if (ok) {
        dev->rx_started = false;
        dev->payload_remaining = 0;
    }
    unlock(dev);
    return ok;
}

uint8_t Si446x_read(si446x_handle_t dev, void *buff, uint8_t len)
{
    if (!buff || !len || !lock(dev)) return 0;
    const uint8_t cmd = SI446X_CMD_READ_RX_FIFO;
    bool ok = len <= dev->payload_remaining && exchange(dev, &cmd, 1, buff, len);
    if (ok) dev->payload_remaining -= len;
    else dev->payload_remaining = 0;
    unlock(dev);
    return ok;
}

uint8_t Si446x_TX(si446x_handle_t dev, const void *packet, uint8_t len,
                  uint8_t channel, si446x_state_t onTxFinish)
{
    if (!packet || !len || len > SI446X_MAX_PACKET_LEN ||
        (onTxFinish != SI446X_STATE_RX && onTxFinish != SI446X_STATE_READY &&
         onTxFinish != SI446X_STATE_SLEEP) || !lock(dev)) return 0;
    if (dev->frequency_dirty || (dev->carrier_hz && channel) || dev->profile_dirty ||
        (dev->fixed_len && dev->fixed_len != len) || !prepareRadio(dev)) {
        unlock(dev);
        return 0;
    }

    uint8_t fifo[SI446X_MAX_PACKET_LEN + 2] = { SI446X_CMD_WRITE_TX_FIFO };
    size_t offset = 1;
    if (!dev->fixed_len) fifo[offset++] = len;
    memcpy(fifo + offset, packet, len);

    // TX_LEN=0 uses the TX field properties. Split RX fields keep the full RX
    // limit when the hardware automatically returns to RX after transmission.
    const uint8_t start[] = {
        SI446X_CMD_START_TX, channel, (uint8_t)(onTxFinish << 4), 0, 0, 0, 0
    };
    bool ok = (dev->fixed_len || setProperty(dev, SI446X_PKT_FIELD_2_LENGTH_LOW, len)) &&
              exchange(dev, fifo, offset + len, NULL, 0) &&
              doAPI(dev, start, sizeof(start), NULL, 0);
    if (ok) {
        dev->tx_pending = true;
        dev->tx_start = xTaskGetTickCount();
    }
    unlock(dev);
    return ok;
}

uint8_t Si446x_RX(si446x_handle_t dev, uint8_t channel)
{
    if (!lock(dev)) return 0;
    // On CRC errors enter SLEEP before re-arming (Si4464-B1B erratum 2.14).
    const uint8_t start[] = {
        SI446X_CMD_START_RX, channel, 0, 0, 0, SI446X_STATE_NOCHANGE,
        IDLE_STATE, SI446X_STATE_SLEEP
    };
    bool ok = !dev->frequency_dirty && !(dev->carrier_hz && channel) &&
              !dev->profile_dirty && prepareRadio(dev) && doAPI(dev, start, sizeof(start), NULL, 0);
    unlock(dev);
    return ok;
}

static bool receivePacket(si446x_dev_t *dev, uint8_t *length)
{
    const uint8_t count_cmd[] = { SI446X_CMD_FIFO_INFO, 0 };
    const uint8_t read_cmd = SI446X_CMD_READ_RX_FIFO;
    uint8_t info[2];
    if (!doAPI(dev, count_cmd, sizeof(count_cmd), info, sizeof(info))) return false;

    // Distinguish transport failures (false) from malformed packets (length 0).
    uint8_t count = info[0];
    *length = 0;
    if (dev->fixed_len) {
        if (count == dev->fixed_len) *length = count;
    } else if (count >= 2 && count <= SI446X_MAX_PACKET_LEN + 1) {
        uint8_t prefix;
        if (!exchange(dev, &read_cmd, 1, &prefix, 1)) return false;
        if (prefix == count - 1) *length = prefix;
    }
    return true;
}

static bool serviceRadio(si446x_dev_t *dev)
{
    uint8_t status[8];
    if (!readInterrupts(dev, status)) return false;
    const si446x_config_t *cfg = &dev->config;
    TickType_t now = xTaskGetTickCount();

    // Dispatch SENT before any RX callback, which may immediately re-arm RX.
    if (dev->tx_pending) {
        if (status[2] & (1u << SI446X_PACKET_SENT_PEND)) {
            dev->tx_pending = false;
            if ((dev->callbacks & SI446X_CBS_SENT) && cfg->cb_sent) {
                cfg->cb_sent(dev, cfg->user_data);
            }
        } else if ((TickType_t)(now - dev->tx_start) >= PACKET_TIMEOUT_TICKS) {
            // Si4464-B1B erratum 2.4 requires aborting via SLEEP.
            setState(dev, SI446X_STATE_SLEEP);
            return false;
        }
    }

    bool sync = status[4] & (1u << SI446X_SYNC_DETECT_PEND);
    bool received = status[2] & (1u << SI446X_PACKET_RX_PEND);
    bool invalid = status[2] & (1u << SI446X_CRC_ERROR_PEND);
    if (sync) {
        dev->rx_started = true;
        dev->rx_start = now;
    }
    if (dev->rx_started && !received && !invalid &&
        (TickType_t)(now - dev->rx_start) >= PACKET_TIMEOUT_TICKS) {
        // A zero-length frame can leave B1B stuck in RX (erratum 2.10).
        if (!setState(dev, SI446X_STATE_SLEEP)) return false;
        invalid = true;
    }

    if (sync || received || invalid) {
        const uint8_t cmd = SI446X_CMD_READ_FRR_A;
        uint8_t raw_rssi;
        if (!exchange(dev, &cmd, 1, &raw_rssi, 1)) return false;
        int16_t rssi = rssi_dBm(raw_rssi);
        if (sync && (dev->callbacks & SI446X_CBS_RXBEGIN) && cfg->cb_rxbegin) {
            cfg->cb_rxbegin(dev, rssi, cfg->user_data);
        }
        if (received || invalid) {
            dev->rx_started = false;
            uint8_t length = 0;
            if (!invalid && !receivePacket(dev, &length)) return false;
            if (length) {
                dev->payload_remaining = length;
                if (cfg->cb_rxcomplete) cfg->cb_rxcomplete(dev, length, rssi, cfg->user_data);
            } else {
                dev->payload_remaining = 0;
                if (cfg->cb_rxinvalid) cfg->cb_rxinvalid(dev, rssi, cfg->user_data);
            }
        }
    }
    if ((status[6] & (1u << SI446X_LOW_BATT_PEND)) && cfg->cb_lowbatt) {
        cfg->cb_lowbatt(dev, cfg->user_data);
    }
    if ((status[6] & (1u << SI446X_WUT_PEND)) && cfg->cb_wut) {
        cfg->cb_wut(dev, cfg->user_data);
    }
    return true;
}

uint8_t Si446x_SERVICE(si446x_handle_t dev)
{
    if (!lock(dev)) return 0;
    bool ok = serviceRadio(dev);
    if (!ok) {
        dev->tx_pending = false;
        dev->rx_started = false;
        dev->payload_remaining = 0;
    }
    unlock(dev);
    return ok;
}

void Si446x_setTxPower(si446x_handle_t dev, uint8_t pwr)
{
    if (pwr > SI446X_MAX_TX_POWER || !lock(dev)) return;
    setProperty(dev, SI446X_PA_PWR_LVL, pwr);
    unlock(dev);
}

void Si446x_setLowBatt(si446x_handle_t dev, uint16_t voltage)
{
    if (voltage < 1500 || !lock(dev)) return;
    setProperty(dev, SI446X_GLOBAL_LOW_BATT_THRESH, (voltage / 50) - 30);
    unlock(dev);
}

void Si446x_setupWUT(si446x_handle_t dev, uint8_t r, uint16_t m,
                     uint8_t ldc, uint8_t config)
{
    if (!(config & (SI446X_WUT_RUN | SI446X_WUT_BATT | SI446X_WUT_RX)) || !lock(dev)) return;

    bool doRun = config & SI446X_WUT_RUN;
    bool doBatt = config & SI446X_WUT_BATT;
    bool doRx = config & SI446X_WUT_RX;
    uint8_t chip = CHIP_ERRORS | (doBatt << SI446X_INT_CTL_CHIP_LOW_BATT_EN) |
                   (doRun << SI446X_INT_CTL_CHIP_WUT_EN);
    uint8_t clk;
    if (!setProperty(dev, SI446X_GLOBAL_WUT_CONFIG, 0) ||
        !setProperty(dev, SI446X_INT_CTL_CHIP_ENABLE, chip) ||
        !getProperties(dev, SI446X_GLOBAL_CLK_CFG, &clk, 1)) goto done;

    if (clk != SI446X_DIVIDED_CLK_32K_SEL_RC) {
        if (!setProperty(dev, SI446X_GLOBAL_CLK_CFG, SI446X_DIVIDED_CLK_32K_SEL_RC)) goto done;
        esp_rom_delay_us(300);
    }

    const uint8_t properties[] = {
        (doRx ? SI446X_GLOBAL_WUT_CONFIG_WUT_LDC_EN_RX : 0) |
            (doBatt << SI446X_GLOBAL_WUT_CONFIG_WUT_LBD_EN) |
            (1u << SI446X_GLOBAL_WUT_CONFIG_WUT_EN),
        m >> 8, (uint8_t)m, r | SI446X_LDC_MAX_PERIODS_TWO | (1u << SI446X_WUT_SLEEP), ldc
    };
    setProperties(dev, SI446X_GLOBAL_WUT_CONFIG, properties, sizeof(properties));
done:
    unlock(dev);
}

void Si446x_disableWUT(si446x_handle_t dev)
{
    if (!lock(dev)) return;
    if (setProperty(dev, SI446X_GLOBAL_WUT_CONFIG, 0) &&
        setProperty(dev, SI446X_INT_CTL_CHIP_ENABLE, CHIP_ERRORS)) {
        setProperty(dev, SI446X_GLOBAL_CLK_CFG, 0);
    }
    unlock(dev);
}

static bool getADC(si446x_dev_t *dev, uint8_t adc_en, uint8_t range, uint8_t part, uint16_t *value)
{
    if (!lock(dev)) return false;
    const uint8_t cmd[] = { SI446X_CMD_GET_ADC_READING, adc_en, (SI446X_ADC_SPEED << 4) | range };
    uint8_t reply[6];
    bool ok = doAPI(dev, cmd, sizeof(cmd), reply, sizeof(reply));
    if (ok) *value = (reply[part] << 8) | reply[part + 1];
    unlock(dev);
    return ok;
}

uint16_t Si446x_adc_gpio(si446x_handle_t dev, uint8_t pin)
{
    uint16_t value;
    return pin <= SI446X_GPIO3 &&
           getADC(dev, SI446X_ADC_CONV_GPIO | pin, SI446X_ADC_RANGE_3P6, 0, &value)
           ? value : 0;
}

uint16_t Si446x_adc_battery(si446x_handle_t dev)
{
    uint16_t value;
    return getADC(dev, SI446X_ADC_CONV_BATT, 0, 2, &value) ? ((uint32_t)value * 75) / 32 : 0;
}

float Si446x_adc_temperature(si446x_handle_t dev)
{
    uint16_t value;
    return getADC(dev, SI446X_ADC_CONV_TEMP, 0, 4, &value)
           ? (899.0f / 4096.0f) * value - 293.0f : NAN;
}

void Si446x_writeGPIO(si446x_handle_t dev, si446x_gpio_t pin, uint8_t value)
{
    if ((unsigned)pin > SI446X_SDO || !lock(dev)) return;
    uint8_t data[8] = { SI446X_CMD_GPIO_PIN_CFG };
    data[pin + 1] = value;
    doAPI(dev, data, sizeof(data), NULL, 0);
    unlock(dev);
}

uint8_t Si446x_readGPIO(si446x_handle_t dev)
{
    if (!lock(dev)) return 0;
    const uint8_t cmd = SI446X_CMD_GPIO_PIN_CFG;
    uint8_t data[4];
    bool ok = doAPI(dev, &cmd, 1, data, sizeof(data));
    unlock(dev);
    if (!ok) return 0;
    return data[0] >> 7
         | (data[1] & 0x80) >> 6
         | (data[2] & 0x80) >> 5
         | (data[3] & 0x80) >> 4;
}

uint8_t Si446x_dump(si446x_handle_t dev, void *buff, uint8_t group)
{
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

    if (!lock(dev)) return 0;
    for (uint8_t i = 0; i < length; i += 16) {
        uint8_t count = length - i;
        if (count > 16) count = 16;
        if (!getProperties(dev, (group << 8) | i, ((uint8_t *)buff) + i, count)) {
            length = 0;
            break;
        }
    }
    unlock(dev);
    return length;
}

