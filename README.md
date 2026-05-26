# RFStation

A dual-radio RF handheld station built on the ESP32-P4, featuring a 2" touchscreen display, two Si446x sub-GHz radios, SD card storage, and USB CDC connectivity.

![RFStation](1bfb7b3cab33bae696f84b8203d036ce_720.png)

---

## Features

- **ESP32-P4** — main processor with HEX-mode PSRAM at 200 MHz
- **Dual Si446x radios** — two independent sub-GHz transceivers on SPI2 and SPI3
- **2.00" TFT display** — 240×320, Intel i80 (8-bit parallel), ST7789 / ILI9341 / NT35510 controller
- **CST816 capacitive touch** — I²C touch controller
- **SD card** — SPIFFS/FAT storage
- **USB CDC** — TinyUSB ACM device for host data passthrough
- **3D-printed enclosure** — SolidWorks shell design included
- **LVGL GUI** — three operational screens: Home, RSSI Scanner, and Send/Receive

---

## Repository Structure

```
RFStation/
├── Hardware/               # Altium Designer PCB project & libraries
│   ├── RFStation-Core/     # Main PCB (ESP32-P4, RF, display, SD card, power)
│   ├── Library/            # Shared schematic & footprint libraries
│   └── Solid/              # SolidWorks 3D enclosure files
└── Software/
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
| MOSI | 15 |
| MISO | 17 |
| SCLK | 16 |
| CS | 14 |
| nIRQ | 18 |

---

## Software

### Requirements

- [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/) v5.x
- Target: `esp32p4`

### Build & Flash

```bash
cd Software/RFStation-P4
idf.py set-target esp32p4
idf.py build
idf.py flash monitor
```

The build system uses the [IDF Component Manager](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-guides/tools/idf-component-manager.html) — external dependencies (LVGL, etc.) are fetched automatically.

### UI Modes

| Mode | Description |
|------|-------------|
| **Home** | Status overview |
| **Scanner** | Real-time RSSI chart across channels; select which radio to scan with |
| **Send/Recv** | Transmit/receive on a selected channel with RSSI bar; USB CDC data passthrough |

### Key Components

| Component | Location | Notes |
|-----------|----------|-------|
| Si446x driver | `components/si446x/` | Polling mode; IRQ-driven mode not yet fully validated |
| CST816 driver | `components/cst816/` | I²C capacitive touch |
| LVGL UI | `main/lvgl_demo_ui.c` | FreeRTOS task with mutex-protected rendering |
| Radio logic | `main/i80_controller_example_main.c` | Dual-radio init, scan/send/recv tasks |

---

## License

See individual source files for license headers. Si446x driver is a port of [Zak Kemble's Si446x library](https://github.com/zkemble/Si446x).


## My Other Project

### ApexNub

I am also working on **ApexNub**, my current Kickstarter project.

ApexNub is a **multi-function pocket-size controller** designed for makers, developers, and hardware projects.

Check it out here:  
https://apexnub.com
