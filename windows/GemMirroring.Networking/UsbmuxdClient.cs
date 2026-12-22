using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Net.Sockets;
using System.Text;
using System.Xml.Linq;

namespace GemMirroring.Networking;

/// <summary>
/// Pure-managed usbmuxd plist protocol helper and auto-retrying USB tunnel client (127.0.0.1:27015 -> iPhone :55555).
/// Works with the official Windows Apple Devices app / Apple Mobile Device Service.
/// </summary>
public static class UsbmuxdProtocol
{
    public const int HeaderBytes = 16;
    public const uint ProtocolVersionPlist = 1;
    public const uint MessagePlist = 8;

    public static ushort HostToNetworkPort(ushort port) =>
        (ushort)(((port & 0xFF) << 8) | ((port >> 8) & 0xFF));

    public static byte[] BuildPlistPacket(uint tag, string xmlPlist)
    {
        byte[] body = Encoding.UTF8.GetBytes(xmlPlist);
        var packet = new byte[HeaderBytes + body.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(packet.AsSpan(0, 4), (uint)packet.Length);
        BinaryPrimitives.WriteUInt32LittleEndian(packet.AsSpan(4, 4), ProtocolVersionPlist);
        BinaryPrimitives.WriteUInt32LittleEndian(packet.AsSpan(8, 4), MessagePlist);
        BinaryPrimitives.WriteUInt32LittleEndian(packet.AsSpan(12, 4), tag);
        body.CopyTo(packet.AsSpan(HeaderBytes));
        return packet;
    }

    public static string BuildListenPlist() =>
        """
        <?xml version="1.0" encoding="UTF-8"?>
        <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
        <plist version="1.0">
        <dict>
            <key>MessageType</key>
            <string>Listen</string>
            <key>ClientVersionString</key>
            <string>GemMirroring-2.0</string>
            <key>ProgName</key>
            <string>GemMirroring</string>
        </dict>
        </plist>
        """;

    public static string BuildConnectPlist(int deviceId, ushort devicePort) =>
        $"""
        <?xml version="1.0" encoding="UTF-8"?>
        <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
        <plist version="1.0">
        <dict>
            <key>MessageType</key>
            <string>Connect</string>
            <key>DeviceID</key>
            <integer>{deviceId}</integer>
            <key>PortNumber</key>
            <integer>{HostToNetworkPort(devicePort)}</integer>
            <key>ClientVersionString</key>
            <string>GemMirroring-2.0</string>
            <key>ProgName</key>
            <string>GemMirroring</string>
        </dict>
        </plist>
        """;

    public static Dictionary<string, string> ParsePlistDict(string xml)
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var doc = XDocument.Parse(xml);
        var rootDict = doc.Root?.Element("dict");
        if (rootDict is null)
        {
            return result;
        }

        ParseDictElement(rootDict, result, prefix: "");
        return result;
    }

    private static void ParseDictElement(XElement dict, Dictionary<string, string> output, string prefix)
    {
        var children = dict.Elements().ToList();
        for (int i = 0; i + 1 < children.Count; i += 2)
        {
            if (children[i].Name.LocalName != "key")
            {
                continue;
            }

            string key = prefix + children[i].Value;
            var valEl = children[i + 1];
            if (valEl.Name.LocalName == "dict")
            {
                ParseDictElement(valEl, output, key + ".");
            }
            else
            {
                output[key] = valEl.Value;
            }
        }
    }

    public static async Task<(uint Tag, string Xml)> ReadPlistPacketAsync(NetworkStream stream, CancellationToken ct)
    {
        var header = new byte[HeaderBytes];
        await ReadExactAsync(stream, header, ct).ConfigureAwait(false);
        uint totalLen = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(0, 4));
        uint tag = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(12, 4));
        if (totalLen < HeaderBytes || totalLen > 1024 * 1024)
        {
            throw new InvalidDataException($"Invalid usbmuxd packet length: {totalLen}");
        }

        int bodyLen = (int)(totalLen - HeaderBytes);
        var body = new byte[bodyLen];
        if (bodyLen > 0)
        {
            await ReadExactAsync(stream, body, ct).ConfigureAwait(false);
        }

        return (tag, Encoding.UTF8.GetString(body));
    }

    private static async Task ReadExactAsync(NetworkStream stream, byte[] buffer, CancellationToken ct)
    {
        int offset = 0;
        while (offset < buffer.Length)
        {
            int read = await stream.ReadAsync(buffer.AsMemory(offset), ct).ConfigureAwait(false);
            if (read <= 0)
            {
                throw new EndOfStreamException("usbmuxd closed the socket.");
            }
            offset += read;
        }
    }
}

