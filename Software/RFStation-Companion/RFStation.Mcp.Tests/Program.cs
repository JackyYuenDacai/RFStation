using System.Diagnostics;
using System.IO.Pipes;
using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using RFStation.Core;
using RFStation.Mcp;

if (args is ["--mock-server", ..])
    return await McpServer.RunAsync(args[1..],
        () => new StationSession(new FakePort(), TimeSpan.FromSeconds(5)), () => ["TEST"]);

await Scenario();
await Scenario("--port", "TEST");
await Scenario("--port", "TEST", "--allow-tx");
Console.WriteLine("MCP stdio tests passed (simulated serial port).");
return 0;

static void Check(bool condition, [CallerArgumentExpression(nameof(condition))] string? expression = null)
{
    if (!condition) throw new InvalidOperationException($"Failed: {expression}");
}

static async Task Scenario(params string[] options)
{
    var start = new ProcessStartInfo("dotnet")
    {
        UseShellExecute = false, CreateNoWindow = true,
        RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
        ArgumentList = { typeof(FakePort).Assembly.Location, "--mock-server" }
    };
    foreach (string option in options) start.ArgumentList.Add(option);
    using var child = Process.Start(start)!;
    child.StandardInput.AutoFlush = true;
    var deadline = TimeSpan.FromSeconds(5);
    var trace = new List<string>();
    var listening = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    async Task ReadTrace()
    {
        while (await child.StandardError.ReadLineAsync() is { } line)
        {
            if (!line.StartsWith("TRACE ")) continue;
            trace.Add(line[6..]);
            if (line == "TRACE listening") listening.TrySetResult();
        }
    }

    int nextId = 0;
    Task Send(object message) => child.StandardInput.WriteLineAsync(JsonSerializer.Serialize(message));
    async Task<JsonNode> Read()
    {
        string? line = await child.StandardOutput.ReadLineAsync().WaitAsync(deadline);
        return JsonNode.Parse(line ?? throw new EndOfStreamException("MCP server exited"))!;
    }
    async Task<JsonNode> Request(string method, object? parameters = null)
    {
        int id = ++nextId;
        await Send(new { jsonrpc = "2.0", id, method, @params = parameters ?? new { } });
        var reply = await Read();
        Check((string?)reply["jsonrpc"] == "2.0" && (int?)reply["id"] == id);
        return reply;
    }
    Task<JsonNode> Call(string name, object? arguments = null) =>
        Request("tools/call", new { name, arguments = arguments ?? new { } });
    async Task<JsonNode> Tool(string name, object? arguments = null)
    {
        var reply = await Call(name, arguments);
        if (reply["result"] is not { } result || (bool?)result["isError"] == true)
            throw new InvalidOperationException($"{name} failed: {reply}");
        var content = result["content"]![0]!;
        Check((string?)content["type"] == "text");
        var parsed = JsonNode.Parse(content["text"]!.GetValue<string>())!;
        Check(JsonNode.DeepEquals(parsed, result["structuredContent"]));
        return parsed;
    }

    var reader = ReadTrace();
    try
    {
        const string protocolVersion = "2025-11-25";
        Check((int?)(await Request("tools/list"))["error"]!["code"] == -32002);
        var init = (await Request("initialize", new
        {
            protocolVersion, capabilities = new { }, clientInfo = new { name = "test", version = "1.0" }
        }))["result"]!;
        Check((string?)init["protocolVersion"] == protocolVersion && init["capabilities"]!["tools"] != null);
        Check(init["serverInfo"]!["name"] != null);
        await Send(new { jsonrpc = "2.0", method = "notifications/initialized" });
        Check((await Request("ping"))["result"] is JsonObject);
        await child.StandardInput.WriteLineAsync("{");
        Check((int?)(await Read())["error"]!["code"] == -32700);
        await child.StandardInput.WriteLineAsync(new string('x', 65537));
        Check((int?)(await Read())["error"]!["code"] == -32600);
        await Send(new { jsonrpc = "2.0", method = "ping", id = "ok" });
        Check((string?)(await Read())["id"] == "ok");

        bool allowTx = options.Contains("--allow-tx");
        var tools = (await Request("tools/list"))["result"]!["tools"]!.AsArray()
            .Select(tool => tool!["name"]!.GetValue<string>()).ToHashSet();
        Check(tools.IsSupersetOf(["list_ports", "status", "scan", "receive", "set_frequency", "set_profile", "set_logging", "disconnect"]));
        Check(tools.Contains("transmit") == allowTx);
        Check((string?)(await Tool("list_ports"))["ports"]![0] == "TEST");
        Check((int?)(await Call("unknown"))["error"]!["code"] == -32602);
        Check((bool?)(await Call("scan", new { radio = 0 }))["result"]!["isError"] == true);
        Check((bool?)(await Call("status", new { port = "OTHER" }))["result"]!["isError"] == true);
        Check((bool?)(await Call("set_logging", new { enabled = "true" }))["result"]!["isError"] == true);
        Check((bool?)(await Call("receive", new { radio = 0, channel = 3, timeoutMs = 50, maxFrames = 65 }))
            ["result"]!["isError"] == true);
        foreach (var invalid in new object[]
        {
            new { radio = 2, baseHz = 433_920_000, stepHz = 0 },
            new { radio = 1, baseHz = 169_000_000, stepHz = 0 },
            new { radio = 0, baseHz = 433_920_000, stepHz = 841_000_001 },
            new { radio = 0, baseHz = "433920000", stepHz = 0 }
        })
            Check((bool?)(await Call("set_frequency", invalid))["result"]!["isError"] == true);
        var tx = new { radio = 1, channel = 9, hex = "AAFF" };
        var fixedRadio = new { radio = 1, baseHz = 433_920_000, stepHz = 0 };
        if (!allowTx)
            Check((int?)(await Call("transmit", tx))["error"]!["code"] == -32602);
        if (options.Length == 0)
            Check((bool?)(await Call("status"))["result"]!["isError"] == true);

        if (options.Length > 0 && !allowTx)
        {
            // The fake acknowledges this command but deliberately keeps the old frequency.
            var failed = await Call("set_frequency", new { radio = 0, baseHz = 315_000_000, stepHz = 0 });
            Check((bool?)failed["result"]!["isError"] == true);
            var tuned = await Tool("set_frequency", new { radio = 0, baseHz = 315_075_000, stepHz = 12_500 });
            Check((int?)tuned["radio"] == 0 && (int?)tuned["baseHz"] == 315_075_000 && (int?)tuned["stepHz"] == 12_500);
            Check((string?)(await Tool("set_frequency", fixedRadio))["reply"] == "OK");
            var status = await Tool("status");
            Check((int?)status["f0"]!["baseHz"] == 315_075_000 && (int?)status["f0"]!["stepHz"] == 12_500);
            Check((int?)status["f1"]!["baseHz"] == 433_920_000 && (int?)status["f1"]!["stepHz"] == 0);
            var scan = (await Tool("scan", new { radio = 0, first = 2, last = 3, dwellMs = 5 }))["samples"]!.AsArray();
            Check((int?)scan[0]!["frequencyHz"] == 315_100_000 && (int?)scan[1]!["frequencyHz"] == 315_112_500);
            var rx = await Tool("receive", new { radio = 2, channel = 2, timeoutMs = 3000, maxFrames = 2 });
            var packets = rx["packets"]!.AsArray();
            Check((int?)packets[0]!["frequencyHz"] == 315_100_000 && (int?)packets[1]!["frequencyHz"] == 433_920_000);
        }

        if (allowTx)
        {
            Check((bool?)(await Call("transmit", new { radio = 1, channel = 9, hex = "FF\nTX 1 9 FF" }))
                ["result"]!["isError"] == true);
            var legacy = await Tool("status");
            Check((bool?)legacy["radio0"] == true && (int?)legacy["f0"]!["baseHz"] == 433_000_000 &&
                (int?)legacy["f1"]!["baseHz"] == 915_000_000);
            var scan = (await Tool("scan", new { radio = 0, first = 4, last = 5, dwellMs = 5 }))["samples"]!.AsArray();
            Check(scan.Count == 2 && (int?)scan[0]!["frequencyHz"] == 434_000_000 && (int?)scan[1]!["rssi"] == -74);
            Check((bool?)(await Call("scan", new { radio = 0, first = 0, last = 1, dwellMs = 5 }))
                ["result"]!["isError"] == true);
            var rx = await Tool("receive", new { radio = 2, channel = 9, timeoutMs = 3000, maxFrames = 1 });
            var packets = rx["packets"]!.AsArray();
            Check(packets.Count == 1 && (string?)packets[0]!["hex"] == "FF00" &&
                (int?)packets[0]!["frequencyHz"] == 917_250_000);
            var empty = await Tool("receive", new { radio = 0, channel = 0, timeoutMs = 100, maxFrames = 64 });
            Check(empty["packets"]!.AsArray().Count == 0);
            Check((string?)(await Tool("set_profile", new { radio = 1, fixedLength = 2, syncHex = "B42B" }))["reply"] == "OK");
            Check((string?)(await Tool("set_logging", new { enabled = true }))["reply"] == "OK");
            await Tool("set_frequency", fixedRadio);
            var sent = await Tool("transmit", tx);
            Check((string?)sent["reply"] == "SENT" && (int?)sent["frequencyHz"] == 433_920_000);

            // Wait for the fake to acknowledge RX before canceling the pending capture.
            int requestId = ++nextId;
            await Send(new
            {
                jsonrpc = "2.0", id = requestId, method = "tools/call",
                @params = new { name = "receive", arguments = new { radio = 1, channel = 7, timeoutMs = 30000, maxFrames = 1 } }
            });
            await listening.Task.WaitAsync(deadline);
            Check((await Request("ping"))["result"] is JsonObject);
            Check((bool?)(await Call("transmit", tx))["result"]!["isError"] == true);
            // Hold back STOP's acknowledgement until the server rejects another
            // transmission. A local test pipe avoids racing an arbitrary sleep.
            using var release = new NamedPipeServerStream($"rfstation-test-{child.Id}", PipeDirection.Out);
            var stopping = release.WaitForConnectionAsync();
            await Send(new { jsonrpc = "2.0", method = "notifications/cancelled", @params = new { requestId } });
            await stopping.WaitAsync(deadline);
            var blocked = (await Call("transmit", tx))["result"]!;
            Check((bool?)blocked["isError"] == true &&
                blocked["content"]![0]!["text"]!.GetValue<string>().Contains("busy"));
            Check((await Request("ping"))["result"] is JsonObject);
            release.WriteByte(1);

            // Cancelled requests have no response. Wait for the station to accept
            // a harmless status query before testing an unexpected disconnect.
            using var cleanup = new CancellationTokenSource(deadline);
            while ((bool?)(await Call("status"))["result"]!["isError"] == true)
                await Task.Delay(10, cleanup.Token);
            var lost = (await Call("receive", new { radio = 1, channel = 8, timeoutMs = 3000, maxFrames = 1 }))["result"]!;
            Check((bool?)lost["isError"] == true &&
                (string?)lost["content"]![0]!["text"] == "RFStation left USB control.");
            // Reopening creates a new fake with factory defaults. Never send at the fallback frequency.
            var refused = (await Call("transmit", tx))["result"]!;
            Check((bool?)refused["isError"] == true &&
                refused["content"]![0]!["text"]!.GetValue<string>().Contains("set_frequency"));
            await Tool("set_frequency", fixedRadio);
            Check((int?)(await Tool("transmit", tx))["frequencyHz"] == 433_920_000);
            Check((bool?)(await Tool("disconnect"))["disconnected"] == true);
        }

        child.StandardInput.Close();
        await child.WaitForExitAsync().WaitAsync(deadline);
        await reader;
        Check(child.ExitCode == 0 && await child.StandardOutput.ReadLineAsync() is null);
        if (options.Length == 0) Check(trace.Count == 0);
        else if (!allowTx) Check(trace.SequenceEqual(["OPEN TEST", "FREQ 0 315000000 0", "STATUS",
            "FREQ 0 315075000 12500", "STATUS", "FREQ 1 433920000 0", "STATUS", "STATUS",
            "SCAN 0 2 3 5 0", "STOP", "RX 2 2", "STOP"]));
        else Check(trace.SequenceEqual(["OPEN TEST", "STATUS", "SCAN 0 4 5 5 0", "STOP",
            "SCAN 0 0 1 5 0", "STOP", "RX 2 9", "STOP", "RX 0 0", "STOP", "PROFILE 1 2 B42B", "LOG 1",
            "FREQ 1 433920000 0", "STATUS", "STATUS", "TX 1 9 AAFF",
            "RX 1 7", "listening", "STOP", "STATUS", "RX 1 8",
            "OPEN TEST", "STATUS", "FREQ 1 433920000 0", "STATUS", "STATUS", "TX 1 9 AAFF"]));
    }
    finally
    {
        if (!child.HasExited) child.Kill();
    }
}

