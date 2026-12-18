// Public API tests. The driver is linked separately, with GPIO and SPI mocked at the bus boundary.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "si446x.h"
#include "si446x_defs.h"
#include "radio_config1.h"

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    exit(EXIT_FAILURE); \
} } while (0)

static const uint8_t profile1[] = RADIO_CONFIGURATION_DATA_ARRAY_1;
enum { SENT = 0x20, RECEIVED = 0x10, BAD_CRC = 0x08, FIFO_CAPACITY = 64 };

static struct mock_radio {
    bool bus, device, acquired, selected, mutex;
    unsigned lock_depth, elapsed_ms, skip_fail_matches;
    bool no_cts, fail_mutex;
    uint16_t part;
    uint8_t fail_command, state, channel, pending, modem_pending, chip_pending;
    uint8_t command[1 + FIFO_CAPACITY], response[16], prop[65536];
    unsigned command_len, tx_starts, rx_starts;
    uint8_t tx[FIFO_CAPACITY], rx[FIFO_CAPACITY];
    unsigned tx_count, rx_count, rx_pos;
    unsigned sent, started, received, invalid, timeouts;
    uint8_t payload[FIFO_CAPACITY], payload_len;
} chip;

static void check_released(void)
{
    CHECK(!chip.selected && !chip.acquired && !chip.device && !chip.bus);
    CHECK(!chip.mutex && !chip.lock_depth);
}

void vTaskDelay(TickType_t ticks) { chip.elapsed_ms += ticks; }
TickType_t xTaskGetTickCount(void) { return chip.elapsed_ms; }
void esp_rom_delay_us(uint32_t us) { chip.elapsed_ms += us / 1000; }

SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void)
{
    CHECK(!chip.mutex);
    if (chip.fail_mutex) return NULL;
    chip.mutex = true;
    return &chip.lock_depth;
}

int xSemaphoreTakeRecursive(SemaphoreHandle_t mutex, TickType_t timeout)
{
    CHECK(chip.mutex && mutex == &chip.lock_depth && timeout);
    ++*mutex;
    return pdTRUE;
}

int xSemaphoreGiveRecursive(SemaphoreHandle_t mutex)
{
    CHECK(chip.mutex && mutex == &chip.lock_depth && *mutex);
    --*mutex;
    return pdTRUE;
}

void vSemaphoreDelete(SemaphoreHandle_t mutex)
{
    CHECK(chip.mutex && mutex == &chip.lock_depth && !*mutex);
    chip.mutex = false;
}

esp_err_t spi_bus_initialize(int host, const spi_bus_config_t *config, int dma)
{
    CHECK(host && config && dma == SPI_DMA_DISABLED);
    if (chip.bus) return ESP_ERR_INVALID_STATE;
    chip.bus = true;
    return ESP_OK;
}

esp_err_t spi_bus_add_device(int host, const spi_device_interface_config_t *config,
                             spi_device_handle_t *out)
{
    CHECK(host && chip.bus && !chip.device && config->spics_io_num == -1);
    chip.device = true;
    *out = &chip;
    return ESP_OK;
}

esp_err_t spi_bus_remove_device(spi_device_handle_t device)
{
    CHECK(device == &chip && chip.device && !chip.acquired);
    chip.device = false;
    return ESP_OK;
}

esp_err_t spi_bus_free(int host)
{
    CHECK(host && chip.bus && !chip.device);
    chip.bus = false;
    return ESP_OK;
}

esp_err_t spi_device_acquire_bus(spi_device_handle_t device, TickType_t timeout)
{
    CHECK(device == &chip && chip.device && !chip.acquired && timeout);
    chip.acquired = true;
    return ESP_OK;
}

void spi_device_release_bus(spi_device_handle_t device)
{
    CHECK(device == &chip && chip.acquired && !chip.selected);
    chip.acquired = false;
}

