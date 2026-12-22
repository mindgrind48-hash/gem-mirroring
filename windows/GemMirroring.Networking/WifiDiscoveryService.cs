using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;

namespace GemMirroring.Networking;

public sealed class WifiDiscoveryService : IAsyncDisposable
{
    private UdpClient? _udp;
    private CancellationTokenSource? _cts;
    private Task? _listenTask;
    private Task? _broadcastTask;

    public static IReadOnlyList<string> GetLocalIpv4Addresses()
    {
        var addresses = new List<string>();
        foreach (NetworkInterface ni in NetworkInterface.GetAllNetworkInterfaces())
        {
            if (ni.OperationalStatus != OperationalStatus.Up ||
                ni.NetworkInterfaceType == NetworkInterfaceType.Loopback)
            {
                continue;
            }

            foreach (UnicastIPAddressInformation ip in ni.GetIPProperties().UnicastAddresses)
            {
                if (ip.Address.AddressFamily == AddressFamily.InterNetwork &&
                    !IPAddress.IsLoopback(ip.Address))
                {
                    addresses.Add(ip.Address.ToString());
                }
            }
        }

        return addresses.Distinct().ToArray();
    }

    public static string BuildQrPairingUri(string? preferredIp = null)
    {
        string ip = preferredIp ?? GetLocalIpv4Addresses().FirstOrDefault() ?? "127.0.0.1";
        string host = Uri.EscapeDataString(Environment.MachineName);
        return $"gemmirror://pair?ip={ip}&port={McstPorts.WifiHostTcpPort}&udp={McstPorts.UdpDiscoveryPort}&host={host}";
    }

    public void Start()
    {
        if (_listenTask is not null)
        {
            return;
        }

        _cts = new CancellationTokenSource();
        _udp = new UdpClient();
        _udp.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
        _udp.Client.Bind(new IPEndPoint(IPAddress.Any, McstPorts.UdpDiscoveryPort));
        _udp.EnableBroadcast = true;

        _listenTask = Task.Run(() => ListenLoopAsync(_cts.Token));
        _broadcastTask = Task.Run(() => BeaconLoopAsync(_cts.Token));
    }

    private async Task ListenLoopAsync(CancellationToken ct)
    {
        if (_udp is null)
        {
            return;
        }

        while (!ct.IsCancellationRequested)
        {
            try
            {
                UdpReceiveResult result = await _udp.ReceiveAsync(ct).ConfigureAwait(false);
                string text = Encoding.UTF8.GetString(result.Buffer);
                if (text.Contains("GEM_DISCOVER", StringComparison.Ordinal))
                {
                    byte[] reply = BuildBeaconPayload();
                    await _udp.SendAsync(reply, result.RemoteEndPoint, ct).ConfigureAwait(false);
                }
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                break;
            }
            catch
            {
                await Task.Delay(250, ct).ConfigureAwait(false);
            }
        }
    }

    private async Task BeaconLoopAsync(CancellationToken ct)
    {
        if (_udp is null)
        {
            return;
        }

        var broadcastEndPoint = new IPEndPoint(IPAddress.Broadcast, McstPorts.UdpDiscoveryPort);
        while (!ct.IsCancellationRequested)
        {
            try
            {
                byte[] beacon = BuildBeaconPayload();
                await _udp.SendAsync(beacon, broadcastEndPoint, ct).ConfigureAwait(false);
            }
            catch
            {
                // Ignore transient interface errors on broadcast
            }

            await Task.Delay(1500, ct).ConfigureAwait(false);
        }
    }

    private static byte[] BuildBeaconPayload()
    {
        var payload = new
        {
            magic = "MCST_PC",
            host = Environment.MachineName,
            tcp_port = McstPorts.WifiHostTcpPort,
            ips = GetLocalIpv4Addresses()
        };
        return JsonSerializer.SerializeToUtf8Bytes(payload);
    }

    public async ValueTask DisposeAsync()
    {
        if (_cts is not null)
        {
            await _cts.CancelAsync().ConfigureAwait(false);
        }
        _udp?.Dispose();
        if (_listenTask is not null)
        {
            try { await _listenTask.ConfigureAwait(false); } catch { }
        }
        if (_broadcastTask is not null)
        {
            try { await _broadcastTask.ConfigureAwait(false); } catch { }
        }
        _cts?.Dispose();
    }
}
