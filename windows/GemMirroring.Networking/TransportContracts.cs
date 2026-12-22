namespace GemMirroring.Networking;

public static class McstPorts
{
    public const int UsbDeviceTcpPort = 55555;
    public const int WifiHostTcpPort = 55556;
    public const int UdpDiscoveryPort = 55557;
    public const int HttpMjpegPort = 18080;
    public const string UsbmuxdHost = "127.0.0.1";
    public const int UsbmuxdPort = 27015;
    public const int MaxConcurrentSockets = 128;
}

public enum TransportKind
{
    UsbUsbmuxd,
    WifiTcp
}

public enum UsbmuxdServiceState
{
    NotRunning,
    ListeningNoDevices,
    DevicesAttached,
    Connected
}

public sealed record UsbmuxdDeviceInfo(int DeviceId, string SerialNumber, string ConnectionType);
