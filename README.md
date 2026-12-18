# RFStation

A dual-radio RF handheld station built on the ESP32-P4, featuring a 2" touchscreen display, two Si446x sub-GHz radios, SD card storage, and USB CDC connectivity.

![RFStation](1bfb7b3cab33bae696f84b8203d036ce_720.png)

---

## Features

- **ESP32-P4** — revision 1.x build with HEX-mode PSRAM at 80 MHz
- **Dual Si4464 radios** — [independent frequency and channel spacing](Software/RFStation-P4/README.md#tune-each-radio), with R0 defaulting to 433 MHz OOK and R1 to 915 MHz 2FSK
- **2.00" TFT display** — 240×320, Intel i80 (8-bit parallel), ST7789 / ILI9341 / NT35510 controller
- **CST816 capacitive touch** — I²C touch controller
- **microSD** — FAT mount at boot and optional CSV scan logging
- **USB CDC** — raw data bridge or interactive instrument commands
- **3D-printed enclosure** — SolidWorks shell design included
- **LVGL GUI** — Home, Scanner, Send & Recv, and USB control

---

## Repository Structure

```
RFStation/
├── Hardware/               # Altium Designer PCB project & libraries
│   ├── RFStation-Core/     # Main PCB (ESP32-P4, RF, display, SD card, power)
│   ├── Library/            # Shared schematic & footprint libraries
│   └── Solid/              # SolidWorks 3D enclosure files
└── Software/
    ├── RFStation-Companion/ # Avalonia desktop app, serial library & MCP server
    └── RFStation-P4/       # ESP-IDF firmware
        ├── main/           # Application entry point & LVGL UI
        ├── components/
        │   ├── si446x/     # Si446x radio driver (ESP-IDF port)
        │   └── cst816/     # CST816 touch driver
        └── sdkconfig.*     # Per-target default configurations
```

---

## Hardware

### Schematics (Altium Designer)

| Sheet | Description |
|-------|-------------|
| `ESP32P4-CORE.SchDoc` | ESP32-P4 core, PSRAM, flash |
| `POWER-REG.SchDoc` | Power regulation |
| `RF.SchDoc` | Dual Si446x RF front-end & SMA connectors |
| `TFT-DISPLAY.SchDoc` | 2" TFT display & CST816 touch |
| `SDCARD.SchDoc` | TF/microSD card slot |

### Pin Assignments (ESP32-P4)

#### LCD (Intel i80, 8-bit)

| Signal | GPIO |
|--------|------|
| DATA[0..7] | 23, 22, 21, 20, 19, 5, 4, 3 |
| PCLK (WR) | 32 |
| CS | 46 |
| DC | 33 |
| RST | 48 |
| Backlight | 24 |
| RD | 31 |

#### CST816 Touch (I²C)

| Signal | GPIO |
|--------|------|
| SDA | 51 |
| SCL | 50 |
| RST | 49 |
| INT | 52 |

#### Si446x Radio 0 (SPI2)

| Signal | GPIO |
|--------|------|
| MOSI | 10 |
| MISO | 8 |
| SCLK | 9 |
| CS | 7 |
| nIRQ | 11 |

#### Si446x Radio 1 (SPI3)

| Signal | GPIO |
|--------|------|
| MOSI | 17 |
| MISO | 15 |
| SCLK | 16 |
| CS | 14 |
| nIRQ | 18 |

#### microSD (SDMMC slot 0)

| Signal | GPIO |
|--------|------|
| D0–D3 | 39, 40, 41, 42 |
| CLK | 43 |
| CMD | 44 |
| Card detect | 45 |

---

## Software

### Desktop and AI clients

Use the [desktop companion](Software/RFStation-Companion/README.md) on Windows, macOS or Linux to plot signal strength, export packets and adjust radio profiles. For AI clients, the [local MCP server](Software/RFStation-Companion/RFStation.Mcp/README.md) provides USB tools over standard input and output. AI transmission is disabled by default.

Select **USB control** on the station before connecting. Only one client can use the port at a time.

Choose **Home → Tuning** on the handheld, **Tune** in the companion or `set_frequency` in MCP. Either radio accepts 119–159, 177–319, 353–479 and 705–960 MHz. Use zero channel spacing for a fixed frequency. Check the board’s matching network and antenna for your band before transmitting.

### Firmware requirements

- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32p4/) v5.5.4
- Target: `esp32p4`

### Build & Flash

```bash
cd Software/RFStation-P4
idf.py set-target esp32p4
idf.py build
idf.py flash monitor
```

The build system uses the [IDF Component Manager](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/tools/idf-component-manager.html) — external dependencies (LVGL, etc.) are fetched automatically.

See the [firmware guide](Software/RFStation-P4/README.md) for board revisions, packet settings, the serial protocol and the Python capture tool. Run the host tests from the firmware directory with `python tests/run.py`.

### UI Modes

| Mode | Description |
|------|-------------|
| **Home** | Radio availability and mode selection. USB input is discarded. |
| **Tuning** | Set the base frequency and channel spacing for each radio independently. |
| **Scanner** | Adjustable channel range and dwell, peak hold and optional CSV logging |
| **Send & Recv** | Raw USB bridge. Receive on one or both radios and select the transmitter. |
| **USB control** | Text commands for scans, tagged packets, test frames and per-radio packet settings |

### Key Components

| Component | Location | Notes |
|-----------|----------|-------|
| Si446x driver | `components/si446x/` | Polling, per-radio profiles and packet validation |
| CST816 driver | `components/cst816/` | I²C capacitive touch |
| LVGL UI | `main/lvgl_demo_ui.c` | FreeRTOS task with mutex-protected rendering |
| Radio logic | `main/radio_app.c` | Radio selection, scanning, packet service and USB routing |
| Data logging | `main/sd_storage.c`, `main/scan_log.c` | FAT mount and queued CSV writes |
| PC interface | `main/usb_console.c`, `tools/rfstation.py` | Text protocol and command-line capture |

---

## License

See individual source files for license headers. Si446x driver is a port of [Zak Kemble's Si446x library](https://github.com/zkemble/Si446x).


## My Other Project

### ApexNub

I am also working on **ApexNub**, my current Kickstarter project.

ApexNub is a **multi-function pocket-size controller** designed for makers, developers, and hardware projects.

Check it out here:  
https://apexnub.com
