using System.Globalization;
using System.Text;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using RFStation.Core;

namespace RFStation.Desktop;

public sealed partial class MainWindow : Window
{
    private static readonly IBrush Mint = Brush.Parse("#40D6CB");
    private static readonly IBrush Amber = Brush.Parse("#FFB457");
    private static readonly IBrush Muted = Brush.Parse("#A4B6CA");
    private readonly Capture capture = new();
    private StationSession? session;
    private DeviceStatus? status;
    private bool busy;
    private bool streaming;
    private int plotRadio;
    private int RadioId => Math.Max(0, Radio.SelectedIndex);
    private bool Scanning => ScanMode.IsChecked == true;
    private bool Receiving => RxMode.IsChecked == true;
    private bool Sending => TxMode.IsChecked == true;
    private bool Editing => ProfileMode.IsChecked == true;
    private bool Connected => session?.IsConnected == true && status.HasValue;

    public MainWindow()
    {
        InitializeComponent();
        Rows.ItemsSource = capture.Packets;
        foreach (var mode in new[] { ScanMode, RxMode, TxMode, ProfileMode })
            mode.IsCheckedChanged += (_, _) =>
            {
                if (mode.IsChecked == true) SelectMode();
            };
        Radio.SelectionChanged += (_, _) => { LoadProfile(); PreviewSettings(); };
        foreach (var box in new[] { First, Last, Dwell, Channel, Payload, FixedLength, SyncWord })
            box.TextChanged += (_, _) => PreviewSettings();
        EncodingChoice.SelectionChanged += (_, _) => PreviewSettings();
        Arm.IsCheckedChanged += (_, _) => UpdateActions();
        Ports.SelectionChanged += (_, _) => UpdateActions();
        Plot.ChannelSelected += ch =>
        {
            if (busy || (streaming && !Scanning)) return;
            Radio.SelectedIndex = plotRadio;
            Channel.Text = ch.ToString(CultureInfo.InvariantCulture);
            Arm.IsChecked = false;
            Report($"Packet channel set to R{plotRadio} · CH {ch} · {Capture.MHz(plotRadio, ch)} MHz");
        };
        Closed += (_, _) =>
        {
            var current = session;
            session = null;
            if (current != null) _ = current.DisposeAsync();
        };
        SelectMode();
        FindPorts();
    }

    private void Report(string message, bool error = false)
    {
        Feedback.Text = message;
        Feedback.Foreground = error ? Amber : Muted;
        ToolTip.SetTip(Feedback, message);
    }

    private void SelectMode()
    {
        if (!Receiving && RadioId == 2) Radio.SelectedIndex = 0;
        Both.IsVisible = Receiving;
        ScanOptions.IsVisible = Scanning;
        Tuning.IsVisible = Sending || Receiving;
        ProfileOptions.IsVisible = Editing;
        Arm.IsVisible = TxOptions.IsVisible = Sending;
        RunAction.Content = Scanning ? "Start scan" : Receiving ? "Start receiving" :
            Sending ? "Send packet" : "Apply profile";
        RunAction.Classes.Set("primary", !Sending);
        RunAction.Classes.Set("danger", Sending);
        if (Editing) LoadProfile();
        PreviewSettings();
    }

    private void LoadProfile()
    {
        var (length, sync) = CurrentProfile();
        FixedLength.Text = length.ToString(CultureInfo.InvariantCulture);
        SyncWord.Text = sync;
    }

    private (int Length, string Sync) CurrentProfile() => status is not { } s
        ? (0, "B42B") : RadioId == 0 ? (s.Fixed0, s.Sync0) : (s.Fixed1, s.Sync1);

    private void UpdateActions()
    {
        bool connected = Connected;
        Indicator.Fill = connected ? Mint : Muted;
        LinkState.Text = connected ? (streaming ? (Scanning ? "Scanning" : "Receiving") : "Connected") : "Offline";
        Connect.Content = connected ? "Disconnect" : "Connect";
        Connect.IsEnabled = !busy && (connected || Ports.SelectedItem is string);
        Refresh.IsEnabled = Ports.IsEnabled = !busy && !connected;
        ReadStatus.IsEnabled = connected && !busy;
        Inputs.IsEnabled = !busy && !streaming;
        Stop.IsEnabled = connected && !busy && streaming;
        Arm.IsEnabled = connected && !busy;
        LogToCard.IsEnabled = status?.SdAvailable == true;
        bool available = status is { } s && (RadioId switch { 0 => s.Radio0, 1 => s.Radio1, _ => s.Radio0 && s.Radio1 });
        RunAction.IsEnabled = connected && !busy && !streaming && available && (!Sending || Arm.IsChecked == true);
    }

