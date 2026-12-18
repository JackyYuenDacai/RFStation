using System.Collections.Concurrent;
using System.Globalization;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading.Channels;
using RFStation.Core;

// No test constructs a SerialPort or opens a real device.
const string status = "R0=1 R1=0 MODE=SCAN TX=4294967295 RX=4 DROP=2 SD=1 LOG=0 MISSED=8 P0=0/B42B P1=63/ABCD";
var deadline = TimeSpan.FromSeconds(3);

void Check(bool condition, [CallerArgumentExpression(nameof(condition))] string? expression = null)
{
    if (!condition) throw new InvalidOperationException($"Failed check: {expression}");
}

async Task Throws<T>(Func<Task> call) where T : Exception
{
    Task? operation = null;
    try
    {
        operation = call();
        await operation.WaitAsync(deadline);
    }
    catch (T) when (operation is null || operation.IsCompleted) { return; }
    throw new InvalidOperationException($"Expected {typeof(T).Name}.");
}

void Reject<T>(Func<T> command)
{
    try { command(); }
    catch (ArgumentException) { return; }
    throw new InvalidOperationException("Accepted an invalid command.");
}

void FrequencyChecks()
{
    foreach (var (low, high) in new[] { (119, 159), (177, 319), (353, 479), (705, 960) })
    {
        int first = low * 1_000_000, last = high * 1_000_000;
        Check(FrequencyPlan.IsSupported(first) && FrequencyPlan.IsSupported(last));
        Check(!FrequencyPlan.IsSupported(first - 1) && !FrequencyPlan.IsSupported(last + 1));
        Check(new FrequencyPlan(first, last - first).FrequencyHz(1) == last);
        Reject(() => Protocol.Frequency(0, first - 1, 1));
        Reject(() => Protocol.Frequency(1, last + 1, 1));
        Reject(() => new FrequencyPlan(last, 1).FrequencyHz(1));
    }
    Check(Protocol.Frequency(0, 868_300_001, 12_500) == "FREQ 0 868300001 12500");
    Check(Protocol.Frequency(1, 433_920_000, 0) == "FREQ 1 433920000 0");
    Check(new FrequencyPlan(119_000_000, FrequencyPlan.MaxStepHz).FrequencyHz(1) == 960_000_000);
    Reject(() => Protocol.Frequency(2, 433_920_000, 0));
    Reject(() => Protocol.Frequency(1, 433_920_000, -1));
    Reject(() => Protocol.Frequency(0, 119_000_000, FrequencyPlan.MaxStepHz + 1));
    Reject(() => FrequencyPlan.Default(-1));
    Reject(() => FrequencyPlan.Default(0).FrequencyHz(-1));
    Reject(() => new FrequencyPlan(433_920_000, 0).FrequencyHz(64));
    Reject(() => new FrequencyPlan(433_000_000, 536_870_912).FrequencyHz(8)); // 32-bit wrap to 433 MHz
    Reject(() => new FrequencyPlan(160_000_000, 20_000_000).FrequencyHz(1));

    Check(Protocol.TryParseStatus(status, out var legacy));
    Check(legacy.Plan(0) == new FrequencyPlan(433_000_000, 250_000));
    Check(legacy.Plan(1) == new FrequencyPlan(915_000_000, 250_000));
    Check(Protocol.TryParseStatus(status + " F0=868300001/12500 F1=433920000/0", out var custom));
    Check(custom.Plan(0).FrequencyHz(5) == 868_362_501);
    Check(custom.Plan(1).FrequencyHz(63) == 433_920_000);
    Reject(() => custom.Plan(2));
    foreach (string invalid in new[] { "F0=433920000/0", "F1=433920000/0", "F0=433920000 F1=915000000/0",
               "F0=160000000/0 F1=915000000/0", "F0=433920000/0 F1=915000000/841000001",
               "F0=433920000/0 F1=915000000/-1", "F0=433920000/0 F1=915000000/0/1" })
        Check(!Protocol.TryParseStatus(status + " " + invalid, out _));

    Check(Protocol.TryParseScan("SCAN 1 0 5 -32768 -81 868362501", out var sample));
    Check(sample == new ScanSample(1, 0, 5, null, -81, 868_362_501));
    Check(Protocol.TryParsePacket("RX 1 63 -72 00ff 433920000", out var packet));
    Check(packet == new ReceivedPacket(1, 63, -72, "00FF", 433_920_000));
    foreach (string invalid in new[] { "0", "159000001", "960000001", "4294967296", "433.92", "433920000 1" })
    {
        Check(!Protocol.TryParseScan("SCAN 1 0 5 -76 -81 " + invalid, out _));
        Check(!Protocol.TryParsePacket("RX 1 63 -72 00ff " + invalid, out _));
    }
}

