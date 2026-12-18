using System.Collections.ObjectModel;
using System.Globalization;
using System.Text;

namespace RFStation.Core;

public sealed record PacketRow(DateTimeOffset Timestamp, bool Sent, int Radio, int Channel, int? Rssi, string Hex,
                               int FrequencyHz)
{
    public PacketRow(DateTimeOffset timestamp, bool sent, int radio, int channel, int? rssi, string hex)
        : this(timestamp, sent, radio, channel, rssi, hex, Protocol.FrequencyHz(radio, channel)) { }

    public string Time => Timestamp.ToLocalTime().ToString("HH:mm:ss.fff", CultureInfo.InvariantCulture);
    public string Label => $"{(Sent ? "TX" : "RX")}  R{Radio}";
    public string Frequency => Capture.MHz(FrequencyHz);
    public string Signal => Rssi?.ToString(CultureInfo.InvariantCulture) ?? "—";
}

/// <summary>Bounded desktop history. The owner serializes changes and exports snapshots.</summary>
public sealed class Capture
{
    public const int MaxReadings = 65536;
    public const int MaxPackets = 1000;
    private readonly Queue<ScanSample> readings = new();
    private readonly ObservableCollection<PacketRow> packets = [];
    public ReadOnlyObservableCollection<PacketRow> Packets { get; }
    public int SampleCount => readings.Count;
    public ScanSample? Strongest { get; private set; }

    public Capture() => Packets = new(packets);

    public static string MHz(int hz) => (hz / 1_000_000m).ToString("0.00####", CultureInfo.InvariantCulture);
    public static string MHz(int radio, int channel) => MHz(Protocol.FrequencyHz(radio, channel));

    public void StartScan()
    {
        readings.Clear();
        Strongest = null;
    }

    public void Record(ScanSample sample)
    {
        if (SampleCount == MaxReadings) readings.Dequeue();
        readings.Enqueue(sample);
        if (sample.Rssi is int value && (Strongest?.Rssi is not int best || value > best))
            Strongest = sample;
    }

    public void Record(PacketRow packet)
    {
        if (packets.Count == MaxPackets) packets.RemoveAt(packets.Count - 1);
        packets.Insert(0, packet);
    }

    public void ClearPackets() => packets.Clear();

    // Snapshot before writing, so new events never alter an export in progress.
    public string ScanCsv()
    {
        var csv = new StringBuilder("sweep,radio,channel,frequency_hz,rssi_dbm,peak_dbm\r\n");
        foreach (var s in readings)
            csv.Append(CultureInfo.InvariantCulture, $"{s.Sweep},{s.Radio},{s.Channel},{s.FrequencyHz},{s.Rssi},{s.Peak}\r\n");
        return csv.ToString();
    }

    public string PacketCsv()
    {
        var csv = new StringBuilder("timestamp_utc,direction,radio,channel,frequency_hz,rssi_dbm,payload_hex\r\n");
        for (int i = packets.Count - 1; i >= 0; i--)
        {
            var p = packets[i];
            csv.Append(CultureInfo.InvariantCulture, $"{p.Timestamp.UtcDateTime:O},{(p.Sent ? "TX" : "RX")},{p.Radio},{p.Channel},{p.FrequencyHz},{p.Rssi},{p.Hex}\r\n");
        }
        return csv.ToString();
    }
}