// Process complete SPI frames at CS rising edge. Interpret lengths at START_TX.
static void execute_command(void)
{
    const uint8_t *cmd = chip.command;
    unsigned n = chip.command_len;
    if (!n || cmd[0] == SI446X_CMD_READ_CMD_BUFF) return;
    memset(chip.response, 0, sizeof(chip.response));
    switch (cmd[0]) {
    case SI446X_CMD_PART_INFO:
        chip.response[1] = chip.part >> 8;
        chip.response[2] = chip.part;
        break;
    case SI446X_CMD_SET_PROPERTY:
        CHECK(n >= 4 && n == 4u + cmd[2] && cmd[2] <= 12);
        CHECK(cmd[3] + cmd[2] <= 256);
        memcpy(&chip.prop[cmd[1] * 256 + cmd[3]], cmd + 4, cmd[2]);
        break;
    case SI446X_CMD_GET_PROPERTY:
        CHECK(n == 4 && cmd[2] <= sizeof(chip.response) && cmd[3] + cmd[2] <= 256);
        memcpy(chip.response, &chip.prop[cmd[1] * 256 + cmd[3]], cmd[2]);
        break;
    case SI446X_CMD_GET_MODEM_STATUS:
        chip.response[2] = 108; // -80 dBm, distinct from the latched RSSI.
        break;
    case SI446X_CMD_GET_INT_STATUS:
        chip.response[0] = (chip.pending ? 1 : 0) | (chip.modem_pending ? 2 : 0)
                         | (chip.chip_pending ? 4 : 0);
        chip.response[2] = chip.pending;
        chip.response[4] = chip.modem_pending;
        chip.response[6] = chip.chip_pending;
        chip.pending &= n > 1 ? cmd[1] : 0;
        chip.modem_pending &= n > 2 ? cmd[2] : 0;
        chip.chip_pending &= n > 3 ? cmd[3] : 0;
        break;
    case SI446X_CMD_CHANGE_STATE:
        chip.state = cmd[1];
        break;
    case SI446X_CMD_FIFO_INFO:
        if (n > 1 && (cmd[1] & 1)) chip.tx_count = 0;
        if (n > 1 && (cmd[1] & 2)) chip.rx_count = chip.rx_pos = 0;
        chip.response[0] = chip.rx_count - chip.rx_pos;
        chip.response[1] = FIFO_CAPACITY - chip.tx_count;
        break;
    case SI446X_CMD_WRITE_TX_FIFO:
        CHECK(chip.tx_count + n - 1 <= FIFO_CAPACITY);
        memcpy(chip.tx + chip.tx_count, cmd + 1, n - 1);
        chip.tx_count += n - 1;
        break;
    case SI446X_CMD_START_TX:
        CHECK(n >= 5 && (cmd[2] >> 4) == SI446X_STATE_RX);
        CHECK(cmd[3] == 0 && cmd[4] == 0);
        CHECK(chip.prop[0x120d] == 0 && chip.prop[0x1211] == 0);
        CHECK(chip.prop[0x120e] + chip.prop[0x1212] == chip.tx_count);
        if (chip.prop[0x1208]) {
            CHECK(chip.prop[0x120e] == 1 && chip.prop[0x1212] == chip.tx[0]);
        } else {
            CHECK(chip.prop[0x1212] == 0);
        }
        chip.state = SI446X_STATE_TX;
        chip.channel = cmd[1];
        ++chip.tx_starts;
        break;
    case SI446X_CMD_START_RX:
        CHECK(n == 8 && cmd[3] == 0 && cmd[4] == 0);
        CHECK(chip.prop[0x1226] == (chip.prop[0x1208] ? SI446X_MAX_PACKET_LEN : 0));
        chip.state = SI446X_STATE_RX;
        chip.channel = cmd[1];
        ++chip.rx_starts;
        break;
    }
}

esp_err_t gpio_config(const gpio_config_t *config) { return config ? ESP_OK : ESP_FAIL; }
int gpio_get_level(int pin) { return pin >= 0; }

esp_err_t gpio_set_level(int pin, uint32_t level)
{
    CHECK(pin == 7 || pin == 14);
    if (!level) {
        CHECK(!chip.selected);
        chip.selected = true;
        chip.command_len = 0;
    } else if (chip.selected) {
        chip.selected = false;
        execute_command();
    }
    return ESP_OK;
}

