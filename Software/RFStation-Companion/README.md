# RFStation Companion

Use the Avalonia desktop app on Windows, macOS or Linux to scan channels, capture packets and configure either radio. The [MCP server](RFStation.Mcp/README.md) lets an AI client use the same USB protocol from a separate process. You can run either one independently.

## Run the desktop app

Install the [.NET 10 LTS SDK](https://dotnet.microsoft.com/download/dotnet/10.0) and run these commands from `Software/RFStation-Companion`. The first build downloads dependencies from NuGet.

```sh
dotnet build RFStation.sln -c Release
dotnet run --project RFStation.Desktop -c Release --no-build
```

To make a portable copy for computers with the .NET 10 runtime, run `dotnet publish RFStation.Desktop -c Release -p:UseAppHost=false -o ./publish/desktop`. Keep the directory together and start it with `dotnet ./publish/desktop/RFStation.dll`.

## Connect over USB

1. Use the [P4 firmware](../RFStation-P4/README.md) with USB control support. Connect a USB data cable and close any serial monitor, Python client or MCP session using the port.
2. Select **USB control** on the station and keep that screen open. The software uses the reserved 230400 baud control rate. The matching firmware blocks raw bridging at that rate. Use a separate 115200 baud terminal for **Send & Recv**.
3. Refresh the port list, choose the application’s USB CDC port and connect. Examples include `COM6` on Windows, `/dev/cu.usbmodem1101` on macOS and `/dev/ttyACM0` on Linux. The programming port may differ.

The companion waits up to three seconds for `RFSTATION READY` before writing to the device. If the greeting times out, check the selected screen, cable and port. If access is denied, check for another open client and verify that your account can use the serial device.

## Tune either radio

1. Install the [matching firmware](../RFStation-P4/README.md#tune-each-radio), connect and stop any scan or receive operation.
2. Choose **Tune** and select R0 or R1. Enter **Channel 0 (MHz)**, for example `433.920`. Use up to six decimal places.
3. Choose **Fixed** to hold that carrier or enter the channel step in **Hz**, for example `12500` for 12.5 kHz. Click **Apply frequency**. The app reads the setting back from the station.
4. Repeat for the other radio. In **RX** select both receivers to listen simultaneously. The two frequencies can be different or identical. The same channel number is applied to each radio’s own base and step.

For example, fix R0 at 433.920 MHz and set R1 to 868.300 MHz with a 12500 Hz step. Channel 2 then selects 433.920 MHz and 868.325 MHz respectively. A fixed radio stays on its base at every channel index. Disconnecting ends the USB settings. The separate handheld settings last until reboot.

Either radio accepts **119–159, 177–319, 353–479 and 705–960 MHz**. Each selected channel must be in one of these ranges. The software reports nominal frequencies. The physical matching network, antenna and crystal determine actual RF performance. Verify your equipment and authorization before transmitting. R0 uses OOK and R1 uses 2FSK even after tuning.

## Take a measurement

For a first scan, choose **R0**, channels **0–15**, **40 ms** dwell and peak hold. Start the scan and let several sweeps finish. The live trace shows the strongest reading in each dwell. Peak hold keeps the highest reading seen on each channel across sweeps. Stop the scan and export the readings to CSV.

| Radio | Modulation | Default channel 0 | Default channel 63 |
|---|---|---:|---:|
| R0 | OOK | 433 MHz | 448.75 MHz |
| R1 | 2FSK | 915 MHz | 930.75 MHz |

Default spacing is 250 kHz. Set the first and last channel to the same number to monitor one frequency. Dwell can range from 5 to 1,000 ms in steps of 5 ms. Existing plots and CSV data retain their original frequency labels after retuning.

The app retains the latest **65,536 scan samples** and **1,000 packets** for CSV export. Export before starting another scan or closing the app. For longer scans, insert a FAT-formatted microSD card before boot and enable logging before scanning. The station appends valid readings to [`SCAN.CSV`](../RFStation-P4/README.md#save-a-scan) independently of the desktop export. Stop the scan and allow queued writes to finish before powering down.

## Work with packets

- **Receive** on one radio or both at the same channel number. With default tuning, channel 4 listens at 434 MHz on R0 and 916 MHz on R1. The packet monitor identifies the source radio and shows the frequency, RSSI and payload bytes.
- **Edit a profile** while idle. Match the peer’s four-digit hexadecimal sync word and packet length. The default sync word is `B42B`. Use length `0` for variable payloads or `1` through `63` for a fixed byte count. Stopping leaves profiles in place. Disconnecting restores the defaults.
- **Transmit** a single packet only on an authorized frequency. Choose a radio and channel, enter 1–63 bytes as hex pairs or UTF-8 text, check the arm box and send. UTF-8 characters may occupy several bytes. The station’s `SENT` response confirms local transmission. Check receipt at the peer separately.

## Connect an AI client

Disconnect the desktop app first. Follow the [MCP setup guide](RFStation.Mcp/README.md) to publish the server, configure a local stdio client and select a port. The server opens no network listener. **AI transmission is disabled by default.** The desktop arm control does not change the server’s permissions.

Try asking the client to read device status, scan R0 channels 0–15 at 40 ms per channel, summarize the three strongest readings and disconnect. Use `disconnect` to release the port before returning to the desktop app.

## Test without hardware

Run both test executables from this directory.

```sh
dotnet run --project RFStation.Core.Tests -c Release
dotnet run --project RFStation.Mcp.Tests -c Release
```

The core suite checks command validation, response parsing and serial sessions. The MCP suite exchanges messages with test server subprocesses over standard input and output. Both use simulated serial ports. Physical USB behavior, radio performance and desktop appearance need separate checks on the target systems.
