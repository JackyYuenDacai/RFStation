# RFStation P4 firmware

Choose **Scanner** for a standalone sweep, **Send & Recv** for a binary USB bridge, or **USB control** for the [desktop companion](../RFStation-Companion/), [Python client](tools/rfstation.py) or a serial terminal.

**Select USB control before opening a PC session and stay there until it ends.** The desktop app, MCP server and Python tool use the reserved CDC rate of **230400 baud**. At this rate the firmware blocks both directions of the raw bridge. At other rates, typing `STATUS` in Send & Recv can transmit it as radio payload.

## Board and radio settings

The [board defaults](sdkconfig.defaults.esp32p4) target ESP32-P4 revision 1.x with 8 MB flash, 80 MHz HEX PSRAM, a 240 × 320 i80 display and CST816 touch. Verify the silicon revision before flashing. ESP-IDF builds for P4 revision 3.x use a different revision selection.

| Radio | SPI | Default channel 0 | Modulation | Default channel 63 |
|---|---|---:|---|---:|
| [R0](components/si446x/include/radio_config.h) | SPI2 | 433 MHz | OOK | 448.75 MHz |
| [R1](components/si446x/include/radio_config1.h) | SPI3 | 915 MHz | 2FSK | 930.75 MHz |

Both Si4464 profiles use 10,000 symbols/s. Each defaults to a 250 kHz step. Use a peer with matching carrier, modulation, sync word, framing and CRC for packet tests.