public sealed class UsbmuxdWatcher : IAsyncDisposable
{
    private readonly ConcurrentDictionary<int, UsbmuxdDeviceInfo> _attached = new();
    private readonly ConcurrentDictionary<int, byte> _activeTunnels = new();
    private int _tagCounter = 1;
    private CancellationTokenSource? _cts;
    private Task? _loopTask;

    public event Action<UsbmuxdServiceState, string>? StatusChanged;
    public event Action<TcpClient, UsbmuxdDeviceInfo>? UsbTunnelConnected;

    public IReadOnlyCollection<UsbmuxdDeviceInfo> AttachedDevices => _attached.Values.ToArray();

    public void Start()
    {
        if (_loopTask is not null)
        {
            return;
        }

        _cts = new CancellationTokenSource();
        _loopTask = Task.Run(() => RunWatchLoopAsync(_cts.Token));
    }

    public void MarkTunnelClosed(int deviceId) => _activeTunnels.TryRemove(deviceId, out _);

    private async Task RunWatchLoopAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            try
            {
                using var listenClient = new TcpClient { NoDelay = true };
                await listenClient.ConnectAsync(McstPorts.UsbmuxdHost, McstPorts.UsbmuxdPort, ct).ConfigureAwait(false);
                using NetworkStream stream = listenClient.GetStream();

                uint tag = (uint)Interlocked.Increment(ref _tagCounter);
                byte[] listenPacket = UsbmuxdProtocol.BuildPlistPacket(tag, UsbmuxdProtocol.BuildListenPlist());
                await stream.WriteAsync(listenPacket, ct).ConfigureAwait(false);

                StatusChanged?.Invoke(
                    UsbmuxdServiceState.ListeningNoDevices,
                    "Apple Mobile Device Service (usbmuxd) ready on 127.0.0.1:27015. Connect iPhone via USB.");

                using var probeTimer = new PeriodicTimer(TimeSpan.FromMilliseconds(1200));
                var readTask = UsbmuxdProtocol.ReadPlistPacketAsync(stream, ct);
                var tickTask = probeTimer.WaitForNextTickAsync(ct).AsTask();

                while (!ct.IsCancellationRequested)
                {
                    var completed = await Task.WhenAny(readTask, tickTask).ConfigureAwait(false);
                    if (completed == readTask)
                    {
                        var (_, xml) = await readTask.ConfigureAwait(false);
                        HandleListenEvent(xml, ct);
                        readTask = UsbmuxdProtocol.ReadPlistPacketAsync(stream, ct);
                    }
                    else
                    {
                        await tickTask.ConfigureAwait(false);
                        TryConnectAttachedDevices(ct);
                        tickTask = probeTimer.WaitForNextTickAsync(ct).AsTask();
                    }
                }
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                break;
            }
            catch (SocketException)
            {
                _attached.Clear();
                StatusChanged?.Invoke(
                    UsbmuxdServiceState.NotRunning,
                    "Apple Mobile Device Service (usbmuxd) is not listening on 127.0.0.1:27015. Install/open the official Apple Devices app on Windows for USB mirroring.");
                await Task.Delay(2000, ct).ConfigureAwait(false);
            }
            catch (Exception ex)
            {
                _attached.Clear();
                StatusChanged?.Invoke(
                    UsbmuxdServiceState.NotRunning,
                    $"usbmuxd USB watcher reconnecting ({ex.Message}). Ensure Apple Devices is installed and iPhone is unlocked/trusted.");
                await Task.Delay(1500, ct).ConfigureAwait(false);
            }
        }
    }

    private void HandleListenEvent(string xml, CancellationToken ct)
    {
        var dict = UsbmuxdProtocol.ParsePlistDict(xml);
        if (!dict.TryGetValue("MessageType", out string? msgType))
        {
            return;
        }

        if (string.Equals(msgType, "Attached", StringComparison.OrdinalIgnoreCase) &&
            dict.TryGetValue("DeviceID", out string? idStr) &&
            int.TryParse(idStr, out int deviceId))
        {
            string connType = dict.GetValueOrDefault("Properties.ConnectionType", "USB");
            if (!string.Equals(connType, "USB", StringComparison.OrdinalIgnoreCase))
            {
                return;
            }

            string serial = dict.GetValueOrDefault("Properties.SerialNumber", $"device-{deviceId}");
            var info = new UsbmuxdDeviceInfo(deviceId, serial, connType);
            _attached[deviceId] = info;
            StatusChanged?.Invoke(
                UsbmuxdServiceState.DevicesAttached,
                $"USB iPhone detected ({serial}). Waiting for Gem Mirroring app on port {McstPorts.UsbDeviceTcpPort}…");
            TryConnectDevice(info, ct);
        }
        else if (string.Equals(msgType, "Detached", StringComparison.OrdinalIgnoreCase) &&
                 dict.TryGetValue("DeviceID", out string? detIdStr) &&
                 int.TryParse(detIdStr, out int detachedId))
        {
            _attached.TryRemove(detachedId, out _);
            _activeTunnels.TryRemove(detachedId, out _);
            StatusChanged?.Invoke(
                _attached.IsEmpty ? UsbmuxdServiceState.ListeningNoDevices : UsbmuxdServiceState.DevicesAttached,
                _attached.IsEmpty
                    ? "USB iPhone unplugged. Waiting for reconnect or Wi-Fi failover."
                    : $"USB iPhone #{detachedId} unplugged.");
        }
    }

    private void TryConnectAttachedDevices(CancellationToken ct)
    {
        foreach (var device in _attached.Values)
        {
            TryConnectDevice(device, ct);
        }
    }

    private void TryConnectDevice(UsbmuxdDeviceInfo info, CancellationToken ct)
    {
        if (!_activeTunnels.TryAdd(info.DeviceId, 1))
        {
            return;
        }

        _ = Task.Run(async () =>
        {
            TcpClient? tunnel = null;
            try
            {
                tunnel = new TcpClient { NoDelay = true };
                await tunnel.ConnectAsync(McstPorts.UsbmuxdHost, McstPorts.UsbmuxdPort, ct).ConfigureAwait(false);
                NetworkStream stream = tunnel.GetStream();

                uint tag = (uint)Interlocked.Increment(ref _tagCounter);
                byte[] connectPacket = UsbmuxdProtocol.BuildPlistPacket(
                    tag,
                    UsbmuxdProtocol.BuildConnectPlist(info.DeviceId, McstPorts.UsbDeviceTcpPort));
                await stream.WriteAsync(connectPacket, ct).ConfigureAwait(false);

                var (_, replyXml) = await UsbmuxdProtocol.ReadPlistPacketAsync(stream, ct).ConfigureAwait(false);
                var reply = UsbmuxdProtocol.ParsePlistDict(replyXml);
                if (!reply.TryGetValue("Number", out string? numberStr) || numberStr != "0")
                {
                    tunnel.Dispose();
                    _activeTunnels.TryRemove(info.DeviceId, out _);
                    return;
                }

                StatusChanged?.Invoke(
                    UsbmuxdServiceState.Connected,
                    $"USB usbmuxd connected to {info.SerialNumber} on device port {McstPorts.UsbDeviceTcpPort}.");
                UsbTunnelConnected?.Invoke(tunnel, info);
            }
            catch
            {
                tunnel?.Dispose();
                _activeTunnels.TryRemove(info.DeviceId, out _);
            }
        }, ct);
    }

    public async ValueTask DisposeAsync()
    {
        if (_cts is not null)
        {
            await _cts.CancelAsync().ConfigureAwait(false);
            if (_loopTask is not null)
            {
                try { await _loopTask.ConfigureAwait(false); } catch { }
            }
            _cts.Dispose();
        }
    }
}
