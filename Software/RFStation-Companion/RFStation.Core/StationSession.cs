using System.IO.Ports;
using System.Text;

namespace RFStation.Core;

internal interface IStationPort : IDisposable
{
    void Open(string name);
    int Read(byte[] buffer);
    void Write(string command);
}

internal sealed class StationPort : IStationPort
{
    private readonly SerialPort port = new()
    {
        BaudRate = 230400, DtrEnable = true, RtsEnable = true, NewLine = "\n",
        ReadTimeout = 40, WriteTimeout = 1000
    };

    public void Open(string name)
    {
        port.PortName = name;
        port.Open();
        // Ignore stale bytes. The USB control screen repeats its greeting every 500 ms.
        port.DiscardInBuffer();
    }

    public int Read(byte[] buffer) => port.Read(buffer, 0, buffer.Length);
    public void Write(string command) => port.WriteLine(command);
    public void Dispose() => port.Dispose();
}

/// <summary>
/// One USB control connection. All port operations and events run on a dedicated
/// worker. UI handlers should post work to their dispatcher and return promptly.
/// </summary>
public sealed class StationSession : IAsyncDisposable
{
    private sealed class Request(string command)
    {
        public string Command { get; } = command;
        public TaskCompletionSource<string> Response { get; } =
            new(TaskCreationOptions.RunContinuationsAsynchronously);
        public bool Written { get; set; }
        public bool TxAccepted { get; set; }
    }

    private readonly IStationPort port;
    private readonly TimeSpan timeout;
    private readonly TaskCompletionSource ready = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private readonly SemaphoreSlim commands = new(1, 1);
    private readonly object gate = new();
    private Task? worker;
    private volatile Request? pending;
    private volatile bool connected;
    private volatile bool closing;
    private string? disconnectReason;

    public StationSession() : this(new StationPort(), TimeSpan.FromSeconds(3)) { }

    internal StationSession(IStationPort port, TimeSpan timeout)
    {
        this.port = port;
        this.timeout = timeout;
    }

    public bool IsConnected => connected;
    public event Action<string>? LineReceived;
    public event Action<string>? Disconnected;

    public static string[] GetPorts()
    {
        IEnumerable<string> ports = SerialPort.GetPortNames();
        if (OperatingSystem.IsMacOS())
            ports = ports.Concat(Directory.EnumerateFiles("/dev", "cu.usb*"));
        return ports.Distinct().Order(StringComparer.OrdinalIgnoreCase).ToArray();
    }

    public async Task ConnectAsync(string port, CancellationToken ct = default)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(port);
        ct.ThrowIfCancellationRequested();
        lock (gate)
        {
            ObjectDisposedException.ThrowIf(closing, this);
            if (worker != null) throw new InvalidOperationException("Create a new session to reconnect.");
            worker = Task.Factory.StartNew(() => Run(port), CancellationToken.None,
                TaskCreationOptions.LongRunning, TaskScheduler.Default);
        }
        try
        {
            await ready.Task.WaitAsync(timeout, ct).ConfigureAwait(false);
        }
        catch (TimeoutException)
        {
            Shutdown(null);
            throw new TimeoutException("No RFStation greeting. Select USB control on the device and reconnect.");
        }
        catch
        {
            Shutdown(null);
            throw;
        }
    }

    public async Task<string> CommandAsync(string command, CancellationToken ct = default)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(command);
        if (command.Length >= 160 || command.Any(c => c is < ' ' or > '~') ||
            command.Split(' ', 2)[0] is not ("RX" or "TX" or "SCAN" or "LOG" or "PROFILE" or "FREQ"
                or Protocol.Stop or Protocol.Status or Protocol.Help))
            throw new ArgumentException("Expected one ASCII RFStation command.", nameof(command));

        await commands.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            var request = new Request(command);
            lock (gate)
            {
                if (!connected) throw new InvalidOperationException("Connect to USB control first.");
                ct.ThrowIfCancellationRequested();
                pending = request;
            }
            try
            {
                return await request.Response.Task.WaitAsync(timeout, ct).ConfigureAwait(false);
            }
            catch (Exception error) when (error is TimeoutException or OperationCanceledException)
            {
                // Replies have no sequence number. A late OK could acknowledge the
                // wrong request, so never retry a timed-out command on this session.
                Shutdown(error);
                throw;
            }
            finally
            {
                pending = null;
            }
        }
        finally
        {
            commands.Release();
        }
    }

    private void Run(string name)
    {
        try
        {
            port.Open(name);
            var bytes = new byte[512];
            var line = new StringBuilder();
            while (!closing)
            {
                if (pending is { Written: false } request && !closing)
                {
                    port.Write(request.Command);
                    request.Written = true;
                }
                int count;
                try { count = port.Read(bytes); }
                catch (TimeoutException) { continue; }
                if (count == 0) throw new IOException("The serial port closed.");
                for (int i = 0; i < count && !closing; i++)
                {
                    var c = (char)bytes[i];
                    if (c is '\r' or '\n')
                    {
                        if (line.Length == 0) continue;
                        OnLine(line.ToString());
                        line.Clear();
                    }
                    else if (c is < ' ' or > '~' || line.Length >= 512)
                    {
                        throw new InvalidDataException("Invalid serial data. Select USB control and reconnect.");
                    }
                    else line.Append(c);
                }
            }
        }
        catch (Exception error)
        {
            Shutdown(error);
        }
        finally
        {
            try { port.Dispose(); }
            catch (IOException) { /* Unplugging can invalidate the native handle. */ }
            if (disconnectReason != null) Disconnected?.Invoke(disconnectReason);
        }
    }

    private void OnLine(string line)
    {
        if (line == "RFSTATION EXIT") throw new IOException("RFStation left USB control.");
        if (!connected)
        {
            if (line != Protocol.Greeting)
                throw new InvalidDataException("Expected RFSTATION READY. Choose USB control before connecting.");
            lock (gate)
            {
                if (closing) return;
                connected = true;
                ready.TrySetResult();
            }
        }
        else if (pending is { Written: true } request)
        {
            if (line.StartsWith("ERR ", StringComparison.Ordinal))
                request.Response.TrySetException(new InvalidOperationException(line));
            else if (request.Command.StartsWith("TX ", StringComparison.Ordinal))
            {
                if (line == "OK TX") request.TxAccepted = true;
                if (line == "SENT" && request.TxAccepted) request.Response.TrySetResult(line);
            }
            else if (request.Command switch
            {
                Protocol.Status => Protocol.TryParseStatus(line, out _),
                Protocol.Help => line.StartsWith("Radio 0=", StringComparison.Ordinal),
                _ => line == "OK"
            }) request.Response.TrySetResult(line);
        }
        LineReceived?.Invoke(line);
    }

    private void Shutdown(Exception? failure)
    {
        lock (gate)
        {
            if (closing) return;
            if (connected && failure != null) disconnectReason = failure.Message;
            connected = false;
            closing = true;
            if (worker == null)
            {
                port.Dispose();
                return;
            }
            if (failure != null)
            {
                ready.TrySetException(failure);
                pending?.Response.TrySetException(failure);
            }
            else
            {
                ready.TrySetCanceled();
                pending?.Response.TrySetCanceled();
            }
        }
    }

    public async ValueTask DisposeAsync()
    {
        Shutdown(null);
        if (worker != null) await worker.ConfigureAwait(false);
    }
}
