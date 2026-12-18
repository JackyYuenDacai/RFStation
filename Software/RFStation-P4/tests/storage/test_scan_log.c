#include <assert.h>
#include <setjmp.h>
#include <string.h>
#include "mock_log.h"
#include "scan_log.h"
#undef fopen

static jmp_buf idle;
static void (*worker)(void *);
static bool fail_queue, fail_task;
static unsigned char records[64][32];
static unsigned size, queued, opens;

int64_t esp_timer_get_time(void)
{
    return INT64_C(5000000000123);
}

QueueHandle_t xQueueCreate(unsigned count, unsigned item_size)
{
    assert(count == 64 && item_size <= sizeof(records[0]));
    size = item_size;
    return fail_queue ? NULL : records;
}

void vQueueDelete(QueueHandle_t queue)
{
    assert(queue == records && fail_task);
    size = 0;
}

int xQueueSend(QueueHandle_t queue, const void *item, uint32_t wait)
{
    assert(queue == records && wait == 0);
    if (queued == 64) {
        return 0;
    }
    memcpy(records[queued++], item, size);
    return pdTRUE;
}

int xQueueReceive(QueueHandle_t queue, void *item, uint32_t wait)
{
    assert(queue == records);
    if (!queued) {
        if (wait == portMAX_DELAY) {
            longjmp(idle, 1);
        }
        return 0;
    }
    memcpy(item, records[0], size);
    memmove(records, records + 1, --queued * sizeof(records[0]));
    return pdTRUE;
}

int xTaskCreate(void (*task)(void *), const char *name, unsigned stack_size,
                void *arg, unsigned priority, void *handle)
{
    (void)name;
    (void)stack_size;
    (void)arg;
    (void)priority;
    (void)handle;
    worker = task;
    return fail_task ? 0 : pdPASS;
}

static void run_worker_until_idle(void)
{
    if (!setjmp(idle)) {
        worker(NULL);
    }
}

FILE *open_log(const char *name, const char *mode)
{
    assert(strcmp(name, "/sdcard/SCAN.CSV") == 0 && strcmp(mode, "a+") == 0);
    ++opens;
    return fopen("SCAN.CSV", "a+b");
}

int main(void)
{
    assert(!scan_log_init(false) && !scan_log_set_enabled(true));
    fail_queue = true;
    assert(!scan_log_init(true));
    fail_queue = false;
    fail_task = true;
    assert(!scan_log_init(true) && !size);
    fail_task = false;
    assert(scan_log_init(true) && scan_log_available() && !scan_log_enabled());
    scan_log_sample(0, 0, 0, -90, 433000000);
    assert(!queued && !opens);

    assert(scan_log_set_enabled(true) && scan_log_set_enabled(true));
    scan_log_sample(2, 0, 0, -91, 433000000);
    scan_log_sample(3, 1, 63, -82, 930750000);
    // Later retuning of the same channel must not relabel queued measurements.
    scan_log_sample(4, 0, 0, -93, 868123456);
    scan_log_sample(4, 1, 63, -76, 433920000);
    assert(queued == 4 && !opens);
    assert(scan_log_set_enabled(false));
    scan_log_sample(4, 1, 0, -44, 915000000);
    run_worker_until_idle();
    assert(!queued && opens == 1 && !scan_log_dropped());

    assert(scan_log_set_enabled(true));
    for (unsigned i = 0; i < 64; ++i) {
        scan_log_sample(5, 0, i, -64, 433000000 + i * 250000);
    }
    scan_log_sample(6, 0, 0, -60, 433000000);
    assert(queued == 64 && scan_log_dropped() == 1);
    run_worker_until_idle();
    FILE *file = fopen("SCAN.CSV", "rb");
    char line[128];
    assert(file && fgets(line, sizeof(line), file));
    assert(!strcmp(line, "ms_since_boot,sweep,radio,channel,frequency_hz,rssi_dbm\n"));
    assert(fgets(line, sizeof(line), file) && !strcmp(line, "5000000000,2,0,0,433000000,-91\n"));
    assert(fgets(line, sizeof(line), file) && !strcmp(line, "5000000000,3,1,63,930750000,-82\n"));
    assert(fgets(line, sizeof(line), file) && !strcmp(line, "5000000000,4,0,0,868123456,-93\n"));
    assert(fgets(line, sizeof(line), file) && !strcmp(line, "5000000000,4,1,63,433920000,-76\n"));
    for (unsigned i = 0; i < 64; ++i) {
        char expected[128];
        snprintf(expected, sizeof(expected), "5000000000,5,0,%u,%u,-64\n", i, 433000000 + i * 250000);
        assert(fgets(line, sizeof(line), file) && !strcmp(line, expected));
    }
    assert(!fgets(line, sizeof(line), file));
    fclose(file);

    // A different CSV already on the card must remain intact.
    file = fopen("SCAN.CSV", "wb");
    assert(file && fputs("unrelated\n", file) >= 0);
    fclose(file);
    scan_log_sample(6, 1, 0, -50, 915000000);
    run_worker_until_idle();
    assert(!scan_log_available() && !scan_log_enabled() && !scan_log_set_enabled(true));
    assert(scan_log_dropped() == 2);
    file = fopen("SCAN.CSV", "rb");
    assert(file && fgets(line, sizeof(line), file) && !strcmp(line, "unrelated\n"));
    assert(!fgets(line, sizeof(line), file));
    fclose(file);
    puts("Scan log: setup failures, opt-in, CSV append, overflow and file protection passed");
    return 0;
}
