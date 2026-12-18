#include "usb_console.h"

#include <string.h>

const char usb_console_help[] =
    "HELP | STATUS | STOP | LOG <0|1>\r\n"
    "SCAN <radio> <first> <last> <dwell_ms> <hold 0|1>\r\n"
    "RX <0|1|2=both> <channel>\r\n"
    "TX <radio> <channel> <hex payload 1-63 bytes>\r\n"
    "PROFILE <radio> <0=variable|1-63=fixed> <sync e.g. B42B>\r\n"
    "FREQ <radio> <base_hz> <step_hz, 0=fixed>\r\n"
    "Radio 0=433 MHz, 1=915 MHz by default. Channels 0-63. Dwell 5-1000 ms in steps of 5.\r\n";

// Reject oversized Hz values before multiplying, even for long digit strings.
static int decimal(const char *s, int max)
{
    int value = 0;
    if (!*s) return -1;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return -1;
        int digit = *s - '0';
        if (value > max / 10 || (value == max / 10 && digit > max % 10)) return -1;
        value = value * 10 + digit;
    }
    return value;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool decode_hex(const char *s, uint8_t *bytes, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        int hi = hex_digit(s[2 * i]);
        int lo = hex_digit(s[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        bytes[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static int parse_line(char *line, usb_command_t *out)
{
    char *args[6];
    size_t n = 0;
    while (*line) {
        line += strspn(line, " \t");
        if (!*line) break;
        if (n == sizeof(args) / sizeof(args[0])) return -1;
        args[n++] = line;
        line += strcspn(line, " \t");
        if (*line) *line++ = '\0';
    }
    if (!n) return 0;

    usb_command_t cmd = {0};
    if (n == 1 && strcmp(args[0], "HELP") == 0) {
        cmd.type = USB_CMD_HELP;
    } else if (n == 1 && strcmp(args[0], "STATUS") == 0) {
        cmd.type = USB_CMD_STATUS;
    } else if (n == 1 && strcmp(args[0], "STOP") == 0) {
        cmd.type = USB_CMD_STOP;
    } else if (n == 2 && strcmp(args[0], "LOG") == 0) {
        int enabled = decimal(args[1], 1);
        if (enabled < 0) return -1;
        cmd.type = USB_CMD_LOG;
        cmd.enabled = enabled != 0;
    } else if (n == 4 && strcmp(args[0], "FREQ") == 0) {
        int radio = decimal(args[1], 1);
        int base = decimal(args[2], 960000000);
        int step = decimal(args[3], 841000000);
        // The radio application checks the supported bands and individual channels.
        if (radio < 0 || base < 119000000 || step < 0) return -1;
        cmd.type = USB_CMD_FREQ;
        cmd.radio = (uint8_t)radio;
        cmd.base_hz = (uint32_t)base;
        cmd.step_hz = (uint32_t)step;
    } else if (n == 6 && strcmp(args[0], "SCAN") == 0) {
        int radio = decimal(args[1], 1);
        int first = decimal(args[2], 63);
        int last = decimal(args[3], 63);
        int dwell = decimal(args[4], 1000);
        int hold = decimal(args[5], 1);
        if (radio < 0 || first < 0 || last < first || dwell < 5 || dwell % 5 || hold < 0) return -1;
        cmd.type = USB_CMD_SCAN;
        cmd.radio = (uint8_t)radio;
        cmd.first = (uint8_t)first;
        cmd.last = (uint8_t)last;
        cmd.dwell_ms = (uint16_t)dwell;
        cmd.hold = hold != 0;
    } else if (n == 3 && strcmp(args[0], "RX") == 0) {
        int radio = decimal(args[1], 2);
        int channel = decimal(args[2], 63);
        if (radio < 0 || channel < 0) return -1;
        cmd.type = USB_CMD_RX;
        cmd.radio = (uint8_t)radio;
        cmd.channel = (uint8_t)channel;
    } else if (n == 4 && strcmp(args[0], "TX") == 0) {
        int radio = decimal(args[1], 1);
        int channel = decimal(args[2], 63);
        size_t digits = strlen(args[3]);
        if (radio < 0 || channel < 0 || !digits || digits % 2 || digits > 2 * sizeof(cmd.data)) return -1;
        cmd.type = USB_CMD_TX;
        cmd.radio = (uint8_t)radio;
        cmd.channel = (uint8_t)channel;
        cmd.len = (uint8_t)(digits / 2);
        if (!decode_hex(args[3], cmd.data, cmd.len)) return -1;
    } else if (n == 4 && strcmp(args[0], "PROFILE") == 0) {
        int radio = decimal(args[1], 1);
        int length = decimal(args[2], 63);
        uint8_t sync[2];
        if (radio < 0 || length < 0 || strlen(args[3]) != 4 || !decode_hex(args[3], sync, 2)) return -1;
        cmd.type = USB_CMD_PROFILE;
        cmd.radio = (uint8_t)radio;
        cmd.fixed_len = (uint8_t)length;
        cmd.sync_word = (uint16_t)((sync[0] << 8) | sync[1]);
    } else {
        return -1;
    }
    *out = cmd;
    return 1;
}

int usb_console_feed(usb_console_t *parser, uint8_t byte, usb_command_t *out)
{
    if (!parser || !out) return -1;
    if (byte == '\r' || byte == '\n') {
        parser->line[parser->used] = '\0';
        int result = parser->discard ? -1 : parse_line(parser->line, out);
        parser->used = 0;
        parser->discard = false;
        return result;
    }
    if (parser->discard) return 0;
    if (parser->used == sizeof(parser->line) - 1 ||
        (byte != '\t' && (byte < ' ' || byte > '~'))) {
        // Never interpret the suffix of a truncated or binary line as a command.
        parser->discard = true;
        return 0;
    }
    parser->line[parser->used++] = (char)byte;
    return 0;
}
