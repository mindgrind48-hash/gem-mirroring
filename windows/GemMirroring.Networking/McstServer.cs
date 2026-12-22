using System.Collections.Concurrent;
using System.Net;
using System.Net.Sockets;
using GemMirroring.Core.Protocol;

namespace GemMirroring.Networking;

public sealed class McstDeviceSession : IAsyncDisposable
{
    private readonly TcpClient _client;
    private readonly NetworkStream _stream;
    private readonly SemaphoreSlim _sendLock = new(1, 1);
    private readonly CancellationTokenSource _cts = new();
    private readonly Action<McstDeviceSession, McstPacket>? _onPacket;
    private readonly Action<McstDeviceSession>? _onDisconnected;
    private readonly UsbmuxdDeviceInfo? _usbInfo;
    private Task? _readLoopTask;

    public string SessionId { get; } = Guid.NewGuid().ToString("N")[..12];
    public TransportKind Transport { get; }
    public string RemoteEndpoint { get; }
    public UsbmuxdDeviceInfo? UsbInfo => _usbInfo;
    public McstTelemetryReport? LastTelemetry { get; private set; }
    public long BytesReceived { get; private set; }
    public DateTimeOffset LastPacketUtc { get; private set; } = DateTimeOffset.UtcNow;

    public McstDeviceSession(
        TcpClient client,
        TransportKind transport,
        UsbmuxdDeviceInfo? usbInfo,
        Action<McstDeviceSession, McstPacket> onPacket,
        Action<McstDeviceSession> onDisconnected)
    {
        _client = client;
        _client.NoDelay = true;
        _stream = client.GetStream();
        Transport = transport;
        _usbInfo = usbInfo;
        RemoteEndpoint = client.Client.RemoteEndPoint?.ToString() ?? (usbInfo?.SerialNumber ?? "USB");
        _onPacket = onPacket;
        _onDisconnected = onDisconnected;
    }

    public void Start()
    {
        _readLoopTask ??= Task.Run(() => ReadLoopAsync(_cts.Token));
    }

    public async Task SendControlAsync<T>(T command, CancellationToken ct = default)
    {
        byte[] json = McstJson.SerializeControl(command);
        byte[] packet = McstPacketHeader.EncodePacket(
            McstPacketType.ControlJson,
            McstPacketFlags.None,
            0,
            0,
            json,
            (ulong)DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());

        await SendRawAsync(packet, ct).ConfigureAwait(false);
    }

    public async Task SendHeartbeatAsync(CancellationToken ct = default)
    {
        byte[] packet = McstPacketHeader.EncodePacket(
            McstPacketType.Heartbeat,
            McstPacketFlags.None,
            0,
            0,
            ReadOnlySpan<byte>.Empty,
            (ulong)DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());

        await SendRawAsync(packet, ct).ConfigureAwait(false);
    }

    private async Task SendRawAsync(byte[] packet, CancellationToken ct)
    {
        await _sendLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            await _stream.WriteAsync(packet, ct).ConfigureAwait(false);
        }
        finally
        {
            _sendLock.Release();
        }
    }

    private async Task ReadLoopAsync(CancellationToken ct)
    {
        var framer = new McstStreamFramer();
        var buffer = new byte[64 * 1024];

        try
        {
            while (!ct.IsCancellationRequested)
            {
                int read = await _stream.ReadAsync(buffer, ct).ConfigureAwait(false);
                if (read <= 0)
                {
                    break;
                }

                BytesReceived += read;
                LastPacketUtc = DateTimeOffset.UtcNow;
                framer.Feed(buffer.AsSpan(0, read));

                while (framer.TryReadNext(out McstPacket packet))
                {
                    if (packet.Header.PacketType == McstPacketType.TelemetryJson)
                    {
                        try
                        {
                            LastTelemetry = McstJson.DeserializeTelemetry(packet.Payload);
                        }
                        catch
                        {
                            // Ignore malformed optional telemetry fields
                        }
                    }

                    _onPacket?.Invoke(this, packet);
                }
            }
        }
        catch
        {
            // Disconnected or protocol error
        }
        finally
        {
            _onDisconnected?.Invoke(this);
        }
    }

    public async ValueTask DisposeAsync()
    {
        await _cts.CancelAsync().ConfigureAwait(false);
        try { _client.Dispose(); } catch { }
        if (_readLoopTask is not null)
        {
            try { await _readLoopTask.ConfigureAwait(false); } catch { }
        }
        _sendLock.Dispose();
        _cts.Dispose();
    }
}

public sealed class McstServer : IAsyncDisposable
{
    private readonly ConcurrentDictionary<string, McstDeviceSession> _sessions = new();
    private readonly UsbmuxdWatcher _usbmuxd = new();
    private readonly WifiDiscoveryService _wifiDiscovery = new();
    private TcpListener? _wifiListener;
    private CancellationTokenSource? _cts;
    private Task? _acceptTask;
    private Task? _heartbeatTask;

