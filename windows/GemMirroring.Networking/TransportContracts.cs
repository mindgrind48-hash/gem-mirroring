using GemMirroring.Core.Protocol;

namespace GemMirroring.Networking;

public enum TransportKind
{
    UsbTcp,
    WifiTcp,
    WifiUdp
}

public enum TransportState
{
    Disconnected,
    Connecting,
    Connected,
    Degraded,
    Switching
}

/// <summary>
/// Genuine transport abstraction to be implemented by USB usbmuxd and Wi-Fi TLS/UDP engines in Milestone 4.
/// </summary>
public interface IGemmTransport : IAsyncDisposable
{
    TransportKind Kind { get; }
    TransportState State { get; }

    Task ConnectAsync(CancellationToken cancellationToken);
    Task SendPacketAsync(GemmPacketHeader header, ReadOnlyMemory<byte> payload, CancellationToken cancellationToken);
    Task DisconnectAsync(CancellationToken cancellationToken);
}
