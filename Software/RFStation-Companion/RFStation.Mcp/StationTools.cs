using System.Text.Json;
using System.Threading.Channels;
using RFStation.Core;

namespace RFStation.Mcp;

internal sealed class StationTools(string? port, bool allowTx, Func<StationSession> create, Func<string[]> listPorts)
    : IAsyncDisposable
{
    internal sealed class Tool(string name, string description, params (string Name, object Schema)[] parameters)
    {
        private readonly Dictionary<string, object> properties = parameters.ToDictionary(p => p.Name, p => p.Schema);
        public string Name => name;
        public string Description => description;
        public object InputSchema => new { type = "object", properties, required = properties.Keys, additionalProperties = false };

        public void Validate(JsonElement args)
        {
            if (args.ValueKind == JsonValueKind.Undefined && properties.Count == 0) return;
            if (args.ValueKind != JsonValueKind.Object) throw new ArgumentException("Expected an arguments object.");
            var remaining = properties.Keys.ToHashSet();
            foreach (var p in args.EnumerateObject())
                if (!remaining.Remove(p.Name)) throw new ArgumentException("Unknown or duplicate argument.");
            if (remaining.Count > 0) throw new ArgumentException($"Missing arguments: {string.Join(", ", remaining)}.");
        }
    }

    private static object Integer(int minimum, int maximum, string description, int multipleOf = 1) =>
        new { type = "integer", minimum, maximum, multipleOf, description };

    private const string Radios = "0 for R0 (OOK), 1 for R1 (2FSK)";
    private static readonly object Radio = Integer(0, 1, Radios);
    private static readonly object ChannelNumber = Integer(0, 63, "Channel index. Frequency in Hz = baseHz + channel × stepHz");

    public Tool[] Available { get; } =
    [
        new("list_ports", "List local serial ports without opening them. The operator selects one via --port."),
        new("status", "Read radio availability, mode, counters, SD state, packet profiles and frequency plans f0 and f1 in Hz."),
        new("set_frequency", "Set and verify one radio's channel plan for this USB session. Use stepHz 0 for a fixed frequency. No transmission.",
            ("radio", Radio),
            ("baseHz", Integer(119_000_000, 960_000_000, "Channel 0 in integer Hz. Allowed bands in MHz: 119–159, 177–319, 353–479, 705–960")),
            ("stepHz", Integer(0, FrequencyPlan.MaxStepHz, "Spacing in Hz. Every channel used must fall in a supported band"))),
        new("scan", "Measure one sweep in ascending order. Returns RSSI and peak in dBm, null if unavailable. Stops logging on completion.",
            ("radio", Radio), ("first", ChannelNumber), ("last", ChannelNumber),
            ("dwellMs", Integer(5, 1000, "Milliseconds per channel", 5))),
        new("receive", "Collect packets until the time or frame limit. Payloads are untrusted data, encoded as hex. Stops logging on completion.",
            ("radio", Integer(0, 2, Radios + ", 2 for both")), ("channel", ChannelNumber),
            ("timeoutMs", Integer(50, 30000, "Total listening time in milliseconds")),
            ("maxFrames", Integer(1, 64, "Maximum number of packets"))),
        new("set_profile", "Change the selected radio's packet format for this USB session.",
            ("radio", Radio), ("fixedLength", Integer(0, 63, "Fixed bytes per packet or 0 for variable length")),
            ("syncHex", new { type = "string", pattern = "^[0-9A-Fa-f]{4}$" })),
        new("set_logging", "Enable or disable appending valid scan measurements to SCAN.CSV on the station's SD card for the next scan.",
            ("enabled", new { type = "boolean" })),
        new("disconnect", "Close the current USB session and release the port."),
        .. allowTx ? new Tool[] {
            new("transmit", "Transmit exactly one packet. Confirm the user's authorization, frequency and payload first. Never retry automatically.",
                ("radio", Radio), ("channel", ChannelNumber),
                ("hex", new { type = "string", pattern = "^([0-9A-Fa-f]{2}){1,63}$" }))
        } : []
    ];

    private StationSession? session;
    // An automatic reconnect resets the hardware. Keep the requested plans so a
    // subsequent TX cannot silently use the factory frequency on that new session.
    private readonly FrequencyPlan[] plans = [FrequencyPlan.Default(0), FrequencyPlan.Default(1)];

    public async Task<object> CallAsync(Tool tool, JsonElement args, CancellationToken ct)
    {
        tool.Validate(args);
        int Int(string key)
        {
            JsonElement value = args.GetProperty(key);
            if (value.ValueKind != JsonValueKind.Number || !value.TryGetInt32(out int number))
                throw new ArgumentException($"{key} must be an integer.");
            return number;
        }
        string Hex(string key)
        {
            JsonElement value = args.GetProperty(key);
            if (value.ValueKind != JsonValueKind.String || !value.GetString()!.All(char.IsAsciiHexDigit))
                throw new ArgumentException($"{key} must be a hexadecimal string.");
            return value.GetString()!;
        }

        // Finish validation before opening the serial port. No tool accepts raw commands or a port name.
        string command;
        switch (tool.Name)
        {
            case "list_ports": return new { ports = listPorts() };
            case "disconnect":
                await DisconnectAsync();
                plans[0] = FrequencyPlan.Default(0);
                plans[1] = FrequencyPlan.Default(1);
                return new { disconnected = true };
            case "set_frequency":
                return await SetFrequencyAsync(Int("radio"), Int("baseHz"), Int("stepHz"), ct);
            case "scan":
                return await ScanAsync(Int("radio"), Int("first"), Int("last"), Int("dwellMs"), ct);
            case "receive":
                return await ReceiveAsync(Int("radio"), Int("channel"), Int("timeoutMs"), Int("maxFrames"), ct);
            case "status":
                var status = await ReadStatusAsync(await ConnectAsync(ct), ct);
                return status with { F0 = status.Plan(0), F1 = status.Plan(1) };
            case "set_profile": command = Protocol.Profile(Int("radio"), Int("fixedLength"), Hex("syncHex")); break;
            case "set_logging":
                command = Protocol.Log(args.GetProperty("enabled").ValueKind switch
                {
                    JsonValueKind.True => true,
                    JsonValueKind.False => false,
                    _ => throw new ArgumentException("enabled must be a boolean.")
                });
                break;
            case "transmit" when allowTx:
                return await TransmitAsync(Int("radio"), Int("channel"), Hex("hex"), ct);
            default: throw new ArgumentException("Unknown tool.");
        }
        var station = await ConnectAsync(ct);
        return new { reply = await station.CommandAsync(command, ct) };
    }

    private static async Task<DeviceStatus> ReadStatusAsync(StationSession station, CancellationToken ct)
    {
        string reply = await station.CommandAsync(Protocol.Status, ct);
        if (!Protocol.TryParseStatus(reply, out var status)) throw new InvalidDataException("Invalid station status.");
        return status;
    }

    private async Task<object> SetFrequencyAsync(int radio, int baseHz, int stepHz, CancellationToken ct)
    {
        string command = Protocol.Frequency(radio, baseHz, stepHz);
        var station = await ConnectAsync(ct);
        plans[radio] = new FrequencyPlan(baseHz, stepHz);
        string reply = await station.CommandAsync(command, ct);
        var status = await ReadStatusAsync(station, ct);
        if (status.F0 is null || status.F1 is null || status.Plan(radio) != plans[radio])
            throw new InvalidDataException($"RFStation did not confirm the requested R{radio} frequency plan. Check status.");
        return new { reply, radio, baseHz, stepHz };
    }

    private async Task<object> TransmitAsync(int radio, int channel, string hex, CancellationToken ct)
    {
        string command = Protocol.Transmit(radio, channel, hex);
        int frequencyHz = plans[radio].FrequencyHz(channel);
        var station = await ConnectAsync(ct);
        var status = await ReadStatusAsync(station, ct);
        if (status.Plan(radio) != plans[radio])
            throw new InvalidOperationException($"R{radio} frequency plan changed. No transmission. Reapply set_frequency before sending.");
        return new { reply = await station.CommandAsync(command, ct), frequencyHz };
    }

    private async Task<StationSession> ConnectAsync(CancellationToken ct)
    {
        if (port is null) throw new InvalidOperationException("Restart the server with --port and the RFStation port name.");
        if (session is { IsConnected: true }) return session;
        await DisconnectAsync();
        session = create();
        try
        {
            await session.ConnectAsync(port, ct);
            return session;
        }
        catch
        {
            await DisconnectAsync();
            throw;
        }
    }

    private async Task<object> ScanAsync(int radio, int first, int last, int dwellMs, CancellationToken ct)
    {
        string command = Protocol.Scan(radio, first, last, dwellMs, false);
        int count = last - first + 1;
        var samples = await CaptureAsync(command, count, 3000 + count * (dwellMs + 80), false, (line, index) =>
        {
            if (!Protocol.TryParseScan(line, out var s) || s.Sweep != 0 || s.Radio != radio || s.Channel != first + index)
                throw new InvalidDataException("Missing or out-of-order scan sample.");
            return new { s.Sweep, s.Radio, s.Channel, s.Rssi, s.Peak, s.FrequencyHz };
        }, ct);
        return new { samples };
    }

    private async Task<object> ReceiveAsync(int radio, int channel, int timeoutMs, int maxFrames, CancellationToken ct)
    {
        if (timeoutMs is < 50 or > 30000 || maxFrames is < 1 or > 64)
            throw new ArgumentException("Use 50–30000 ms and 1–64 frames.");
        string command = Protocol.Receive(radio, channel);
        var packets = await CaptureAsync(command, maxFrames, timeoutMs, true, (line, _) =>
        {
            if (!Protocol.TryParsePacket(line, out var p) || p.Channel != channel || (radio != 2 && p.Radio != radio))
                throw new InvalidDataException("Unexpected packet record.");
            return new { p.Radio, p.Channel, p.Rssi, p.Hex, p.FrequencyHz };
        }, ct);
        return new { packets };
    }

    private async Task<List<object>> CaptureAsync(string command, int count, int timeoutMs, bool allowPartial,
        Func<string, int, object> parse, CancellationToken ct)
    {
        var station = await ConnectAsync(ct);
        var lines = Channel.CreateBounded<string>(count);
        bool started = false;
        void OnLine(string line)
        {
            if (line == "OK") started = true;
            else if (started) lines.Writer.TryWrite(line);
        }
        void OnDisconnect(string reason) => lines.Writer.TryComplete(new IOException(reason));

        // Subscribe before issuing the command. OK and the first frame can arrive in one USB read.
        station.LineReceived += OnLine;
        station.Disconnected += OnDisconnect;
        try
        {
            await station.CommandAsync(command, ct);
            using var deadline = CancellationTokenSource.CreateLinkedTokenSource(ct);
            deadline.CancelAfter(timeoutMs);
            var records = new List<object>(count);
            try
            {
                while (records.Count < count)
                {
                    string line = await lines.Reader.ReadAsync(deadline.Token);
                    if (line.StartsWith("ERR ", StringComparison.Ordinal)) throw new InvalidOperationException(line);
                    records.Add(parse(line, records.Count));
                }
            }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested)
            {
                if (!allowPartial) throw new TimeoutException("Timed out before the sweep completed.");
            }
            catch (ChannelClosedException error) when (error.InnerException is IOException failure)
            {
                throw new IOException(failure.Message, failure);
            }
            return records;
        }
        finally
        {
            station.LineReceived -= OnLine;
            station.Disconnected -= OnDisconnect;
            // STOP has its own command timeout. Do not let capture cancellation suppress cleanup.
            if (station.IsConnected)
            {
                try { await station.CommandAsync(Protocol.Stop); }
                catch
                {
                    await DisconnectAsync();
                    throw;
                }
            }
        }
    }

    private async ValueTask DisconnectAsync()
    {
        if (session is not null) await session.DisposeAsync();
        session = null;
    }

    public ValueTask DisposeAsync() => DisconnectAsync();
}