void ProtocolChecks()
{
    Check(Protocol.Scan(1, 0, 63, 80, true) == "SCAN 1 0 63 80 1");
    Check(Protocol.Receive(2, 0) == "RX 2 0");
    Check(Protocol.Transmit(0, 63, "0a fF") == "TX 0 63 0AFF");
    Check(Protocol.Profile(1, 63, "b42b") == "PROFILE 1 63 B42B");
    Check(Protocol.Log(false) == "LOG 0" && Protocol.Log(true) == "LOG 1");
    Check(Protocol.FrequencyHz(0, 0) == 433_000_000 && Protocol.FrequencyHz(1, 63) == 930_750_000);
    Reject(() => Protocol.Scan(0, 5, 4, 5, false));
    Reject(() => Protocol.Scan(1, 0, 2, 12, false));
    Reject(() => Protocol.Receive(0, 64));
    Reject(() => Protocol.Transmit(2, 0, "00"));
    Reject(() => Protocol.Transmit(0, 0, "abc"));
    Reject(() => Protocol.Transmit(1, 0, new string('0', 128)));
    Reject(() => Protocol.Profile(0, 64, "B42B"));
    Reject(() => Protocol.Profile(0, 0, "ZZZZ"));

    Check(Protocol.TryParseScan("SCAN 1 0 5 -32768 -81", out var sample));
    Check(sample == new ScanSample(1, 0, 5, null, -81));
    Check(!Protocol.TryParseScan("SCAN 2 2 0 -81 -80", out _));
    Check(Protocol.TryParsePacket("RX 1 63 -72 00ff", out var packet));
    Check(packet == new ReceivedPacket(1, 63, -72, "00FF"));
    Check(!Protocol.TryParsePacket("RX 1 63 -72 ABC", out _));
    Check(!Protocol.TryParsePacket("RX 1 63 -32768 AA", out _));
    Check(Protocol.TryParseStatus(status, out var parsed));
    Check(parsed == new DeviceStatus(true, false, "SCAN", uint.MaxValue, 4, 2, true, false, 8, 0, "B42B", 63, "ABCD"));
    Check(!Protocol.TryParseStatus(status + " R1=1", out _));
    Check(!Protocol.TryParseStatus(status.Replace("P0=0", "P0=64"), out _));
}

