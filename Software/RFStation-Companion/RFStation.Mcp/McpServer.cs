using System.Text;
using System.Text.Json;
using RFStation.Core;

namespace RFStation.Mcp;

internal sealed class McpServer(StationTools tools, TextWriter output)
{
    private static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
    private const string Usage = "Usage: RFStation.Mcp [--port COM6|/dev/ttyACM0|/dev/cu.usbmodem...] [--allow-tx]";
    private const string Latest = "2025-11-25";
    private string? version;
    private bool initialized;
    private object? activeId;
    private CancellationTokenSource? cancellation;
    private Task activeCall = Task.CompletedTask;
    private Task activeResponse = Task.CompletedTask;

    public static Task<int> Main(string[] args) => RunAsync(args, () => new StationSession(), StationSession.GetPorts);

    internal static async Task<int> RunAsync(string[] args, Func<StationSession> create, Func<string[]> listPorts)
    {
        string? port = null;
        bool allowTx = false;
        for (int i = 0; i < args.Length; i++)
        {
            switch (args[i])
            {
                case "--port" when port is null && i + 1 < args.Length && !string.IsNullOrWhiteSpace(args[i + 1])
                    && !args[i + 1].StartsWith('-'):
                    port = args[++i];
                    break;
                case "--allow-tx" when !allowTx:
                    allowTx = true;
                    break;
                default:
                    Console.Error.WriteLine(Usage);
                    return args[i] == "--help" ? 0 : 2;
            }
        }
        if (allowTx && port is null)
        {
            Console.Error.WriteLine("--allow-tx requires an explicit --port.");
            return 2;
        }

        await using var tools = new StationTools(port, allowTx, create, listPorts);
        using var input = new BufferedStream(Console.OpenStandardInput());
        using var output = new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true, NewLine = "\n" };
        await new McpServer(tools, output).ListenAsync(input);
        return 0;
    }

    private async Task ListenAsync(Stream input)
    {
        // Keep reading ping and cancellation messages while the device is busy.
        var line = new byte[65536];
        int length = 0;
        try
        {
            int c;
            while ((c = input.ReadByte()) >= 0)
            {
                if (c != '\n')
                {
                    if (length < line.Length) line[length] = (byte)c;
                    if (length <= line.Length) length++;
                    continue;
                }
                if (length > line.Length) Error(null, -32600, "Message too large.");
                else
                {
                    try { await DispatchAsync(JsonSerializer.Deserialize<JsonElement>(line.AsSpan(0, length))); }
                    catch (Exception e) when (e is JsonException or InvalidOperationException)
                    {
                        Error(null, -32700, "Parse error.");
                    }
                }
                length = 0;
            }
        }
        finally
        {
            cancellation?.Cancel();
            await activeResponse;
            cancellation?.Dispose();
        }
    }

    private static JsonElement Field(JsonElement value, string name) =>
        value.ValueKind == JsonValueKind.Object && value.TryGetProperty(name, out var field) ? field : default;

    private static string? Text(JsonElement value) => value.ValueKind == JsonValueKind.String ? value.GetString() : null;

    private static object? Id(JsonElement id) =>
        id.ValueKind == JsonValueKind.Number && id.TryGetInt64(out long number) ? number : Text(id);

    private static bool UniqueObject(JsonElement value)
    {
        var names = new HashSet<string>();
        return value.ValueKind == JsonValueKind.Object && value.EnumerateObject().All(p => names.Add(p.Name));
    }

    private async Task DispatchAsync(JsonElement request)
    {
        JsonElement idField = Field(request, "id");
        var id = Id(idField);
        if (!UniqueObject(request) || Text(Field(request, "jsonrpc")) != "2.0" ||
            Text(Field(request, "method")) is not string method ||
            (idField.ValueKind != JsonValueKind.Undefined && id is null))
        {
            Error(null, -32600, "Invalid request.");
            return;
        }
        JsonElement param = Field(request, "params");
        if (param.ValueKind != JsonValueKind.Undefined && !UniqueObject(param))
        {
            if (id != null) Error(id, -32602, "Expected an object with distinct parameters.");
            return;
        }
        if (id is null)
        {
            if (method == "notifications/initialized" && version != null) initialized = true;
            if (method == "notifications/cancelled" && !activeCall.IsCompleted && Equals(Id(Field(param, "requestId")), activeId))
                cancellation?.Cancel();
            return;
        }

        switch (method)
        {
            case "ping":
                Reply(id, new { });
                break;
            case "initialize":
                if (version != null || Text(Field(param, "protocolVersion")) is not { Length: > 0 } requested)
                {
                    Error(id, -32602, "Initialize once with a protocolVersion.");
                    return;
                }
                version = requested is "2024-11-05" or "2025-03-26" or "2025-06-18" ? requested : Latest;
                Reply(id, new
                {
                    protocolVersion = version,
                    capabilities = new { tools = new { listChanged = false } },
                    serverInfo = new { name = "rfstation", version = "1.0.0" }
                });
                break;
            case "tools/list" or "tools/call" when !initialized:
                Error(id, -32002, "Initialize the server first.");
                break;
            case "tools/list":
                Reply(id, new { tools = tools.Available });
                break;
            case "tools/call":
                string? name = Text(Field(param, "name"));
                var tool = tools.Available.FirstOrDefault(t => t.Name == name);
                if (tool is null)
                {
                    Error(id, -32602, "Unknown or disabled tool.");
                    return;
                }
                // Never queue hardware actions behind a capture. A cancelled capture may still be stopping.
                if (!activeCall.IsCompleted)
                {
                    ToolError(id, "Station is busy. Wait for the active call or its cleanup to finish.");
                    return;
                }
                await activeResponse;
                cancellation?.Dispose();
                cancellation = new CancellationTokenSource();
                activeId = id;
                var operation = tools.CallAsync(tool, Field(param, "arguments"), cancellation.Token);
                activeCall = operation;
                activeResponse = RespondAsync(id, operation, cancellation.Token);
                break;
            default:
                Error(id, -32601, "Method not found.");
                break;
        }
    }

    private async Task RespondAsync(object id, Task<object> operation, CancellationToken ct)
    {
        try
        {
            object value = await operation;
            if (ct.IsCancellationRequested) return;
            var content = new[] { new { type = "text", text = JsonSerializer.Serialize(value, Json) } };
            if (version is Latest or "2025-06-18")
                Reply(id, new { content, structuredContent = value, isError = false });
            else
                Reply(id, new { content, isError = false });
        }
        catch (Exception) when (ct.IsCancellationRequested) { /* Cancel notifications have no response. */ }
        catch (Exception error) when (error is ArgumentException or IOException or InvalidOperationException
            or UnauthorizedAccessException or TimeoutException or InvalidDataException)
        {
            ToolError(id, error.Message);
        }
        catch (Exception)
        {
            Error(id, -32603, "Internal error.");
        }
    }

    private void ToolError(object id, string text) => Reply(id, new { content = new[] { new { type = "text", text } }, isError = true });
    private void Reply(object id, object result) => Write(new { jsonrpc = "2.0", id, result });
    private void Error(object? id, int code, string message) => Write(new { jsonrpc = "2.0", id, error = new { code, message } });
    private void Write(object message)
    {
        lock (output) output.WriteLine(JsonSerializer.Serialize(message, Json));
    }
}