    private static int Number(TextBox box, string name) =>
        int.TryParse(box.Text, NumberStyles.None, CultureInfo.InvariantCulture, out int value)
            ? value : throw new ArgumentException($"Enter a whole number for {name}.");

    private string PayloadHex() => EncodingChoice.SelectedIndex == 1
        ? Convert.ToHexString(Encoding.UTF8.GetBytes(Payload.Text ?? ""))
        : (Payload.Text ?? "").Replace(" ", "").ToUpperInvariant();

    private void PreviewSettings()
    {
        Arm.IsChecked = false;
        UpdateActions();
        int radio = RadioId;
        PreviewTitle.Text = Scanning ? "SWEEP RANGE" : Editing ? "CURRENT PROFILE" : "TUNING";
        var (length, sync) = CurrentProfile();
        string format = length == 0 ? "Variable length" : $"{length} fixed bytes";
        if (Sending)
        {
            Payload.Watermark = EncodingChoice.SelectedIndex == 1 ? "Enter text" : "48 65 6C 6C 6F";
            string hex = PayloadHex();
            PayloadInfo.Text = hex.Length % 2 != 0 || !hex.All(char.IsAsciiHexDigit)
                ? "Enter complete hex pairs" : $"{hex.Length / 2} / {(length == 0 ? 63 : length)} bytes";
        }
        try
        {
            if (Scanning)
            {
                int first = Number(First, "the first channel"), last = Number(Last, "the last channel");
                int dwell = Number(Dwell, "dwell");
                Protocol.Scan(radio, first, last, dwell, false);
                string range = Range(radio, first, last);
                Preview.Text = range;
                int count = last - first + 1;
                Hint.Text = $"{count} channel{(count == 1 ? "" : "s")}   ·   {count * dwell / 1000.0:0.###} s dwell per sweep";
                if (capture.SampleCount == 0 && !streaming)
                {
                    plotRadio = radio;
                    RangeLabel.Text = $"R{radio}   ·   {range}";
                    Plot.Reset(radio, first, last);
                }
            }
            else if (Editing)
            {
                Preview.Text = $"R{radio}   ·   {format}";
                Hint.Text = $"Sync word {sync}   ·   Hardware CRC";
            }
            else
            {
                int channel = Number(Channel, "channel");
                Preview.Text = radio == 2
                    ? $"{Capture.MHz(0, channel)} and {Capture.MHz(1, channel)} MHz"
                    : $"R{radio}   ·   {Capture.MHz(radio, channel)} MHz";
                Hint.Text = radio == 2 ? "Both radios at the same channel number" : $"{format}   ·   Sync {sync}";
            }
            if (status is { } s && (!s.Radio0 && radio != 1 || !s.Radio1 && radio != 0))
                Hint.Text = "Selected radio unavailable. Check device status.";
        }
        catch (ArgumentException error)
        {
            Preview.Text = "Check settings";
            Hint.Text = error.Message.Split('\n')[0];
        }
    }

    private static string Range(int radio, int first, int last) => first == last
        ? $"{Capture.MHz(radio, first)} MHz" : $"{Capture.MHz(radio, first)} – {Capture.MHz(radio, last)} MHz";

    private void RefreshPorts(object? sender, RoutedEventArgs e) => FindPorts();

    private void FindPorts()
    {
        try
        {
            string? selected = Ports.SelectedItem as string;
            var names = StationSession.GetPorts();
            Ports.ItemsSource = names;
            Ports.SelectedItem = names.Contains(selected) ? selected : names.FirstOrDefault();
            Report(names.Length == 0 ? "No serial ports found. Connect RFStation by USB and refresh."
                : "Select USB control on RFStation, choose its serial port and connect.");
        }
        catch (Exception error) { Report(error.Message, true); }
        UpdateActions();
    }