sealed class FakePort : IStationPort
{
    private string? reply;
    private bool notify;
    private bool holdStop;
    private string? f0, f1;

    public void Open(string name)
    {
        Console.Error.WriteLine($"TRACE OPEN {name}");
        if (name != "TEST") throw new IOException("Unexpected port");
        reply = "RFSTATION READY";
    }

    public void Write(string command)
    {
        Console.Error.WriteLine($"TRACE {command}");
        notify = command == "RX 1 7";
        if (notify) holdStop = true;
        if (command == "STOP" && holdStop)
        {
            holdStop = false;
            using var release = new NamedPipeClientStream(".", $"rfstation-test-{Environment.ProcessId}", PipeDirection.In);
            release.Connect(3000);
            if (release.ReadByte() != 1) throw new IOException("Test ended before STOP acknowledgement.");
        }
        if (command == "FREQ 0 315075000 12500") f0 = "315075000/12500";
        if (command == "FREQ 1 433920000 0") f1 = "433920000/0";
        reply = command switch
        {
            "STATUS" => "R0=1 R1=1 MODE=IDLE TX=0 RX=0 DROP=0 SD=1 LOG=0 MISSED=0 P0=0/B42B P1=0/B42B" +
                (f0 is null && f1 is null ? "" : $" F0={f0 ?? "433000000/250000"} F1={f1 ?? "915000000/250000"}"),
            "FREQ 0 315000000 0" or "FREQ 0 315075000 12500" or "FREQ 1 433920000 0" => "OK",
            "SCAN 0 2 3 5 0" => "OK\r\nSCAN 0 0 2 -71 -71 315100000\r\nSCAN 0 0 3 -84 -84 315112500",
            "RX 2 2" => "OK\r\nRX 0 2 -65 AB 315100000\r\nRX 1 2 -71 CD 433920000",
            "SCAN 0 4 5 5 0" => "OK\r\nSCAN 0 0 4 -70 -70\r\nSCAN 0 0 5 -74 -74",
            "SCAN 0 0 1 5 0" => "OK\r\nSCAN 0 0 1 -71 -71",
            "RX 2 9" => "OK\r\nRX 1 9 -60 FF00",
            "RX 1 8" => "OK\r\nRFSTATION EXIT",
            "RX 0 0" or "RX 1 7" or "STOP" or "PROFILE 1 2 B42B" or "LOG 1" => "OK",
            "TX 1 9 AAFF" => "OK TX\r\nSENT",
            _ => throw new IOException($"Unexpected command {command}")
        };
    }

    public int Read(byte[] buffer)
    {
        if (reply is { } data)
        {
            reply = null;
            return Encoding.ASCII.GetBytes(data + "\r\n", buffer);
        }
        if (notify) Console.Error.WriteLine("TRACE listening");
        notify = false;
        Thread.Sleep(10);
        throw new TimeoutException();
    }

    public void Dispose() { }
}