**Before bring-up**, verify that X3 and X4 are 30 MHz. The [RF schematic](../../Hardware/RFStation-Core/RF.SchDoc) shows 30 MHz values but 40 MHz purchasing metadata. The firmware has no GPIO control of either SDN input. Check that both chips have SDN held low in operation as described in the [Si4464 datasheet, §3.3.2](https://www.silabs.com/documents/public/data-sheets/Si4464-63-61-60.pdf#page=21). See the [board pin map](../../README.md#pin-assignments-esp32-p4) for wiring.

## Tune each radio

On **Home → Tuning**, select R0 or R1. Enter **Base MHz** and **Step kHz** using the keypad and tap **Apply**. Repeat for the other radio. For example, set R0 to `433.920` with a step of `0` and R1 to `868.300` with a step of `12.5`. On channel 2, R0 stays at 433.920 MHz while R1 uses 868.325 MHz. Set both steps to zero for two fixed frequencies. You can also give them the same frequency. R0 retains OOK and R1 retains 2FSK, so equal frequencies alone do not make their packet formats compatible.

Handheld settings last until reboot. **Reset** loads the selected radio’s defaults for review. Tap **Apply** to use them. Applying a change returns the raw bridge to channel 0 and resets the scanner range. USB control starts with independent defaults and leaves the handheld settings intact.

The [Si4464 datasheet, table 14](https://www.silabs.com/documents/public/data-sheets/Si4464-63-61-60.pdf#page=32) specifies **119–159, 177–319, 353–479 and 705–960 MHz**. Endpoints are included. These are chip tuning ranges. The RF matching networks and antennas on a physical unit can limit sensitivity and usable transmit bands. Verify the board, antennas and permitted frequencies before transmitting.

The requested frequency in Hz is `base_hz + channel × step_hz`. The firmware checks every requested channel, including intermediate scan points. The handheld scanner limits channels to the consecutive valid range from channel 0. USB accepts channel indices 0–63 with a step from 0 through 841000000 Hz. A zero step maps every index to the base, useful for dual reception.

Displayed and logged values are nominal requests in whole Hz. The PLL rounds to its nearest setting, with a step of about 4.8–28.6 Hz depending on the band at 30 MHz reference. Crystal tolerance introduces additional error. Register readback verifies programming. Measuring RF output requires test equipment.

## Build and flash

Use an ESP-IDF **v5.5.4** shell with the ESP RISC-V toolchain. From this directory, the following PowerShell commands create a separate build and configuration. Choose a fresh directory for `$out` to pick up the tracked defaults while keeping an existing `sdkconfig` and build intact.

```powershell
$env:IDF_TARGET = "esp32p4"
$out = Join-Path $PWD "build/p4"
idf.py -B "$out" -D "SDKCONFIG=$out/sdkconfig" build
```

The component manager resolves the versions in [dependencies.lock](dependencies.lock), including LVGL 9.2.2 and esp_tinyusb 2.1.1. The output image is `$out/RFStation-P4.bin`. To flash and monitor, substitute the board’s programming port for `COM7`.

```powershell
idf.py -B "$out" -D "SDKCONFIG=$out/sdkconfig" -p COM7 flash monitor
```

The running application exposes **RFStation P4 CDC** on full-speed USB. This port can differ from the programming and UART log port. If reusing a previous configuration, check `CONFIG_TINYUSB_CDC_ENABLED=y`, USB Serial/JTAG disabled, and the board revision in [sdkconfig.defaults.esp32p4](sdkconfig.defaults.esp32p4).

## Touchscreen operation

- **Home** shows the radios that passed initialization. It discards USB input. Unavailable radios are disabled. USB control remains available for diagnostics.
- **Scanner** sweeps one radio. Scroll below the chart to set the first and last channels. Set both to the same value to monitor one channel. Tap the dwell button to cycle through 20, 80 and 200 ms per channel. The live reading is the maximum RSSI sampled during that dwell. **Hold** keeps the highest reading for each channel across sweeps. Changing radio, range, dwell or hold clears the chart and starts a new sweep.
- **Send & Recv** selects one radio for both directions or **RX both** with a separate TX selector. The RSSI display follows the TX radio. Both receivers use the same channel number on their respective bands. USB bytes are split into packets of up to 63 payload bytes. Incoming payloads share one untagged stream, so USB reads and writes do not preserve packet boundaries.
- **USB control** accepts the text protocol below. Use this mode when you need packet boundaries, source radio or RSSI per packet.

**Back** returns to Home, clears queued data and stops new transmissions. A frame already submitted to a radio can still finish. Changing the bridge radio or channel also clears pending USB data.

## Save a scan

Insert a FAT-formatted microSD card before boot. The firmware attempts a single mount at `/sdcard` without formatting the card. Enable **Log** on the Scanner screen or send `LOG 1` in USB control. The logger appends valid dwell readings to `SCAN.CSV` in the card root. Each row contains the current dwell result even when peak hold is enabled.

```csv
ms_since_boot,sweep,radio,channel,frequency_hz,rssi_dbm
```

Logging starts disabled. Turning it off stops new samples while a background task finishes queued writes. Allow time for the queue to drain before powering down. The missed count covers dropped or unconfirmed records since boot. A write failure or an existing file with a different header disables logging until reboot. The radio and USB functions remain usable without a card.

## Capture from a PC

For Windows, macOS and Linux, see the [Avalonia companion](../RFStation-Companion/). For scripted capture, use Python 3.9+ and pyserial. Replace `COM6` with the application's USB CDC port and close other clients first.

When leaving USB control with a serial session open, the device sends `RFSTATION EXIT`. If Send & Recv shows **Reopen port**, close the PC session and reopen the port at **115200 baud** for raw data. The bridge discards queued data before resuming. Reopening at 230400 keeps the bridge blocked even after reconnecting the cable.

```powershell
python -m pip install pyserial
python tools/rfstation.py --port COM6 status
python tools/rfstation.py --port COM6 scan --radio 1 --freq 1 433920000 12500 --last 15 > tuned.csv
python tools/rfstation.py --port COM6 rx --radio both --freq 0 433920000 0 --freq 1 868300000 0 --count 5
python tools/rfstation.py --port COM6 scan --radio 0 --first 0 --last 63 --dwell 80 --hold --sweeps 3 > sweep.csv
python tools/rfstation.py --port COM6 rx --radio both --channel 0 --count 5 --timeout 30
```

The client waits up to three seconds for the greeting before writing. If it times out, check the selected screen, port and cable. The PC scan CSV includes both live and held RSSI. Missing measurements produce blank cells. The receive timeout is the maximum wait in seconds **between** packets. Omit `--count` and `--timeout` to listen until Ctrl+C.

## USB control protocol

Open the CDC port at 230400 baud with DTR asserted. Terminals at 115200 also work in USB control. Wait for `RFSTATION READY` before sending anything. The greeting repeats every 500 ms until the first command. Send uppercase ASCII commands one line at a time with CR, LF or CRLF. A line can contain up to 159 characters before its terminator. Replies use CRLF. Asynchronous scan and packet lines can appear between replies.

| Command | Behavior and response |
|---|---|
| `HELP` | Returns a multiline command summary. |
| `STATUS` | Returns one line with radio availability, mode, byte counters, SD state, packet profiles and frequency settings. |
| `FREQ <radio> <base_hz> <step_hz>` | While idle, programs one radio and checks the register values. Returns `OK`. Use `FREQ 0 433920000 0` for a fixed 433.92 MHz carrier. |
| `SCAN <radio> <first> <last> <dwell_ms> <hold>` | Returns `OK` after tuning, then continuous `SCAN` records. Use one radio, an inclusive ascending range, dwell of 5–1000 ms in steps of 5 and hold `0` or `1`. |
| `RX <radio> <channel>` | Returns `OK` after tuning, then one `RX` record per valid packet. Radio `2` selects both receivers for this command only. |
| `TX <radio> <channel> <hex>` | Sends 1–63 bytes encoded as contiguous hex pairs. `OK TX` acknowledges submission. Wait for `SENT` or `ERR TX` before sending another packet. |
| `PROFILE <radio> <length> <sync>` | While idle, sets the packet format and a four-digit hex sync word. Returns `OK`. |
| `LOG <0 or 1>` | Disables or enables SD scan logging. Returns `OK` or `ERR SD`. |
| `STOP` | Returns `OK`, stops the current scan or receive session and disables logging. Keeps the session's packet profiles and tuning. |

Radio arguments are `0` or `1` unless specified otherwise. Send `STOP` before changing profiles, transmitting during a scan, or transmitting outside an active receive selection. While receiving, TX is allowed on an armed radio at its current channel. `SENT` confirms local transmission only. Verify reception separately at the peer.

The default profile is `0 B42B`. Length `0` selects a one-byte payload length prefix followed by 1–63 payload bytes. Length `1` through `63` selects an exact payload size with no prefix. Both formats use hardware CRC. Supply only payload bytes to `TX`. The sync word follows register order, so `B42B` writes `B4` then `2B`. Leaving USB control, dropping DTR or unplugging USB ends the PC session and restores default profiles.

### Reading the responses

Example lines for each response type follow.

```text
R0=1 R1=1 MODE=IDLE TX=0 RX=0 DROP=0 SD=1 LOG=0 MISSED=0 P0=0/B42B P1=0/B42B F0=433000000/250000 F1=915000000/250000
SCAN 2 0 7 -88 -73
RX 1 7 -82 48656C6C6F
SCAN 0 1 1 -81 -81 433932500
RX 0 0 -73 4869 433920000
```

- `R0` and `R1` indicate successful initialization. `TX` and `RX` count completed transmit and received payload bytes. `DROP` counts discarded bytes. `SD` indicates logger availability, `LOG` indicates recording, and `MISSED` counts missed SD records. `P0` and `P1` show length and sync word.
- `SCAN` gives the zero-based sweep, radio, channel, dwell RSSI and displayed RSSI in dBm. The final reading is the held peak when enabled. `-32768` means unavailable.
- `RX` gives radio, channel, packet RSSI in dBm and the payload in hexadecimal.
- `F0` and `F1` give the two USB base frequencies and steps as `Hz/Hz`. For a radio with custom settings, `SCAN` and `RX` append the nominal frequency in Hz. Default plans retain the original record format. Leaving USB control, dropping DTR or unplugging restores the USB defaults.

An unsupported band or computed channel returns `ERR FREQUENCY`. A failed register write or readback returns `ERR RADIO` on `FREQ` and leaves the previous plan selected. Confirm with `STATUS` before starting the next operation.

`ERR COMMAND` indicates malformed input. `ERR RADIO` indicates an unavailable radio or a tuning failure. `ERR BUSY` means a TX is pending. For `ERR STOP FIRST`, send `STOP` before changing operation. For `ERR LENGTH`, check the fixed packet length. For `ERR PROFILE`, reapply the full profile before retrying.

## Verification

Run `python tests/run.py` from this directory with Python and a native GCC on PATH. The six host suites exercise the radio driver, USB parser, application routing, SD and CSV handling, touchscreen callbacks and Python client. They use simulated peripherals. The UI suite also checks the real LVGL headers when managed components are present.

A successful build and host run leave physical checks for the board. Verify both radios on Home, touch navigation, USB enumeration and reconnect, a logged sweep on a real card, and packet exchange against a matching peer on each band. Check short and 63-byte payloads in both directions and confirm that returning Home prevents new USB-triggered transmissions.