esp_err_t spi_device_polling_transmit(spi_device_handle_t device, spi_transaction_t *t)
{
    CHECK(device == &chip && chip.selected && chip.acquired && t->length == 8);
    unsigned i = chip.command_len;
    CHECK(i < sizeof(chip.command));
    if (!i && chip.fail_command && t->tx_data[0] == chip.fail_command) {
        if (!chip.skip_fail_matches) return ESP_FAIL;
        --chip.skip_fail_matches;
    }
    chip.command[chip.command_len++] = t->tx_data[0];
    t->rx_data[0] = 0;
    if (!i) return ESP_OK;
    switch (chip.command[0]) {
    case SI446X_CMD_READ_CMD_BUFF:
        CHECK(i < 2 + sizeof(chip.response));
        t->rx_data[0] = i == 1 ? (chip.no_cts ? 0 : 0xff) : chip.response[i - 2];
        break;
    case SI446X_CMD_READ_FRR_A:
        if (chip.prop[0x200] == 10) t->rx_data[0] = 128; // -70 dBm.
        break;
    case SI446X_CMD_READ_FRR_B:
        if (chip.prop[0x201] == 9) t->rx_data[0] = chip.state;
        break;
    case SI446X_CMD_READ_RX_FIFO:
        CHECK(chip.rx_pos < chip.rx_count);
        t->rx_data[0] = chip.rx[chip.rx_pos++];
        break;
    }
    return ESP_OK;
}

static void on_sent(si446x_handle_t dev, void *user)
{
    CHECK(dev && user == &chip);
    ++chip.sent;
}

static void on_begin(si446x_handle_t dev, int16_t rssi, void *user)
{
    CHECK(dev && user == &chip && rssi == -70);
    ++chip.started;
}

static void on_receive(si446x_handle_t dev, uint8_t len, int16_t rssi, void *user)
{
    CHECK(dev && user == &chip && rssi == -70);
    CHECK(len && len <= SI446X_MAX_PACKET_LEN);
    CHECK(Si446x_read(dev, chip.payload, len));
    CHECK(!Si446x_read(dev, chip.payload, 1)); // No reading past the declared payload.
    chip.payload_len = len;
    ++chip.received;
    CHECK(Si446x_RX(dev, chip.channel));
}

static void on_invalid(si446x_handle_t dev, int16_t rssi, void *user)
{
    (void)rssi;
    CHECK(dev && user == &chip);
    ++chip.invalid;
    CHECK(Si446x_RX(dev, chip.channel));
}

static void on_timeout(si446x_handle_t dev, void *user)
{
    CHECK(dev && user == &chip);
    ++chip.timeouts;
}

static si446x_config_t setup(bool second)
{
    check_released();
    memset(&chip, 0, sizeof(chip));
    chip.part = 0x4464;
    chip.state = SI446X_STATE_READY;
    return (si446x_config_t) {
        .spi_host = second ? 2 : 1,
        .pin_cs = second ? 14 : 7, .pin_sdn = -1, .pin_irq = second ? 18 : 11,
        .pin_mosi = second ? 17 : 10, .pin_miso = second ? 15 : 8,
        .pin_sclk = second ? 16 : 9, .spi_clock_speed_hz = 4000000,
        .rf_config = second ? profile1 : NULL,
        .rf_config_size = second ? sizeof(profile1) : 0,
        .cb_sent = on_sent, .cb_rxbegin = on_begin,
        .cb_rxcomplete = on_receive, .cb_rxinvalid = on_invalid,
        .cb_cmdtimeout = on_timeout, .user_data = &chip,
    };
}