void CaptureChecks()
{
    const string scanHeader = "sweep,radio,channel,frequency_hz,rssi_dbm,peak_dbm\r\n";
    const string packetHeader = "timestamp_utc,direction,radio,channel,frequency_hz,rssi_dbm,payload_hex\r\n";
    var capture = new Capture();
    var time = new DateTimeOffset(2026, 1, 1, 0, 1, 2, 345, TimeSpan.FromHours(8));
    var rx = new PacketRow(time, false, 0, 1, -85, "00AA");
    var tx = new PacketRow(time.AddSeconds(1), true, 1, 63, null, "FF");

    // Exercise locale differences even when the runtime only has invariant culture data.
    var previous = CultureInfo.CurrentCulture;
    var custom = (CultureInfo)CultureInfo.InvariantCulture.Clone();
    custom.NumberFormat.NumberDecimalSeparator = ",";
    custom.NumberFormat.NegativeSign = "−";
    CultureInfo.CurrentCulture = custom;
    try
    {
        capture.Record(new ScanSample(0, 0, 0, null, null));
        capture.Record(new ScanSample(0, 0, 1, null, -51));
        Check(capture.Strongest is null);
        capture.Record(new ScanSample(0, 0, 2, -80, -60));
        Check(capture.ScanCsv() == scanHeader +
              "0,0,0,433000000,,\r\n0,0,1,433250000,,-51\r\n0,0,2,433500000,-80,-60\r\n");
        Check(capture.Strongest?.Rssi == -80);
        var best = new ScanSample(0, 0, 3, -65, -65);
        capture.Record(best);
        capture.Record(new ScanSample(0, 0, 4, -90, -50));
        Check(capture.Strongest == best);

        capture.Record(rx);
        capture.Record(tx);
        Check(rx.Frequency == "433.25" && rx.Signal == "-85");
        Check(tx.Frequency == "930.75" && tx.Signal == "—");
        Check(capture.Packets.SequenceEqual(new[] { tx, rx }));
        Check(capture.PacketCsv() == packetHeader +
              "2025-12-31T16:01:02.3450000Z,RX,0,1,433250000,-85,00AA\r\n" +
              "2025-12-31T16:01:03.3450000Z,TX,1,63,930750000,,FF\r\n");

        // Retuning the same channel must leave previous rows labelled with their original frequencies.
        var retuned = new Capture();
        retuned.Record(new ScanSample(0, 0, 1, -60, -60, 868_012_501));
        retuned.Record(rx);
        retuned.Record(new PacketRow(time, false, 0, 1, -60, "01", 868_012_501));
        retuned.Record(new PacketRow(time, true, 0, 1, null, "02", 315_000_000));
        Check(retuned.Packets[1].Frequency == "868.012501" && retuned.Packets[0].Frequency == "315.00");
        Check(Capture.MHz(433_012_500) == "433.0125");
        Check(retuned.ScanCsv() == scanHeader + "0,0,1,868012501,-60,-60\r\n");
        Check(retuned.PacketCsv() == packetHeader +
              "2025-12-31T16:01:02.3450000Z,RX,0,1,433250000,-85,00AA\r\n" +
              "2025-12-31T16:01:02.3450000Z,RX,0,1,868012501,-60,01\r\n" +
              "2025-12-31T16:01:02.3450000Z,TX,0,1,315000000,,02\r\n");
    }
    finally { CultureInfo.CurrentCulture = previous; }

    capture.StartScan();
    Check(capture.SampleCount == 0 && capture.Strongest is null && capture.ScanCsv() == scanHeader);
    Check(capture.Packets.Count == 2);
    var first = new ScanSample(0, 1, 4, -42, -42);
    capture.Record(first);
    for (int i = 1; i <= Capture.MaxReadings + 1; i++)
        capture.Record(new ScanSample(i, 1, 4, -77, -42));
    Check(capture.SampleCount == Capture.MaxReadings);
    Check(capture.Strongest == first); // The running maximum outlives its exported row.
    var scans = capture.ScanCsv().Split("\r\n", StringSplitOptions.RemoveEmptyEntries);
    Check(scans.Length == Capture.MaxReadings + 1);
    Check(scans[1] == "2,1,4,916000000,-77,-42");
    Check(scans[^1] == $"{Capture.MaxReadings + 1},1,4,916000000,-77,-42");

    capture.ClearPackets();
    Check(capture.Packets.Count == 0 && capture.PacketCsv() == packetHeader);
    Check(capture.SampleCount == Capture.MaxReadings && capture.Strongest == first);
    for (int i = 0; i < Capture.MaxPackets + 2; i++)
        capture.Record(rx with { Hex = i.ToString("X4", CultureInfo.InvariantCulture) });
    Check(capture.Packets.Count == Capture.MaxPackets);
    Check(capture.Packets[0].Hex == $"{Capture.MaxPackets + 1:X4}" && capture.Packets[^1].Hex == "0002");
    var packets = capture.PacketCsv().Split("\r\n", StringSplitOptions.RemoveEmptyEntries);
    Check(packets.Length == Capture.MaxPackets + 1);
    Check(packets[1].EndsWith(",0002", StringComparison.Ordinal));
    Check(packets[^1].EndsWith($",{Capture.MaxPackets + 1:X4}", StringComparison.Ordinal));
}

async Task Connect(StationSession session, FakePort port)
{
    var connection = session.ConnectAsync("TEST");
    await port.Opened.Task.WaitAsync(deadline);
    port.Emit("RFSTATION REA");
    port.Emit("DY\r");
    port.Emit("\n");
    await connection.WaitAsync(deadline);
    Check(session.IsConnected && !port.HasWrites);
}

