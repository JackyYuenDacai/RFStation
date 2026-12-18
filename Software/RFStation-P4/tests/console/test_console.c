#include "usb_console.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static usb_console_t parser;
static usb_command_t cmd;

// None of these line fragments should execute until an explicit terminator.
static void feed(const char *fragment)
{
    while (*fragment) {
        assert(usb_console_feed(&parser, (uint8_t)*fragment++, &cmd) == 0);
    }
}

static void accept(const char *line, usb_command_type_t type)
{
    feed(line);
    assert(usb_console_feed(&parser, '\r', &cmd) == 1);
    assert(cmd.type == type);
    assert(usb_console_feed(&parser, '\n', &cmd) == 0);
}

static void reject(const char *line)
{
    unsigned char before[sizeof(cmd)];
    memcpy(before, &cmd, sizeof(cmd));
    feed(line);
    assert(usb_console_feed(&parser, '\n', &cmd) == -1);
    assert(memcmp(before, &cmd, sizeof(cmd)) == 0);
}

static void test_valid_commands(void)
{
    feed("  \t\r\n\r\n");
    accept("HELP", USB_CMD_HELP);
    accept("  STATUS\t", USB_CMD_STATUS);
    accept("STOP", USB_CMD_STOP);
    accept("LOG 1", USB_CMD_LOG);
    assert(cmd.enabled);
    accept("LOG 0", USB_CMD_LOG);
    assert(!cmd.enabled);
    accept("FREQ 0 119000000 841000000", USB_CMD_FREQ);
    assert(cmd.radio == 0 && cmd.base_hz == 119000000 && cmd.step_hz == 841000000);
    accept("FREQ 1 960000000 0", USB_CMD_FREQ);
    assert(cmd.radio == 1 && cmd.base_hz == 960000000 && cmd.step_hz == 0);
    feed("FREQ 1 4339");
    accept("20000 12500", USB_CMD_FREQ);
    assert(cmd.radio == 1 && cmd.base_hz == 433920000 && cmd.step_hz == 12500);
    accept("SCAN 1 0 63 1000 1", USB_CMD_SCAN);
    assert(cmd.radio == 1 && cmd.first == 0 && cmd.last == 63 && cmd.dwell_ms == 1000 && cmd.hold);
    accept("SCAN 0 5 5 5 0", USB_CMD_SCAN);
    assert(cmd.radio == 0 && cmd.first == 5 && cmd.last == 5 && cmd.dwell_ms == 5 && !cmd.hold);
    accept("RX 2 63", USB_CMD_RX);
    assert(cmd.radio == 2 && cmd.channel == 63);
    accept("PROFILE 0 0 B42b", USB_CMD_PROFILE);
    assert(cmd.radio == 0 && cmd.fixed_len == 0 && cmd.sync_word == 0xb42b);
    accept("PROFILE 1 63 000F", USB_CMD_PROFILE);
    assert(cmd.radio == 1 && cmd.fixed_len == 63 && cmd.sync_word == 15);

    feed("T");
    feed("X\t1  63 00a");
    feed("BfF");
    assert(usb_console_feed(&parser, '\n', &cmd) == 1);
    assert(cmd.type == USB_CMD_TX && cmd.radio == 1 && cmd.channel == 63);
    assert(cmd.len == 3 && cmd.data[0] == 0 && cmd.data[1] == 0xab && cmd.data[2] == 0xff);
    accept("TX 0 0 00", USB_CMD_TX);
    assert(cmd.len == 1 && cmd.data[0] == 0);

    feed("TX 1 63 ");
    for (unsigned i = 0; i < sizeof(cmd.data); ++i) feed("f0");
    accept("", USB_CMD_TX);
    assert(cmd.len == 63);
    for (unsigned i = 0; i < sizeof(cmd.data); ++i) assert(cmd.data[i] == 0xf0);
}

static void test_invalid_commands(void)
{
    const char *bad[] = {
        "HELP extra", "STATUS?", "stop", "TXTX 0 1 AB", "LOG", "LOG 2", "LOG -1",
        "SCAN 2 0 63 5 0", "SCAN 1 5 4 5 0", "SCAN 0 0 64 5 0", "SCAN 0 0 63 0 0",
        "SCAN 0 0 63 1005 0", "SCAN 0 0 63 6 0", "SCAN 0 0 63 10 2", "SCAN 0 0 63 10 0 0",
        "RX 3 0", "RX 1 +1", "RX 0 -1", "RX 0 64", "RX 0 0x3F", "RX 1 9junk",
        "TX 0 0", "TX 2 0 01", "TX 1 64 FF", "TX 1 2 0", "TX 1 0 0x01", "TX 1 0 GG",
        "TX 1 0 00;", "TX 1 0 01 02", "TX 1 4294967296 55", "TX 1 0 00 STOP",
        "PROFILE 2 0 B42B", "PROFILE 1 64 B42B", "PROFILE 0 -1 1234", "PROFILE 0 1 123",
        "PROFILE 0 1 01234", "PROFILE 0 1 12G4", "PROFILE 1 1 1234 extra",
        "FREQ 2 433920000 0", "FREQ 0 433920000", "FREQ 0 433920000 0 extra",
        "FREQ 1 118999999 0", "FREQ 1 960000001 0", "FREQ 1 119000000 841000001",
        "FREQ 0 433.92 0", "FREQ 0 433920000 -1", "FREQ 0 433920000 5k",
        "FREQ 0 4728887296 0", "FREQ 0 433920000 4294967296",
        "FREQ 1 999999999999999999999999999999999999999 0",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) reject(bad[i]);
    feed("TX 0 0 ");
    for (unsigned i = 0; i < 64; ++i) feed("AA");
    reject("");
}

static void test_line_recovery(void)
{
    for (unsigned i = 0; i <= 255; ++i) {
        if ((i >= ' ' && i <= '~') || i == '\r' || i == '\n' || i == '\t') continue;
        feed("TX 0 0 AA");
        assert(usb_console_feed(&parser, (uint8_t)i, &cmd) == 0);
        reject("TX 1 1 FF");
        accept("STATUS", USB_CMD_STATUS);
    }
    for (size_t i = 0; i < sizeof(parser.line) - 1 - 4; ++i) feed(" ");
    accept("HELP", USB_CMD_HELP);
    for (size_t i = 0; i < sizeof(parser.line) - 4; ++i) feed(" ");
    reject("HELP");
    for (unsigned i = 0; i < 10000; ++i) feed("A");
    reject("TX 0 0 ff");
    accept("STATUS", USB_CMD_STATUS);

    feed("TX 1 1 ");
    parser = (usb_console_t){0}; // Mode exit or cable disconnect.
    reject("AB");
    accept("HELP", USB_CMD_HELP);
}

int main(void)
{
    test_valid_commands();
    test_invalid_commands();
    test_line_recovery();
    assert(strstr(usb_console_help, "FREQ <radio> <base_hz>"));
    assert(strstr(usb_console_help, "\r\nRadio 0="));
    assert(strlen(usb_console_help) <= 384); // Minimum space reserved for a console reply.
    assert(strcmp(usb_console_help + strlen(usb_console_help) - 2, "\r\n") == 0);
    puts("USB console: all 9 commands, bounds, fragmentation and line recovery passed");
    return 0;
}
