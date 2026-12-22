using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using System.Text;
using GemMirroring.Core.Output;

namespace GemMirroring.Networking;

/// <summary>
/// Local HTTP server on http://127.0.0.1:18080/ and /stream.mjpg for OBS Browser Source / Media Source.
/// Eliminates dual-GPU Window Capture black screens without requiring elevated URL ACL registration.
/// </summary>
public sealed class HttpMjpegServer : IVideoOutputSink
{
    private readonly Func<ReadOnlyMemory<byte>, int, int, int, byte[]?> _bgraToJpeg;
    private readonly ConcurrentDictionary<Guid, StreamClient> _clients = new();
    private TcpListener? _listener;
    private CancellationTokenSource? _cts;
    private Task? _acceptTask;
    private long _lastPublishTicks;

    public string Name => "OBS Local HTTP MJPEG (:18080)";
    public bool IsActive { get; private set; }
    public string BaseUrl => $"http://127.0.0.1:{McstPorts.HttpMjpegPort}/";
    public string StreamUrl => $"http://127.0.0.1:{McstPorts.HttpMjpegPort}/stream.mjpg";

    public HttpMjpegServer(Func<ReadOnlyMemory<byte>, int, int, int, byte[]?> bgraToJpeg)
    {
        _bgraToJpeg = bgraToJpeg;
    }

    public void Start()
    {
        if (IsActive)
        {
            return;
        }

        _cts = new CancellationTokenSource();
        _listener = new TcpListener(IPAddress.Loopback, McstPorts.HttpMjpegPort);
        _listener.Server.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
        _listener.Start();
        IsActive = true;
        _acceptTask = Task.Run(() => AcceptLoopAsync(_cts.Token));
    }

    public ValueTask PublishBgraFrameAsync(
        ReadOnlyMemory<byte> bgraBytes,
        int width,
        int height,
        int stride,
        ulong timestampMs,
        CancellationToken cancellationToken = default)
    {
        if (!IsActive || _clients.IsEmpty)
        {
            return ValueTask.CompletedTask;
        }

        // Cap MJPEG encode rate at ~60 fps for OBS Browser Source smoothness
        long now = Environment.TickCount64;
        if (now - Interlocked.Read(ref _lastPublishTicks) < 15)
        {
            return ValueTask.CompletedTask;
        }
        Interlocked.Exchange(ref _lastPublishTicks, now);

        byte[]? jpeg = _bgraToJpeg(bgraBytes, width, height, stride);
        if (jpeg is null || jpeg.Length == 0)
        {
            return ValueTask.CompletedTask;
        }

        foreach (var client in _clients.Values)
        {
            client.TryEnqueue(jpeg);
        }

        return ValueTask.CompletedTask;
    }

    private async Task AcceptLoopAsync(CancellationToken ct)
    {
        if (_listener is null)
        {
            return;
        }

        while (!ct.IsCancellationRequested)
        {
            try
            {
                TcpClient client = await _listener.AcceptTcpClientAsync(ct).ConfigureAwait(false);
                _ = Task.Run(() => HandleClientAsync(client, ct), ct);
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                break;
            }
            catch
            {
                await Task.Delay(100, ct).ConfigureAwait(false);
            }
        }
    }

    private async Task HandleClientAsync(TcpClient client, CancellationToken ct)
    {
        client.NoDelay = true;
        using var clientScope = client;
        NetworkStream stream = client.GetStream();
        var requestBuf = new byte[4096];
        int read = await stream.ReadAsync(requestBuf, ct).ConfigureAwait(false);
        if (read <= 0)
        {
            return;
        }

        string req = Encoding.ASCII.GetString(requestBuf, 0, read);
        string firstLine = req.Split("\r\n", 2)[0];

        if (firstLine.Contains("/stream.mjpg", StringComparison.OrdinalIgnoreCase))
        {
            byte[] header = Encoding.ASCII.GetBytes(
                "HTTP/1.1 200 OK\r\n" +
                "Cache-Control: no-store, no-cache, must-revalidate\r\n" +
                "Pragma: no-cache\r\n" +
                "Connection: close\r\n" +
                "Content-Type: multipart/x-mixed-replace; boundary=mcstframe\r\n\r\n");
            await stream.WriteAsync(header, ct).ConfigureAwait(false);

            var id = Guid.NewGuid();
            var mjpegClient = new StreamClient();
            _clients[id] = mjpegClient;

            try
            {
                await mjpegClient.WriteLoopAsync(stream, ct).ConfigureAwait(false);
            }
            finally
            {
                _clients.TryRemove(id, out _);
            }
        }
        else
        {
            const string html =
                "<!doctype html><html><head><meta charset='utf-8'><title>GemMirroring OBS Feed</title>" +
                "<style>html,body{margin:0;padding:0;width:100%;height:100%;background:transparent;overflow:hidden;}" +
                "img{width:100vw;height:100vh;object-fit:contain;display:block;}</style></head>" +
                "<body><img src='/stream.mjpg' alt='GemMirroring Feed'/></body></html>";
            byte[] body = Encoding.UTF8.GetBytes(html);
            byte[] resp = Encoding.ASCII.GetBytes(
                $"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: {body.Length}\r\nConnection: close\r\n\r\n");
            await stream.WriteAsync(resp, ct).ConfigureAwait(false);
            await stream.WriteAsync(body, ct).ConfigureAwait(false);
        }
    }

    public async ValueTask DisposeAsync()
    {
        IsActive = false;
        if (_cts is not null)
        {
            await _cts.CancelAsync().ConfigureAwait(false);
        }
        try { _listener?.Stop(); } catch { }
        if (_acceptTask is not null)
        {
            try { await _acceptTask.ConfigureAwait(false); } catch { }
        }
        _clients.Clear();
        _cts?.Dispose();
    }

    private sealed class StreamClient
    {
        private byte[]? _latestFrame;
        private readonly SemaphoreSlim _signal = new(0, 1);

        public void TryEnqueue(byte[] jpeg)
        {
            Volatile.Write(ref _latestFrame, jpeg);
            if (_signal.CurrentCount == 0)
            {
                try { _signal.Release(); } catch (SemaphoreFullException) { }
            }
        }

        public async Task WriteLoopAsync(NetworkStream stream, CancellationToken ct)
        {
            while (!ct.IsCancellationRequested)
            {
                await _signal.WaitAsync(ct).ConfigureAwait(false);
                byte[]? frame = Interlocked.Exchange(ref _latestFrame, null);
                if (frame is null)
                {
                    continue;
                }

                byte[] partHeader = Encoding.ASCII.GetBytes(
                    $"--mcstframe\r\nContent-Type: image/jpeg\r\nContent-Length: {frame.Length}\r\n\r\n");
                await stream.WriteAsync(partHeader, ct).ConfigureAwait(false);
                await stream.WriteAsync(frame, ct).ConfigureAwait(false);
                await stream.WriteAsync("\r\n"u8.ToArray(), ct).ConfigureAwait(false);
            }
        }
    }
}