    public event Action<McstDeviceSession>? SessionConnected;
    public event Action<McstDeviceSession>? SessionDisconnected;
    public event Action<McstDeviceSession, McstPacket>? PacketReceived;
    public event Action<UsbmuxdServiceState, string>? UsbStatusChanged;

    public IReadOnlyCollection<McstDeviceSession> Sessions => _sessions.Values.ToArray();

    public void Start()
    {
        if (_cts is not null)
        {
            return;
        }

        _cts = new CancellationTokenSource();
        _wifiListener = new TcpListener(IPAddress.Any, McstPorts.WifiHostTcpPort);
        _wifiListener.Server.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
        _wifiListener.Start(backlog: McstPorts.MaxConcurrentSockets);

        _usbmuxd.StatusChanged += (state, msg) => UsbStatusChanged?.Invoke(state, msg);
        _usbmuxd.UsbTunnelConnected += (client, info) => AttachClient(client, TransportKind.UsbUsbmuxd, info);

        _wifiDiscovery.Start();
        _usbmuxd.Start();

        _acceptTask = Task.Run(() => AcceptWifiLoopAsync(_cts.Token));
        _heartbeatTask = Task.Run(() => HeartbeatLoopAsync(_cts.Token));
    }

    private async Task AcceptWifiLoopAsync(CancellationToken ct)
    {
        if (_wifiListener is null)
        {
            return;
        }

        while (!ct.IsCancellationRequested)
        {
            try
            {
                TcpClient client = await _wifiListener.AcceptTcpClientAsync(ct).ConfigureAwait(false);
                if (_sessions.Count >= McstPorts.MaxConcurrentSockets)
                {
                    client.Dispose();
                    continue;
                }

                AttachClient(client, TransportKind.WifiTcp, usbInfo: null);
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                break;
            }
            catch
            {
                await Task.Delay(200, ct).ConfigureAwait(false);
            }
        }
    }

    private void AttachClient(TcpClient client, TransportKind transport, UsbmuxdDeviceInfo? usbInfo)
    {
        var session = new McstDeviceSession(
            client,
            transport,
            usbInfo,
            HandlePacket,
            HandleSessionDisconnected);

        if (_sessions.TryAdd(session.SessionId, session))
        {
            session.Start();
            SessionConnected?.Invoke(session);
        }
        else
        {
            _ = session.DisposeAsync();
        }
    }

    private void HandlePacket(McstDeviceSession session, McstPacket packet)
    {
        // Hybrid failover preference: when a USB session reports telemetry for a deviceId,
        // close any duplicate Wi-Fi session for the same deviceId so the USB link owns the stream.
        if (packet.Header.PacketType == McstPacketType.TelemetryJson &&
            session.Transport == TransportKind.UsbUsbmuxd &&
            session.LastTelemetry is { } telemetry)
        {
            foreach (var other in _sessions.Values)
            {
                if (other.SessionId != session.SessionId &&
                    other.Transport == TransportKind.WifiTcp &&
                    string.Equals(other.LastTelemetry?.DeviceId, telemetry.DeviceId, StringComparison.Ordinal))
                {
                    _ = other.DisposeAsync();
                }
            }
        }

        PacketReceived?.Invoke(session, packet);
    }

    private void HandleSessionDisconnected(McstDeviceSession session)
    {
        if (_sessions.TryRemove(session.SessionId, out _))
        {
            if (session.UsbInfo is { } usb)
            {
                _usbmuxd.MarkTunnelClosed(usb.DeviceId);
            }

            SessionDisconnected?.Invoke(session);
            _ = session.DisposeAsync();
        }
    }

    private async Task HeartbeatLoopAsync(CancellationToken ct)
    {
        using var timer = new PeriodicTimer(TimeSpan.FromSeconds(2));
        while (await timer.WaitForNextTickAsync(ct).ConfigureAwait(false))
        {
            foreach (var session in _sessions.Values)
            {
                try
                {
                    await session.SendHeartbeatAsync(ct).ConfigureAwait(false);
                }
                catch
                {
                    // Read loop handles disconnect
                }
            }
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (_cts is not null)
        {
            await _cts.CancelAsync().ConfigureAwait(false);
        }

        try { _wifiListener?.Stop(); } catch { }
        await _wifiDiscovery.DisposeAsync().ConfigureAwait(false);
        await _usbmuxd.DisposeAsync().ConfigureAwait(false);

        foreach (var session in _sessions.Values)
        {
            await session.DisposeAsync().ConfigureAwait(false);
        }
        _sessions.Clear();

        if (_acceptTask is not null)
        {
            try { await _acceptTask.ConfigureAwait(false); } catch { }
        }
        if (_heartbeatTask is not null)
        {
            try { await _heartbeatTask.ConfigureAwait(false); } catch { }
        }

        _cts?.Dispose();
    }
}
