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
    private bool settingsValid;
    private int plotRadio;
    private RadioButton? mode;
    private int RadioId => Math.Max(0, Radio.SelectedIndex);
    private bool TuningMode => mode == TuneMode;
    private bool Scanning => mode == ScanMode;
    private bool Receiving => mode == RxMode;
    private bool Sending => mode == TxMode;
    private bool Editing => mode == ProfileMode;
    private bool Connected => session?.IsConnected == true && status.HasValue;

    public MainWindow()
    {
        InitializeComponent();
        Rows.ItemsSource = capture.Packets;
        foreach (var choice in new[] { TuneMode, ScanMode, RxMode, TxMode, ProfileMode })
            choice.IsCheckedChanged += (_, _) =>
            {
                if (choice.IsChecked == true) SelectMode(choice);
            };
        Radio.SelectionChanged += (_, _) =>
        {
            if (TuningMode && RadioId != 2) LoadPlan(Plan(RadioId));
            LoadProfile();
            PreviewSettings();
        };
        foreach (var box in new[] { First, Last, Dwell, Channel, Payload, FixedLength, SyncWord, BaseMHz, StepHz })
            box.TextChanged += (_, _) => PreviewSettings();
        EncodingChoice.SelectionChanged += (_, _) => PreviewSettings();
        Arm.IsCheckedChanged += (_, _) => UpdateActions();
        Ports.SelectionChanged += (_, _) => UpdateActions();
        Plot.ChannelSelected += ch =>
        {
            if (busy || (streaming && !Scanning)) return;
            Arm.IsChecked = false;
            if (Plot.Plan != Plan(plotRadio))
            {
                Report($"R{plotRadio} was retuned. Start a new scan before selecting a point.", true);
                return;
            }
            Radio.SelectedIndex = plotRadio;
            Channel.Text = ch.ToString(CultureInfo.InvariantCulture);
            Report($"Packet channel set to R{plotRadio} · CH {ch} · {Capture.MHz(Plot.Plan.FrequencyHz(ch))} MHz");
        };
        Closed += (_, _) =>
        {
            var current = session;
            session = null;
            if (current != null) _ = current.DisposeAsync();
        };
        SelectMode(ScanMode);
        FindPorts();
    }

    private void Report(string message, bool error = false)
    {
        Feedback.Text = message;
        Feedback.Foreground = error ? Amber : Muted;
        ToolTip.SetTip(Feedback, message);
    }

    private void SelectMode(RadioButton choice)
    {
        mode = choice;
        if (!Receiving && RadioId == 2) Radio.SelectedIndex = 0;
        Both.IsVisible = Receiving;
        FrequencyOptions.IsVisible = TuningMode;
        ScanOptions.IsVisible = Scanning;
        Tuning.IsVisible = Sending || Receiving;
        ProfileOptions.IsVisible = Editing;
        Arm.IsVisible = TxOptions.IsVisible = Sending;
        RunAction.Content = TuningMode ? "Apply frequency" : Scanning ? "Start scan" : Receiving ? "Start receiving" :
            Sending ? "Send packet" : "Apply profile";
        RunAction.Classes.Set("primary", !Sending);
        RunAction.Classes.Set("danger", Sending);
        if (TuningMode) LoadPlan(Plan(RadioId));
        if (Editing) LoadProfile();
        PreviewSettings();
    }

    private FrequencyPlan Plan(int radio) => status?.Plan(radio) ?? FrequencyPlan.Default(radio);

    private void ShowPlans()
    {
        string Summary(int id)
        {
            var plan = Plan(id);
            string label = RadioId == 2 ? $"R{id} CH 0" : "CH 0";
            string step = plan.StepHz == 0 ? "Fixed" : $"+{plan.StepHz:N0} Hz";
            return $"{label}  ·  {Capture.MHz(plan.BaseHz)} MHz  ·  {step}";
        }
        PlanSummary.Text = RadioId == 2 ? $"{Summary(0)}\n{Summary(1)}" : Summary(RadioId);
        PlotHint.Text = Plot.Plan == Plan(plotRadio) ? PickHint : "Previous tuning · Scan again to select a point";
    }

    private const string PickHint = "Select a point to set the packet channel";

    private void ResetSpectrum(int radio, int first, int last, string range)
    {
        plotRadio = radio;
        RangeLabel.Text = $"R{radio}   ·   {range}";
        Plot.Reset(Plan(radio), first, last);
        PlotHint.Text = PickHint;
    }

    private void LoadPlan(FrequencyPlan plan)
    {
        BaseMHz.Text = Capture.MHz(plan.BaseHz);
        StepHz.Text = plan.StepHz.ToString(CultureInfo.InvariantCulture);
    }

    private void FixedClick(object? sender, RoutedEventArgs e) => StepHz.Text = "0";

    private void DefaultsClick(object? sender, RoutedEventArgs e) => LoadPlan(FrequencyPlan.Default(RadioId));

    private FrequencyPlan RequestedPlan()
    {
        // Decimal arithmetic keeps a six-place MHz entry exact to one Hz.
        var text = (BaseMHz.Text ?? "").Trim().Replace(',', '.');
        int point = text.IndexOf('.');
        if (!decimal.TryParse(text, NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out var mhz)
            || (point >= 0 && text.Length - point > 7))
            throw new ArgumentException("Enter MHz with up to six decimal places.");
        if (mhz is < 119 or > 960) throw new ArgumentException("Enter a supported frequency between 119 and 960 MHz.");
        var plan = new FrequencyPlan((int)(mhz * 1_000_000m), Number(StepHz, "the channel step in Hz"));
        plan.FrequencyHz(0);
        return plan;
    }

    private static int LastConsecutiveChannel(FrequencyPlan plan)
    {
        if (plan.StepHz == 0) return 0;
        for (int ch = 1; ch <= 63; ch++)
        {
            long hz = plan.BaseHz + (long)ch * plan.StepHz;
            if (hz > int.MaxValue || !FrequencyPlan.IsSupported((int)hz)) return ch - 1;
        }
        return 63;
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
        LogToCard.IsEnabled = status?.SdAvailable == true;
        bool available = status is { } s && (RadioId switch { 0 => s.Radio0, 1 => s.Radio1, _ => s.Radio0 && s.Radio1 });
        bool ready = connected && !busy && !streaming && available && settingsValid;
        Arm.IsEnabled = ready;
        RunAction.IsEnabled = ready && (!Sending || Arm.IsChecked == true);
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
        ShowPlans();
        int radio = RadioId;
        PreviewTitle.Text = TuningMode ? "AFTER APPLYING" : Scanning ? "SWEEP RANGE" : Editing ? "CURRENT PROFILE" : "TUNING";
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
            if (TuningMode)
            {
                if (status is { F0: null })
                    throw new ArgumentException("Update the station firmware to enable frequency control.");
                var plan = RequestedPlan();
                int last = LastConsecutiveChannel(plan);
                Preview.Text = $"R{radio}   ·   {Range(plan, 0, last)}";
                Hint.Text = plan.StepHz == 0 ? "Fixed frequency on all channels" :
                    last == 0 ? "Single channel sweep at CH 0" :
                    $"CH 0–{last}   ·   {plan.StepHz:N0} Hz steps";
            }
            else if (Scanning)
            {
                int first = Number(First, "the first channel"), last = Number(Last, "the last channel");
                int dwell = Number(Dwell, "dwell");
                Protocol.Scan(radio, first, last, dwell, false);
                var plan = Plan(radio);
                string range = Range(plan, first, last);
                Preview.Text = range;
                int count = last - first + 1;
                Hint.Text = $"{count} channel{(count == 1 ? "" : "s")}   ·   {count * dwell / 1000.0:0.###} s dwell per sweep";
                if (capture.SampleCount == 0 && !streaming)
                    ResetSpectrum(radio, first, last, range);
            }
            else if (Editing)
            {
                Preview.Text = $"R{radio}   ·   {format}";
                Hint.Text = $"Sync word {sync}   ·   Hardware CRC";
            }
            else
            {
                int channel = Number(Channel, "channel");
                Preview.Text = PacketTuning(radio, channel);
                Hint.Text = radio == 2 ? "Both radios at the same channel number" : $"{format}   ·   Sync {sync}";
            }
            if (status is { } s && (!s.Radio0 && radio != 1 || !s.Radio1 && radio != 0))
                Hint.Text = "Selected radio unavailable. Check device status.";
            settingsValid = true;
        }
        catch (ArgumentException error)
        {
            settingsValid = false;
            Preview.Text = "Check settings";
            Hint.Text = error.Message.Split('\n')[0];
        }
        UpdateActions();
    }

    private string PacketTuning(int radio, int channel)
    {
        string Tuned(int id) => $"R{id}   ·   {Capture.MHz(Plan(id).FrequencyHz(channel))} MHz";
        return radio == 2 ? $"{Tuned(0)}\n{Tuned(1)}" : Tuned(radio);
    }

    private static string Range(FrequencyPlan plan, int first, int last)
    {
        // A sweep can start and end inside supported bands but cross an unsupported gap.
        for (int ch = first + 1; ch < last; ch++) plan.FrequencyHz(ch);
        int low = plan.FrequencyHz(first), high = plan.FrequencyHz(last);
        return low == high ? $"{Capture.MHz(low)} MHz" : $"{Capture.MHz(low)} – {Capture.MHz(high)} MHz";
    }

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
            if (TuningMode) LoadPlan(Plan(RadioId));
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
        if (TuningMode) LoadPlan(Plan(RadioId));
        LoadProfile();
        PreviewSettings();
        await device.DisposeAsync();
    }

    private async Task ReadDeviceAsync(StationSession device)
    {
        var response = await device.CommandAsync(Protocol.Status);
        if (session != device || !Protocol.TryParseStatus(response, out var s))
            throw new InvalidDataException("Could not read RFStation status.");
        bool changed = s.Plan(0) != Plan(0) || s.Plan(1) != Plan(1);
        status = s;
        streaming = s.Mode is "SCAN" or "RX";
        if (changed) PreviewSettings();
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
        if (!Connected || streaming || !settingsValid || session is not { } device) return;
        int radio = RadioId;
        if (TuningMode)
        {
            var plan = RequestedPlan();
            await device.CommandAsync(Protocol.Frequency(radio, plan.BaseHz, plan.StepHz));
            await ReadDeviceAsync(device);
            if (Plan(radio) != plan)
                throw new InvalidDataException($"R{radio} did not confirm the requested tuning. Check device status.");
            LoadPlan(plan);
            Channel.Text = First.Text = "0";
            int last = LastConsecutiveChannel(plan);
            Last.Text = last.ToString(CultureInfo.InvariantCulture);
            if (capture.SampleCount == 0) ResetSpectrum(radio, 0, last, Range(plan, 0, last));
            PreviewSettings();
            Report($"R{radio} CH 0 set to {Capture.MHz(plan.BaseHz)} MHz   ·   Step {plan.StepHz:N0} Hz");
        }
        else if (Scanning)
        {
            int first = Number(First, "the first channel"), last = Number(Last, "the last channel");
            bool hold = Hold.IsChecked == true, logging = LogToCard.IsChecked == true;
            string command = Protocol.Scan(radio, first, last, Number(Dwell, "dwell"), hold);
            string range = Range(Plan(radio), first, last);
            if (logging) await device.CommandAsync(Protocol.Log(true));
            try
            {
                // Prepare the chart before the first read. A single read may include OK and data.
                capture.StartScan();
                ResetSpectrum(radio, first, last, range);
                Plot.ShowPeak = PeakKey.IsVisible = hold;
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
            int channel = Number(Channel, "channel");
            string tuning = PacketTuning(radio, channel);
            await device.CommandAsync(Protocol.Receive(radio, channel));
            streaming = true;
            Report($"Listening on {tuning.Replace("\n", "   ·   ")}.");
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
            var plan = Plan(radio);
            int hz = plan.FrequencyHz(channel);
            string hex = PayloadHex();
            string command = Protocol.Transmit(radio, channel, hex);
            int length = CurrentProfile().Length;
            if (length != 0 && length != hex.Length / 2)
                throw new ArgumentException($"This profile requires exactly {length} bytes.");
            // Never send an armed frame at a different frequency after a device reset.
            await ReadDeviceAsync(device);
            if (status is not { Mode: "IDLE" } || Plan(radio) != plan)
                throw new InvalidOperationException("Radio state changed. Check tuning before arming again.");
            Report($"Waiting for confirmation on {Capture.MHz(hz)} MHz…");
            await device.CommandAsync(command);
            RecordPacket(new(DateTimeOffset.UtcNow, true, radio, channel, null, hex, hz));
            Report($"R{radio} confirmed {hex.Length / 2} bytes on {Capture.MHz(hz)} MHz.");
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
            if (!Plot.Accepts(s))
            {
                Report("Scan frequency differs from the plot. Stop and check device status.", true);
                return;
            }
            capture.Record(s);
            NoScan.IsVisible = false;
            Plot.Add(s.Channel, s.Rssi ?? short.MinValue, s.Peak ?? short.MinValue);
            SweepLabel.Text = $"Sweep {s.Sweep + 1}   ·   {capture.SampleCount:N0} samples";
            if (capture.Strongest is { } best)
                Strongest.Text = $"Max  {best.Rssi} dBm   ·   CH {best.Channel}";
            ExportScan.IsEnabled = true;
        }
        else if (Protocol.TryParsePacket(line, out var p))
            RecordPacket(new(timestamp, false, p.Radio, p.Channel, p.Rssi, p.Hex, p.FrequencyHz));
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