static void test_init_failures(void)
{
    CHECK(!Si446x_init(NULL));
    si446x_config_t cfg = setup(false);
    chip.fail_mutex = true;
    CHECK(!Si446x_init(&cfg));

    cfg = setup(false);
    chip.no_cts = true;
    CHECK(!Si446x_init(&cfg));
    CHECK(chip.timeouts == 1 && chip.elapsed_ms < 1000);

    cfg = setup(false);
    chip.part = 0xffff;
    CHECK(!Si446x_init(&cfg));

    cfg = setup(true);
    chip.fail_command = SI446X_CMD_SET_PROPERTY;
    CHECK(!Si446x_init(&cfg));

    cfg = setup(true);
    cfg.rf_config_size--; // omit the zero terminator
    CHECK(!Si446x_init(&cfg));
    static const uint8_t truncated[] = {7, 0x02, 0x01};
    cfg.rf_config = truncated;
    cfg.rf_config_size = sizeof(truncated);
    CHECK(!Si446x_init(&cfg));

    cfg = setup(false);
    chip.bus = true; // The bus owner must retain it through init and teardown.
    si446x_handle_t dev = Si446x_init(&cfg);
    if (dev) Si446x_deinit(dev);
    CHECK(chip.bus);
    spi_bus_free(cfg.spi_host);
    check_released();
}

static void test_runtime_failures(void)
{
    si446x_config_t cfg = setup(false);
    uint8_t data[FIFO_CAPACITY] = {0};
    CHECK(!Si446x_TX(NULL, data, 1, 0, SI446X_STATE_RX));
    CHECK(!Si446x_RX(NULL, 0) && !Si446x_SERVICE(NULL));
    CHECK(Si446x_getRSSI(NULL) == SI446X_RSSI_INVALID);
    si446x_handle_t dev = Si446x_init(&cfg);
    CHECK(dev);
    CHECK(!Si446x_TX(dev, NULL, 1, 0, SI446X_STATE_RX));
    CHECK(!Si446x_TX(dev, data, 0, 0, SI446X_STATE_RX));
    CHECK(!Si446x_TX(dev, data, sizeof(data), 0, SI446X_STATE_RX));
    chip.state = SI446X_STATE_TX_TUNE;
    CHECK(!Si446x_TX(dev, data, 1, 0, SI446X_STATE_RX));
    chip.state = SI446X_STATE_READY;
    chip.no_cts = true;
    CHECK(!Si446x_TX(dev, data, 1, 0, SI446X_STATE_RX));
    CHECK(!Si446x_SERVICE(dev));
    CHECK(Si446x_getRSSI(dev) == SI446X_RSSI_INVALID);
    CHECK(!chip.sent && !chip.received && !chip.invalid && !chip.tx_starts);
    chip.no_cts = false;
    chip.fail_command = SI446X_CMD_START_TX;
    CHECK(!Si446x_TX(dev, data, 1, 0, SI446X_STATE_RX));
    CHECK(!chip.tx_starts);
    chip.fail_command = 0;
    chip.pending = SENT;
    CHECK(Si446x_SERVICE(dev) && !chip.sent);
    CHECK(Si446x_TX(dev, data, 1, 0, SI446X_STATE_RX));
    vTaskDelay(pdMS_TO_TICKS(300)); // no PACKET_SENT event
    CHECK(!Si446x_SERVICE(dev));
    CHECK(!chip.sent);
    chip.chip_pending = 0x08; // CMD_ERROR
    CHECK(!Si446x_SERVICE(dev));
    Si446x_deinit(dev);
    check_released();
}

