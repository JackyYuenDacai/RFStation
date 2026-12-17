using System.Globalization;

namespace RFStation.Core;

public readonly record struct ScanSample(long Sweep, int Radio, int Channel, int? Rssi, int? Peak);
public readonly record struct ReceivedPacket(int Radio, int Channel, int Rssi, string Hex);
public readonly record struct DeviceStatus(
    bool Radio0, bool Radio1, string Mode, long TxBytes, long RxBytes, long Dropped,
    bool SdAvailable, bool Logging, long Missed, int Fixed0, string Sync0, int Fixed1, string Sync1);

/// <summary>USB control ASCII commands and records. R0 and R1 use different bands.</summary>
public static class Protocol
{
    public const string Greeting = "RFSTATION READY";
    public const string Status = "STATUS";
    public const string Stop = "STOP";
    public const string Help = "HELP";
    public const int MaxPayloadBytes = 63;

    public static int FrequencyHz(int radio, int channel)
    {
        CheckRadio(radio);
        CheckChannel(channel);
        return (radio == 0 ? 433_000_000 : 915_000_000) + channel * 250_000;
    }

    public static string Scan(int radio, int first, int last, int dwellMs, bool hold)
    {
        CheckRadio(radio);
        CheckChannel(first);
        CheckChannel(last);
        if (first > last) throw new ArgumentException("The first channel must precede or equal the last channel.");
        if (dwellMs is < 5 or > 1000 || dwellMs % 5 != 0)
            throw new ArgumentOutOfRangeException(nameof(dwellMs), "Dwell must be 5–1000 ms in steps of 5 ms.");
        return $"SCAN {radio} {first} {last} {dwellMs} {(hold ? 1 : 0)}";
    }

    public static string Receive(int radio, int channel)
    {
        if (radio != 2) CheckRadio(radio);
        CheckChannel(channel);
        return $"RX {radio} {channel}";
    }

    public static string Transmit(int radio, int channel, string hex)
    {
        CheckRadio(radio);
        CheckChannel(channel);
        ArgumentNullException.ThrowIfNull(hex);
        var payload = hex.Replace(" ", "");
        if (!IsPayload(payload))
            throw new ArgumentException("Enter 1–63 complete hexadecimal bytes.", nameof(hex));
        return $"TX {radio} {channel} {payload.ToUpperInvariant()}";
    }

    public static string Profile(int radio, int fixedLength, string syncHex)
    {
        CheckRadio(radio);
        if (fixedLength is < 0 or > MaxPayloadBytes)
            throw new ArgumentOutOfRangeException(nameof(fixedLength), "Select 0 for variable length or 1–63 fixed bytes.");
        if (syncHex is not { Length: 4 } || !syncHex.All(char.IsAsciiHexDigit))
            throw new ArgumentException("Sync word must contain four hexadecimal digits.", nameof(syncHex));
        return $"PROFILE {radio} {fixedLength} {syncHex.ToUpperInvariant()}";
    }

    public static string Log(bool enabled) => enabled ? "LOG 1" : "LOG 0";

    private static void CheckRadio(int radio)
    {
        if (radio is < 0 or > 1)
            throw new ArgumentOutOfRangeException(nameof(radio), "Select a single radio, R0 or R1.");
    }

    private static void CheckChannel(int channel)
    {
        if (channel is < 0 or > 63)
            throw new ArgumentOutOfRangeException(nameof(channel), "Select channel 0–63.");
    }

    private static bool IsPayload(string value) =>
        value.Length is > 0 and <= 2 * MaxPayloadBytes && value.Length % 2 == 0 && value.All(char.IsAsciiHexDigit);

    private static bool Number(string value, int max, out int number) =>
        int.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out number) && number <= max;

    private static bool Counter(string value, out long number) =>
        long.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out number) && number <= uint.MaxValue;

    private static bool Signal(string value, out int number) =>
        int.TryParse(value, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out number) &&
        (number == short.MinValue || number is >= -134 and <= 0);

    public static bool TryParseScan(string line, out ScanSample sample)
    {
        sample = default;
        if (line is null || !line.StartsWith("SCAN ", StringComparison.Ordinal)) return false;
        string[] fields = line.Split(' ');
        if (fields.Length != 6 || !Counter(fields[1], out long sweep) ||
            !Number(fields[2], 1, out int radio) || !Number(fields[3], 63, out int channel) ||
            !Signal(fields[4], out int current) || !Signal(fields[5], out int peak)) return false;
        sample = new(sweep, radio, channel, current == short.MinValue ? null : current,
                     peak == short.MinValue ? null : peak);
        return true;
    }

    public static bool TryParsePacket(string line, out ReceivedPacket packet)
    {
        packet = default;
        if (line is null || !line.StartsWith("RX ", StringComparison.Ordinal)) return false;
        string[] fields = line.Split(' ');
        if (fields.Length != 5 || !Number(fields[1], 1, out int radio) || !Number(fields[2], 63, out int channel) ||
            !Signal(fields[3], out int rssi) || rssi == short.MinValue || !IsPayload(fields[4])) return false;
        packet = new(radio, channel, rssi, fields[4].ToUpperInvariant());
        return true;
    }

    public static bool TryParseStatus(string line, out DeviceStatus status)
    {
        status = default;
        if (line is null || !line.StartsWith("R0=", StringComparison.Ordinal)) return false;
        var fields = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (string field in line.Split(' '))
        {
            int split = field.IndexOf('=');
            if (split <= 0 || !fields.TryAdd(field[..split], field[(split + 1)..])) return false;
        }
        string Get(string key) => fields.GetValueOrDefault(key, "");
        var p0 = Get("P0").Split('/');
        var p1 = Get("P1").Split('/');
        if (!Number(Get("R0"), 1, out int radio0) || !Number(Get("R1"), 1, out int radio1) ||
            Get("MODE") is not ("IDLE" or "SCAN" or "RX" or "TX") ||
            !Counter(Get("TX"), out long tx) || !Counter(Get("RX"), out long rx) ||
            !Counter(Get("DROP"), out long dropped) || !Number(Get("SD"), 1, out int sd) ||
            !Number(Get("LOG"), 1, out int log) || !Counter(Get("MISSED"), out long missed) ||
            p0.Length != 2 || !Number(p0[0], 63, out int fixed0) || p0[1].Length != 4 || !p0[1].All(char.IsAsciiHexDigit) ||
            p1.Length != 2 || !Number(p1[0], 63, out int fixed1) || p1[1].Length != 4 || !p1[1].All(char.IsAsciiHexDigit))
            return false;
        status = new(radio0 == 1, radio1 == 1, Get("MODE"), tx, rx, dropped, sd == 1, log == 1,
                     missed, fixed0, p0[1].ToUpperInvariant(), fixed1, p1[1].ToUpperInvariant());
        return true;
    }
}
