#include "scan_log.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define LOG_PATH "/sdcard/SCAN.CSV"
#define LOG_HEADER "ms_since_boot,sweep,radio,channel,frequency_hz,rssi_dbm\n"

typedef struct {
    uint64_t ms;
    uint32_t sweep;
    uint32_t frequency_hz;
    uint8_t radio;
    uint8_t channel;
    int16_t rssi;
} sample_t;

enum { LOG_UNAVAILABLE, LOG_OFF, LOG_ON };
static atomic_uint s_state = LOG_UNAVAILABLE;
static atomic_uint s_dropped;
static QueueHandle_t s_queue;

bool scan_log_available(void)
{
    return atomic_load(&s_state) != LOG_UNAVAILABLE;
}

bool scan_log_enabled(void)
{
    return atomic_load(&s_state) == LOG_ON;
}

bool scan_log_set_enabled(bool enable)
{
    // A failed writer can retire the logger concurrently with a UI/USB command.
    unsigned expected = enable ? LOG_OFF : LOG_ON;
    unsigned next = enable ? LOG_ON : LOG_OFF;
    return atomic_compare_exchange_strong(&s_state, &expected, next) || expected == next;
}

uint32_t scan_log_dropped(void)
{
    return atomic_load(&s_dropped);
}

void scan_log_sample(uint32_t sweep, uint8_t radio, uint8_t channel, int16_t rssi,
                     uint32_t frequency_hz)
{
    if (!scan_log_enabled()) {
        return;
    }
    sample_t sample = {
        .ms = (uint64_t)esp_timer_get_time() / 1000,
        .sweep = sweep, .radio = radio, .channel = channel, .rssi = rssi,
        .frequency_hz = frequency_hz,
    };
    if (radio > 1 || channel > 63 || rssi == INT16_MIN ||
        xQueueSend(s_queue, &sample, 0) != pdTRUE) {
        atomic_fetch_add(&s_dropped, 1);
    }
}

static bool prepare_csv(FILE *file)
{
    if (fseek(file, 0, SEEK_END) != 0) {
        return false;
    }
    long size = ftell(file);
    if (size == 0) {
        return fputs(LOG_HEADER, file) >= 0;
    }
    // Avoid appending to an unrelated file that happens to have the same name.
    char header[sizeof(LOG_HEADER)];
    return size > 0 && fseek(file, 0, SEEK_SET) == 0 &&
           fgets(header, sizeof(header), file) && strcmp(header, LOG_HEADER) == 0 &&
           fseek(file, 0, SEEK_END) == 0;
}

static bool write_batch(const sample_t *samples, size_t count)
{
    FILE *file = fopen(LOG_PATH, "a+");
    if (!file) {
        return false;
    }
    bool ok = prepare_csv(file);
    for (size_t i = 0; ok && i < count; ++i) {
        const sample_t *s = &samples[i];
        ok = fprintf(file, "%" PRIu64 ",%" PRIu32 ",%u,%u,%" PRIu32 ",%d\n",
                     s->ms, s->sweep, (unsigned)s->radio, (unsigned)s->channel,
                     s->frequency_hz, (int)s->rssi) >= 0;
    }
    return fclose(file) == 0 && ok;
}

static void log_task(void *arg)
{
    (void)arg;
    sample_t batch[16];
    for (;;) {
        if (xQueueReceive(s_queue, batch, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        // Close after each batch, including a partial batch when scanning stops.
        size_t n = 1;
        while (n < sizeof(batch) / sizeof(batch[0]) &&
               xQueueReceive(s_queue, &batch[n], scan_log_enabled() ? pdMS_TO_TICKS(150) : 0) == pdTRUE) {
            ++n;
        }
        if (!scan_log_available()) {
            atomic_fetch_add(&s_dropped, n);
        } else if (!write_batch(batch, n)) {
            atomic_store(&s_state, LOG_UNAVAILABLE);
            atomic_fetch_add(&s_dropped, n);
            ESP_LOGE("scan_log", "Cannot append to " LOG_PATH ". Logging stopped");
        }
    }
}

bool scan_log_init(bool mounted)
{
    if (!mounted || s_queue) {
        return scan_log_available();
    }
    // Buffer up to one complete sweep without delaying radio sampling.
    s_queue = xQueueCreate(64, sizeof(sample_t));
    if (!s_queue) {
        return false;
    }
    if (xTaskCreate(log_task, "scan_log", 4096, NULL, 1, NULL) != pdPASS) {
        vQueueDelete(s_queue);
        s_queue = NULL;
        return false;
    }
    atomic_store(&s_state, LOG_OFF);
    return true;
}