static void test_profile(bool second)
{
    si446x_config_t cfg = setup(second);
    si446x_handle_t dev = Si446x_init(&cfg);
    si446x_info_t info;
    CHECK(dev && Si446x_getInfo(dev, &info) && info.part == 0x4464);
    CHECK(chip.prop[0x2000] == (second ? 2 : 1)); // 2FSK / OOK
    CHECK(chip.prop[0x4000] == (second ? 0x3c : 0x38));
    CHECK(chip.prop[0x200] == 10 && chip.prop[0x201] == 9 && chip.prop[0x204c]);
    CHECK((chip.prop[0x101] & (SENT | RECEIVED | BAD_CRC)) == (SENT | RECEIVED | BAD_CRC));
    CHECK(chip.prop[0x1206] & 0x80); // Separate TX and RX field lengths.
    CHECK(chip.prop[0x1208] == 0x0a && chip.prop[0x1209] == 1);
    CHECK(chip.prop[0x1221] == 0 && chip.prop[0x1222] == 1);
    CHECK(chip.prop[0x1225] == 0 && chip.prop[0x1226] == FIFO_CAPACITY - 1);
    CHECK((chip.prop[0x1214] & 0x22) == 0x22 && (chip.prop[0x1228] & 0x0a) == 0x0a);
    CHECK(Si446x_RX(dev, 63) && chip.channel == 63);
    CHECK(Si446x_getState(dev) == SI446X_STATE_RX && Si446x_getRSSI(dev) == -80);

    uint8_t data[FIFO_CAPACITY - 1];
    for (unsigned i = 0; i < sizeof(data); i++) data[i] = i * 37;
    for (unsigned len = 1; len <= sizeof(data); len++) {
        CHECK(Si446x_TX(dev, data, len, len, SI446X_STATE_RX));
        CHECK(chip.tx_starts == len && chip.channel == len);
        CHECK(chip.tx_count == len + 1 && chip.tx[0] == len);
        CHECK(!memcmp(chip.tx + 1, data, len));
        // Hardware has returned to RX but PACKET_SENT has not been serviced.
        chip.state = SI446X_STATE_RX;
        chip.pending = SENT;
        CHECK(!Si446x_TX(dev, data, 1, 0, SI446X_STATE_RX));
        CHECK(!Si446x_RX(dev, 0) && !Si446x_sleep(dev));
        CHECK(Si446x_SERVICE(dev) && chip.sent == len);

        memcpy(chip.rx, chip.tx, chip.tx_count);
        chip.rx_count = chip.tx_count;
        chip.pending = RECEIVED;
        CHECK(Si446x_SERVICE(dev));
        CHECK(chip.received == len && chip.payload_len == len && !chip.invalid);
        CHECK(!memcmp(chip.payload, data, len));
        CHECK(chip.rx_starts == len + 1 && chip.channel == len);
    }

    // Reject CRC errors, zero lengths, frames larger than the FIFO, and short reads.
    chip.pending = BAD_CRC | RECEIVED;
    CHECK(Si446x_SERVICE(dev));
    CHECK(chip.invalid == 1);
    const uint8_t bad_lengths[] = {0, FIFO_CAPACITY, 5};
    for (unsigned i = 0; i < sizeof(bad_lengths); ++i) {
        chip.rx[0] = bad_lengths[i];
        chip.rx_count = 2;
        chip.pending = RECEIVED;
        CHECK(Si446x_SERVICE(dev));
        CHECK(chip.invalid == 2 + i && chip.received == sizeof(data));
    }
    // A sync event without a packet must time out and permit RX re-arming.
    chip.modem_pending = 1;
    CHECK(Si446x_SERVICE(dev) && chip.started == 1);
    vTaskDelay(pdMS_TO_TICKS(300));
    CHECK(Si446x_SERVICE(dev) && chip.invalid == 5);
    CHECK(chip.state == SI446X_STATE_RX);
    Si446x_deinit(dev);
    check_released();
}