async Task SessionChecks()
{
    var port = new FakePort();
    await using var session = new StationSession(port, TimeSpan.FromSeconds(2));
    var lines = new ConcurrentQueue<string>();
    session.LineReceived += lines.Enqueue;
    var disconnected = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
    session.Disconnected += reason => disconnected.TrySetResult(reason);
    await Connect(session, port);
    await Throws<ArgumentException>(() => session.CommandAsync("STATUS\r\nTX 0 0 00"));
    Check(!port.HasWrites);

    var query = session.CommandAsync(Protocol.Status);
    Check(await port.NextWrite() == "STATUS");
    var stop = session.CommandAsync(Protocol.Stop);
    port.Emit("SCAN 3 0 2 -76 -70\r\nRX 1 0 -");
    port.Emit("64 FF00\r\n" + status + "\r\n");
    Check(await query.WaitAsync(deadline) == status);
    Check(lines.Contains("SCAN 3 0 2 -76 -70") && lines.Contains("RX 1 0 -64 FF00"));
    Check(await port.NextWrite() == "STOP");
    port.Emit("OK\r\n");
    Check(await stop.WaitAsync(deadline) == "OK");

    var tune = session.CommandAsync(Protocol.Frequency(1, 433_920_000, 0));
    Check(await port.NextWrite() == "FREQ 1 433920000 0");
    port.Emit("OK\r\n");
    Check(await tune.WaitAsync(deadline) == "OK");

    var rejected = session.CommandAsync(Protocol.Log(true));
    Check(await port.NextWrite() == "LOG 1");
    port.Emit("ERR SD\r\n");
    await Throws<InvalidOperationException>(() => rejected);
    Check(session.IsConnected);

    var tx = session.CommandAsync(Protocol.Transmit(1, 12, "0088"));
    Check(await port.NextWrite() == "TX 1 12 0088");
    port.Emit("OK TX\r\nRX 0 1 -80 AB\r\nSENT\r\n");
    Check(await tx.WaitAsync(deadline) == "SENT");
    Check(lines.Contains("RX 0 1 -80 AB"));
    var last = session.CommandAsync(Protocol.Status);
    Check(await port.NextWrite() == "STATUS");
    port.Emit("RFSTATION EXIT\r\n");
    await Throws<IOException>(() => last);
    await disconnected.Task.WaitAsync(deadline);
    Check(!session.IsConnected && !port.HasWrites);
}

async Task FailureChecks()
{
    var wrong = new FakePort();
    await using (var session = new StationSession(wrong, TimeSpan.FromSeconds(2)))
    {
        wrong.Emit("RFSTATION READY extra\r\n");
        await Throws<InvalidDataException>(() => session.ConnectAsync("TEST"));
        Check(!session.IsConnected && !wrong.HasWrites);
    }

    var silent = new FakePort();
    await using (var session = new StationSession(silent, TimeSpan.FromMilliseconds(250)))
    {
        await Throws<TimeoutException>(() => session.ConnectAsync("TEST"));
        Check(!session.IsConnected && !silent.HasWrites);
    }

    foreach (bool cancel in new[] { false, true })
    {
        var port = new FakePort();
        await using var session = new StationSession(port, TimeSpan.FromMilliseconds(600));
        await Connect(session, port);
        using var token = new CancellationTokenSource();
        var tx = session.CommandAsync(Protocol.Transmit(0, 0, "01"), token.Token);
        Check(await port.NextWrite() == "TX 0 0 01");
        port.Emit("OK TX\r\n"); // Submission alone cannot prove transmission.
        if (cancel)
        {
            token.Cancel();
            await Throws<OperationCanceledException>(() => tx);
        }
        else await Throws<TimeoutException>(() => tx);
        Check(!session.IsConnected && !port.HasWrites);
    }
}

ProtocolChecks();
FrequencyChecks();
CaptureChecks();
await SessionChecks();
await FailureChecks();
Console.WriteLine("RFStation.Core passed protocol, frequency, capture, CSV, greeting, interleaved traffic, TX confirmation, timeout and disconnect checks.");

sealed class FakePort : IStationPort
{
    private readonly BlockingCollection<byte[]> input = new();
    private readonly Channel<string> writes = Channel.CreateUnbounded<string>();
    public TaskCompletionSource Opened { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
    public bool HasWrites => writes.Reader.TryPeek(out _);
    public Task<string> NextWrite() => writes.Reader.ReadAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(3));
    public void Emit(string text) => input.Add(Encoding.ASCII.GetBytes(text));
    public void Open(string name) => Opened.SetResult();
    public void Write(string command) => writes.Writer.TryWrite(command);

    public int Read(byte[] buffer)
    {
        if (input.TryTake(out var chunk, 25))
        {
            chunk.CopyTo(buffer, 0);
            return chunk.Length;
        }
        if (input.IsCompleted) return 0;
        throw new TimeoutException();
    }

    public void Dispose() => input.CompleteAdding();
}