    private async Task ExecuteAsync(Func<Task> operation)
    {
        if (busy) return;
        busy = true;
        UpdateActions();
        try { await operation(); }
        catch (Exception error) { Report(error.Message, true); }
        finally
        {
            busy = false;
            UpdateActions();
        }
    }

    private async void ConnectClick(object? sender, RoutedEventArgs e) => await ExecuteAsync(async () =>
    {
        if (session is { } old)
        {
            await DisconnectAsync(old);
            Report("Disconnected. The USB port is available to other clients.");
            return;
        }
        if (Ports.SelectedItem is not string name) return;
        Report($"Waiting for RFStation on {name}…");
        var device = new StationSession();
        session = device;
        device.LineReceived += line =>
        {
            if (line.StartsWith("SCAN ") || line.StartsWith("RX ") || line.StartsWith("ERR "))
            {
                var timestamp = DateTimeOffset.UtcNow;
                Dispatcher.UIThread.Post(() =>
                {
                    if (session == device) OnRecord(line, timestamp);
                });
            }
        };
        device.Disconnected += reason => Dispatcher.UIThread.Post(async () =>
        {
            if (session != device) return;
            await DisconnectAsync(device);
            Report(reason, true);
        });
        try
        {
            await device.ConnectAsync(name);
            await ReadDeviceAsync(device);
            if (status is { Radio0: false, Radio1: true }) Radio.SelectedIndex = 1;
            LoadProfile();
            PreviewSettings();
            Report($"USB control connected on {name}.");
        }
        catch
        {
            await DisconnectAsync(device);
            throw;
        }
    });

    private async Task DisconnectAsync(StationSession device)
    {
        if (session != device) return;
        session = null;
        status = null;
        streaming = false;
        DeviceInfo.Text = "";
        LogToCard.IsChecked = false;
        LoadProfile();
        PreviewSettings();
        await device.DisposeAsync();
    }

    private async Task ReadDeviceAsync(StationSession device)
    {
        var response = await device.CommandAsync(Protocol.Status);
        if (session != device || !Protocol.TryParseStatus(response, out var s))
            throw new InvalidDataException("Could not read RFStation status.");
        status = s;
        streaming = s.Mode is "SCAN" or "RX";
        if (!s.SdAvailable) LogToCard.IsChecked = false;
        string card = s.Logging ? "SD logging" : s.SdAvailable ? "SD ready" : "No SD";
        DeviceInfo.Text = $"R0 {(s.Radio0 ? "OK" : "off")}   ·   R1 {(s.Radio1 ? "OK" : "off")}   ·   {card}   ·   {s.Dropped} B dropped";
        ToolTip.SetTip(DeviceInfo, $"TX {s.TxBytes} B · RX {s.RxBytes} B · Missed SD records {s.Missed}");
    }

    private async void StatusClick(object? sender, RoutedEventArgs e) => await ExecuteAsync(async () =>
    {
        await ReadDeviceAsync(session!);
        if (status is { } s)
            Report($"{s.Mode}   ·   TX {s.TxBytes} B   ·   RX {s.RxBytes} B   ·   {s.Missed} missed SD records");
    });