static void test_tuning(bool second)
{
    si446x_config_t cfg = setup(second);
    si446x_handle_t dev = Si446x_init(&cfg);
    const uint8_t payload = 0xa5;
    CHECK(dev && !Si446x_setFrequency(NULL, 433920000));
    // Include divider overlap, fractional rollover to an integer and all band edges.
    const struct { uint32_t hz; uint8_t div, band; } vectors[] = {
        {433000000, 8, 2}, {915000000, 4, 0}, {119000000, 24, 5}, {159000000, 24, 5},
        {177000000, 16, 4}, {239000000, 16, 4}, {239000001, 12, 3}, {315000000, 12, 3},
        {319000000, 12, 3}, {353000000, 8, 2}, {433920000, 8, 2}, {479000000, 8, 2},
        {705000000, 4, 0}, {868300001, 4, 0}, {914999999, 4, 0}, {960000000, 4, 0}
    };
    for (unsigned i = 0; i < sizeof(vectors) / sizeof(vectors[0]); ++i) {
        uint32_t hz = vectors[i].hz;
        int div = vectors[i].div;
        CHECK(Si446x_setFrequency(dev, hz));
        CHECK(chip.prop[0x2051] == (0x08 | vectors[i].band));
        CHECK(!chip.prop[0x4004] && !chip.prop[0x4005]);
        CHECK(chip.prop[0x4006] == 0x20 && chip.prop[0x4007] == 256 - div / 4);
        int frac = (chip.prop[0x4001] << 16) | (chip.prop[0x4002] << 8) | chip.prop[0x4003];
        CHECK(frac >= 524288 && frac < 1048576);
        // Decode actual register bytes independently. Maximum error is half a PLL step.
        double unit = 60000000.0 / (div * 524288);
        double actual = (chip.prop[0x4000] * 524288 + frac) * unit;
        CHECK(actual >= hz - unit / 2 && actual <= hz + unit / 2);
        int offset = (chip.prop[0x201b] << 16) | (chip.prop[0x201c] << 8) | chip.prop[0x201d];
        CHECK((offset - 262144) * unit == -468750.0);
        int dev_word = (chip.prop[0x200a] << 16) | (chip.prop[0x200b] << 8) | chip.prop[0x200c];
        double expected = second ? 20000 : 0;
        CHECK(dev_word * unit >= expected - unit / 2 && dev_word * unit <= expected + unit / 2);
        CHECK(chip.prop[0x2000] == (second ? 2 : 1));
        CHECK((chip.prop[0x202e] & 0x80) == (second ? 0x80 : 0));
        CHECK(!(chip.prop[0x2032] & 0x40));  // PLL feedback remains disabled.
        if (div == (second ? 4 : 8)) {  // Original WDS filter coefficients
            CHECK(chip.prop[0x202f] == (second ? 0x0f : 0x57));
            CHECK(chip.prop[0x2030] == (second ? 0x16 : 0x0d));
            CHECK(chip.prop[0x2031] == (second ? 0xfe : 0x11));
        }
        CHECK(Si446x_RX(dev, 0) && chip.channel == 0);
    }
    const uint32_t invalid[] = { 0, 118999999, 159000001, 176999999, 319000001, 352999999,
                                479000001, 500000000, 704999999, 960000001, UINT32_MAX };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
        CHECK(!Si446x_setFrequency(dev, invalid[i]));
    CHECK(!Si446x_RX(dev, 1));
    CHECK(!Si446x_TX(dev, &payload, 1, 1, SI446X_STATE_RX));
    CHECK(Si446x_TX(dev, &payload, 1, 0, SI446X_STATE_RX));
    CHECK(!Si446x_setFrequency(dev, 315000000));
    chip.state = SI446X_STATE_RX;
    chip.pending = SENT;
    CHECK(Si446x_SERVICE(dev));
    // Failure after changing divider, and failure reading back the carrier.
    chip.fail_command = SI446X_CMD_SET_PROPERTY;
    chip.skip_fail_matches = 1;
    CHECK(!Si446x_setFrequency(dev, 315000000));
    chip.fail_command = 0;
    CHECK(!Si446x_RX(dev, 0) && !Si446x_TX(dev, &payload, 1, 0, SI446X_STATE_RX));
    CHECK(Si446x_setFrequency(dev, 960000000) && chip.prop[0x2051] == 0x08);
    chip.fail_command = SI446X_CMD_GET_PROPERTY;
    CHECK(!Si446x_setFrequency(dev, 433920000));
    chip.fail_command = 0;
    CHECK(!Si446x_TX(dev, &payload, 1, 0, SI446X_STATE_RX));
    CHECK(Si446x_setFrequency(dev, 433920000) && Si446x_RX(dev, 0));
    Si446x_deinit(dev);
    check_released();
}

