#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    USB_CMD_HELP,
    USB_CMD_STATUS,
    USB_CMD_STOP,
    USB_CMD_SCAN,
    USB_CMD_RX,
    USB_CMD_TX,
    USB_CMD_PROFILE,
    USB_CMD_LOG,
    USB_CMD_FREQ,
} usb_command_type_t;

typedef struct {
    usb_command_type_t type;
    uint8_t radio;       // 2 selects both receivers for RX only.
    uint8_t channel;
    uint8_t first, last;
    uint8_t fixed_len;   // 0 selects variable-length packets.
    uint8_t len, data[63];
    uint16_t dwell_ms, sync_word;
    uint32_t base_hz, step_hz; // Channel 0 and channel spacing. Zero spacing fixes the frequency.
    bool hold, enabled;
} usb_command_t;

typedef struct {
    char line[160];      // Longest canonical TX command is 134 bytes.
    size_t used;
    bool discard;
} usb_console_t;

extern const char usb_console_help[];

// Zero the parser on entry to PC mode and on disconnect. Feed one byte at a time.
// Returns 1 with a complete command, -1 for a rejected line, or 0 otherwise.
// Only a return value of 1 updates *out.
int usb_console_feed(usb_console_t *parser, uint8_t byte, usb_command_t *out);