    private async void RunClick(object? sender, RoutedEventArgs e) => await ExecuteAsync(async () =>
    {
        if (!Connected || streaming || session is not { } device) return;
        int radio = RadioId;
        if (Scanning)
        {
            int first = Number(First, "the first channel"), last = Number(Last, "the last channel");
            bool hold = Hold.IsChecked == true, logging = LogToCard.IsChecked == true;
            string command = Protocol.Scan(radio, first, last, Number(Dwell, "dwell"), hold);
            if (logging) await device.CommandAsync(Protocol.Log(true));
            try
            {
                // Prepare the chart before the first read. A single read may include OK and data.
                capture.StartScan();
                plotRadio = radio;
                Plot.Reset(radio, first, last);
                Plot.ShowPeak = PeakKey.IsVisible = hold;
                RangeLabel.Text = $"R{radio}   ·   {Range(radio, first, last)}";
                Strongest.Text = "";
                SweepLabel.Text = "0 samples";
                NoScan.IsVisible = ExportScan.IsEnabled = false;
                await device.CommandAsync(command);
            }
            catch
            {
                NoScan.IsVisible = true;
                if (logging && device.IsConnected) await device.CommandAsync(Protocol.Stop);
                throw;
            }
            streaming = true;
            Report(logging ? "Scanning and recording to SCAN.CSV." : "Scanning. Stop to change settings.");
        }
        else if (Receiving)
        {
            await device.CommandAsync(Protocol.Receive(radio, Number(Channel, "channel")));
            streaming = true;
            Report("Listening for packets. Stop to change settings.");
        }
        else if (Editing)
        {
            await device.CommandAsync(Protocol.Profile(radio, Number(FixedLength, "length"), SyncWord.Text ?? ""));
            await ReadDeviceAsync(device);
            LoadProfile();
            PreviewSettings();
            Report($"R{radio} profile applied for this session.");
        }
        else if (Sending && Arm.IsChecked == true)
        {
            Arm.IsChecked = false;
            int channel = Number(Channel, "channel");
            string hex = PayloadHex();
            string command = Protocol.Transmit(radio, channel, hex);
            int length = CurrentProfile().Length;
            if (length != 0 && length != hex.Length / 2)
                throw new ArgumentException($"This profile requires exactly {length} bytes.");
            Report("Waiting for transmission confirmation…");
            await device.CommandAsync(command);
            RecordPacket(new(DateTimeOffset.UtcNow, true, radio, channel, null, hex));
            Report($"R{radio} confirmed transmission of {hex.Length / 2} bytes.");
        }
    });

    private async void StopClick(object? sender, RoutedEventArgs e) => await ExecuteAsync(async () =>
    {
        if (session is not { } device) return;
        await device.CommandAsync(Protocol.Stop);
        streaming = false;
        await ReadDeviceAsync(device);
        Report("Stopped. Captured data is available for export.");
    });

    private void OnRecord(string line, DateTimeOffset timestamp)
    {
        if (Protocol.TryParseScan(line, out var s) && s.Radio == plotRadio)
        {
            capture.Record(s);
            NoScan.IsVisible = false;
            Plot.Add(s.Channel, s.Rssi ?? short.MinValue, s.Peak ?? short.MinValue);
            SweepLabel.Text = $"Sweep {s.Sweep + 1}   ·   {capture.SampleCount:N0} samples";
            if (capture.Strongest is { } best)
                Strongest.Text = $"Max  {best.Rssi} dBm   ·   CH {best.Channel}";
            ExportScan.IsEnabled = true;
        }
        else if (Protocol.TryParsePacket(line, out var p))
            RecordPacket(new(timestamp, false, p.Radio, p.Channel, p.Rssi, p.Hex));
        else
        {
            // A receiver can fail to re-arm between samples without a pending command.
            // The radio task goes idle and disables logging in that case.
            if (streaming && line == "ERR RADIO")
            {
                streaming = false;
                UpdateActions();
            }
            Report(line.StartsWith("ERR ") ? line : "Unexpected USB data.", true);
        }
    }

    private void RecordPacket(PacketRow row)
    {
        capture.Record(row);
        ShowPacketCount();
    }

    private void ClearClick(object? sender, RoutedEventArgs e)
    {
        capture.ClearPackets();
        ShowPacketCount();
    }

    private void ShowPacketCount()
    {
        int count = capture.Packets.Count;
        PacketCount.Text = $"{count:N0} captured";
        Clear.IsEnabled = ExportPackets.IsEnabled = count != 0;
        NoPackets.IsVisible = count == 0;
    }

    private async void ExportClick(object? sender, RoutedEventArgs e)
    {
        bool scan = sender == ExportScan;
        string kind = scan ? "scan" : "packets";
        try
        {
            var csv = scan ? capture.ScanCsv() : capture.PacketCsv();
            var file = await StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
            {
                Title = $"Export {kind}",
                SuggestedFileName = $"RFStation-{kind}-{DateTime.Now:yyyyMMdd-HHmmss}.csv",
                DefaultExtension = "csv",
                FileTypeChoices = [new FilePickerFileType("CSV") { Patterns = ["*.csv"] }]
            });
            if (file is null) return;
            await using (var stream = await file.OpenWriteAsync())
            {
                if (stream.CanSeek) stream.SetLength(0);
                await stream.WriteAsync(Encoding.UTF8.GetBytes(csv));
            }
            Report($"Exported {file.Name}.");
        }
        catch (Exception error) { Report(error.Message, true); }
    }
}