static void test_packet_switching(void)
{
    si446x_config_t cfg = setup(false);
    si446x_handle_t dev = Si446x_init(&cfg);
    uint8_t data[FIFO_CAPACITY] = {0xf1, 0x00, 0x02, 0xff};
    CHECK(dev && !Si446x_setPacketProfile(dev, FIFO_CAPACITY, 0x1234));
    // Simulate losing SPI after writing the sync bytes, before updating the
    // framing. Neither direction should run with a partially applied profile.
    chip.fail_command = SI446X_CMD_SET_PROPERTY;
    chip.skip_fail_matches = 1;
    CHECK(!Si446x_setPacketProfile(dev, 8, 0x5678));
    chip.fail_command = 0;
    CHECK(chip.prop[0x1101] == 0x56 && chip.prop[0x1102] == 0x78);
    CHECK(!Si446x_TX(dev, data, 8, 4, SI446X_STATE_RX));
    CHECK(!Si446x_RX(dev, 4));

    const uint8_t sizes[] = {1, 8, 63};
    for (unsigned i = 0; i < sizeof(sizes); ++i) {
        uint8_t len = sizes[i];
        CHECK(Si446x_setPacketProfile(dev, len, 0x1234));
        CHECK(chip.prop[0x1101] == 0x12 && chip.prop[0x1102] == 0x34);
        CHECK(chip.prop[0x1208] == 0 && chip.prop[0x1209] == 0);
        CHECK(chip.prop[0x120e] == len && chip.prop[0x1212] == 0);
        CHECK(chip.prop[0x1222] == len && chip.prop[0x1226] == 0);
        CHECK((chip.prop[0x1210] & 0x22) == 0x22 && (chip.prop[0x1224] & 0x0a) == 0x0a);
        CHECK(!Si446x_TX(dev, data, len == 1 ? 2 : 1, 4, SI446X_STATE_RX));
        CHECK(Si446x_TX(dev, data, len, 4, SI446X_STATE_RX));
        CHECK(chip.tx_count == len && !memcmp(chip.tx, data, len));
        CHECK(!Si446x_setPacketProfile(dev, 0, SI446X_DEFAULT_SYNC_WORD));
        // A packet may already be waiting by the first poll after TX.
        memcpy(chip.rx, chip.tx, len);
        chip.rx_count = len;
        chip.state = SI446X_STATE_READY;
        chip.pending = SENT | RECEIVED;
        CHECK(Si446x_SERVICE(dev));
        CHECK(chip.received == i + 1 && chip.sent == i + 1 && !chip.invalid);
        CHECK(chip.payload_len == len && !memcmp(chip.payload, data, len));
    }
    chip.pending = RECEIVED;
    chip.rx_count = 62; // The fixed-length profile requires exactly 63 bytes.
    CHECK(Si446x_SERVICE(dev) && chip.invalid == 1 && chip.received == 3);
    CHECK(Si446x_setPacketProfile(dev, 0, SI446X_DEFAULT_SYNC_WORD));
    CHECK(chip.prop[0x1101] == 0xb4 && chip.prop[0x1102] == 0x2b);
    CHECK(chip.prop[0x1208] == 0x0a && chip.prop[0x1209] == 1);
    CHECK(chip.prop[0x1222] == 1 && chip.prop[0x1226] == FIFO_CAPACITY - 1);
    CHECK(Si446x_TX(dev, data, 8, 4, SI446X_STATE_RX));
    CHECK(chip.tx_count == 9 && chip.tx[0] == 8 && !memcmp(chip.tx + 1, data, 8));
    chip.state = SI446X_STATE_RX;
    chip.pending = SENT;
    CHECK(Si446x_SERVICE(dev));
    Si446x_deinit(dev);
    check_released();
}

int main(void)
{
    test_init_failures();
    test_runtime_failures();
    test_profile(false);
    test_profile(true);
    test_tuning(false);
    test_tuning(true);
    test_packet_switching();
    puts("Si446x PASS: initialization and I/O errors, both radios, 1-63 byte TX/RX,"
         " invalid frames, framing, sync, frequency dividers and tuning recovery");
    return 0;
}
