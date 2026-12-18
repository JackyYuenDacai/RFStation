# RFStation MCP server

Connect an AI client to one RFStation over USB on Windows, macOS or Linux. The server uses [MCP over stdio](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports), opens no network listener and shares its serial protocol with the desktop app. **Transmission is disabled by default.**

## Set up

1. Install the [.NET 10 LTS SDK](https://dotnet.microsoft.com/download/dotnet/10.0). In this directory run `dotnet publish -c Release -o ./bin/publish`. Keep the published files together.
2. Close any other app using the serial port. On the station, select **USB control** and leave it on that screen. The [matching firmware](../../RFStation-P4/README.md) reserves 230400 baud for control clients and blocks raw bridging at that rate.
3. Configure a local stdio server in the AI client. Replace the path and port in this example. Use the published DLL directly so build output cannot interfere with MCP messages.

```json
{
  "mcpServers": {
    "rfstation": {
      "command": "dotnet",
      "args": [
        "C:\\RFStation\\RFStation.Mcp.dll",
        "--port",
        "COM6"
      ]
    }
  }
}
```

On macOS the port might be `/dev/cu.usbmodem1101`. On Linux try `/dev/ttyACM0` and check your account has access to the serial device. For example, use `"args": ["/home/alex/rfstation/RFStation.Mcp.dll", "--port", "/dev/ttyACM0"]`.

To identify a port, omit both `--port` and its value, call `list_ports`, then configure the port and restart the server. The AI cannot change the port. Startup, initialization and discovery leave all ports closed. The first hardware tool opens the configured port, waits up to three seconds for `RFSTATION READY` and writes only after receiving it. Call `disconnect` before switching to the desktop app.

Try asking the client to set R0 to 433.92 MHz and R1 to 868.3 MHz, both with zero spacing, verify both frequencies, receive on both for five seconds and disconnect.

## Tools

All listed parameters are required. Channel numbers range from 0 to 63. R0 defaults to 433 MHz OOK and R1 to 915 MHz 2FSK, both with 250 kHz spacing. Each radio has its own frequency settings. Results include JSON text and, for newer MCP clients, matching structured data.

| Tool | Example arguments | Effect |
| --- | --- | --- |
| `list_ports` | `{}` | List local serial ports without probing devices. |
| `status` | `{}` | Read radio availability, mode, transfer counters, SD state, packet profiles and channel plans `f0` and `f1`. Each plan contains `baseHz` and `stepHz`. |
| `set_frequency` | `{"radio":0,"baseHz":433920000,"stepHz":0}` | Set one radio's channel plan for the USB session and verify the settings with `STATUS`. Zero spacing fixes every channel to the same frequency. |
| `scan` | `{"radio":0,"first":0,"last":15,"dwellMs":40}` | Return one complete ascending sweep with frequency in Hz and RSSI in dBm. Missing signal measurements are null. Dwell is 5–1000 ms in steps of 5. |
| `receive` | `{"radio":2,"channel":3,"timeoutMs":2000,"maxFrames":8}` | Collect packets for up to 50–30000 ms or 1–64 frames, whichever limit comes first. Radio 2 listens on both receivers. An empty packet list is valid. |
| `set_profile` | `{"radio":0,"fixedLength":0,"syncHex":"B42B"}` | Set a four-digit hexadecimal sync word and fixed payload length of 1–63 bytes. Zero selects variable length. The profile lasts for the USB session. |
| `set_logging` | `{"enabled":true}` | Append valid measurements to `SCAN.CSV` on the station's SD card during the next scan. |
| `disconnect` | `{}` | Release the port. The next hardware call will start a fresh session. |

Only one tool runs at a time. The server rejects concurrent tool requests and accepts [MCP cancellation notifications](https://modelcontextprotocol.io/specification/2025-11-25/basic/utilities/cancellation) while listening. A scan or receive operation ends with `STOP` when connected, including on timeout or cancellation. The firmware also turns off SD logging on `STOP`. The station scans continuously until it receives `STOP`, so the SD file can include additional samples beyond the returned sweep. For a full sweep at the longest dwell, allow at least 85 seconds for the client timeout.

## Choose frequencies

Use integer Hz. Each channel's nominal frequency is `baseHz + channel × stepHz`. Both radios support the [Si4464 tuning ranges](https://www.silabs.com/documents/public/data-sheets/Si4464-63-61-60.pdf#page=32) of 119–159, 177–319, 353–479 and 705–960 MHz. The spacing can be 0–841000000 Hz. Every channel you use must fall within a supported range. Antenna and matching circuit performance varies across these bands. The readback confirms the device settings. Measuring the carrier requires separate equipment.

For example, call `set_frequency` with `{"radio":0,"baseHz":433920000,"stepHz":0}` and then with `{"radio":1,"baseHz":868300000,"stepHz":12500}`. On channel 2, R0 listens at 433.92 MHz and R1 at 868.325 MHz. Use `receive` with `{"radio":2,"channel":2,"timeoutMs":5000,"maxFrames":8}` to listen on both. Each received packet and scan sample includes its nominal `frequencyHz`. Changing frequency preserves the radio's modulation.

Use the matching firmware for custom plans. Older firmware reports the defaults. Stopping a capture keeps the settings. After disconnecting or leaving USB control, the device resets to the defaults. Reapply any custom settings after reconnecting.

## Optional transmission

For authorized bench use, append `"--allow-tx"` to the configured arguments alongside `--port` and restart. This exposes `transmit` with a single radio (0 or 1), a channel and `hex` containing 1–63 bytes without spaces. The server checks the radio's plan with `STATUS` before transmitting. If an unexpected reconnect has reset a custom plan, the server blocks transmission until you reapply the settings. Each successful call submits one packet, requires a device `SENT` confirmation and reports `frequencyHz`. The server never retries a transmission. A timeout or cancellation cannot retract a packet already submitted.

Enabling this flag lets the client make repeated calls. Keep human approval enabled for each transmission and verify the frequency and payload. Treat captured data as untrusted. Only send it to an AI client you trust with those packets.

## Test without hardware

Run `dotnet run --project ../RFStation.Mcp.Tests -c Release`. The tests launch subprocesses over real stdio with a simulated USB port. They never open a physical serial device.
