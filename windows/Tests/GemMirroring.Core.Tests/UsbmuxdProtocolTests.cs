using System.Buffers.Binary;
using GemMirroring.Networking;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class UsbmuxdProtocolTests
{
    [Fact]
    public void HostToNetworkPort_SwapsBytesForUsbmuxd55555()
    {
        // 55555 = 0xD903 -> swapped 0x03D9 = 985
        Assert.Equal((ushort)985, UsbmuxdProtocol.HostToNetworkPort(55555));
    }

    [Fact]
    public void BuildPlistPacket_WritesLittleEndianHeaderAndConnectXml()
    {
        string xml = UsbmuxdProtocol.BuildConnectPlist(7, McstPorts.UsbDeviceTcpPort);
        byte[] packet = UsbmuxdProtocol.BuildPlistPacket(42, xml);

        Assert.Equal((uint)packet.Length, BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(0, 4)));
        Assert.Equal(1u, BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(4, 4)));
        Assert.Equal(8u, BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(8, 4)));
        Assert.Equal(42u, BinaryPrimitives.ReadUInt32LittleEndian(packet.AsSpan(12, 4)));

        var parsed = UsbmuxdProtocol.ParsePlistDict(xml);
        Assert.Equal("Connect", parsed["MessageType"]);
        Assert.Equal("7", parsed["DeviceID"]);
        Assert.Equal("985", parsed["PortNumber"]);
    }
}
