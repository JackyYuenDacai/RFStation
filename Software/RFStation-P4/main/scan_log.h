#pragma once

#include <stdbool.h>
#include <stdint.h>

// Call once after the boot-time mount. Logging is off until explicitly enabled.
bool scan_log_init(bool mounted);
bool scan_log_available(void);
bool scan_log_enabled(void);
bool scan_log_set_enabled(bool enable);

// Nonblocking. Samples accepted before a stop are still written by the worker.
void scan_log_sample(uint32_t sweep, uint8_t radio, uint8_t channel, int16_t rssi,
                     uint32_t frequency_hz);
// Samples dropped or not confirmed written since boot.
uint32_t scan_log_dropped(void);
