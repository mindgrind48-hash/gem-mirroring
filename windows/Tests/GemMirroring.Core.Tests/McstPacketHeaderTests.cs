using GemMirroring.Core.Protocol;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class McstPacketHeaderTests
{
    private static readonly byte[] GoldenBytes =
    [
        0x4D, 0x43, 0x53, 0x54, // "MCST"
        0x02,                   // version = 2
        0x02,                   // packet_type = 2 (HEVC)
        0x00, 0x05,             // flags = rotation 1 (90° CW) | Keyframe (0x0004)
        0x0B, 0x34,             // width = 2868
        0x05, 0x28,             // height = 1320
        0x00, 0x00, 0x10, 0x00, // payload_len = 4096
        0x00, 0x00, 0x00, 0x00, 0x49, 0x96, 0x02, 0xD2 // timestamp_ms = 1234567890
    ];

    [Fact]
    public void Encode_Matches24ByteGoldenVector()
    {
        var flags = McstPacketFlags.Keyframe.WithRotation(McstRotation.Deg90Cw);
        var header = new McstPacketHeader(
            McstPacketHeader.CurrentVersion,
            McstPacketType.Hevc,
            flags,
            Width: 2868,
            Height: 1320,
            PayloadLength: 4096,
            TimestampMs: 1_234_567_890UL);

        byte[] encoded = header.Encode();
        Assert.Equal(24, encoded.Length);
        Assert.Equal(GoldenBytes, encoded);
    }

    [Fact]
    public void Decode_GoldenVector_PreservesAllFieldsAndFlags()
    {
        var decoded = McstPacketHeader.Decode(GoldenBytes);

        Assert.Equal(2, decoded.Version);
        Assert.Equal(McstPacketType.Hevc, decoded.PacketType);
        Assert.Equal(McstRotation.Deg90Cw, decoded.Flags.GetRotation());
        Assert.True(decoded.Flags.HasFlag(McstPacketFlags.Keyframe));
        Assert.False(decoded.Flags.HasFlag(McstPacketFlags.CameraMode));
        Assert.Equal((ushort)2868, decoded.Width);
        Assert.Equal((ushort)1320, decoded.Height);
        Assert.Equal(4096u, decoded.PayloadLength);
        Assert.Equal(1_234_567_890UL, decoded.TimestampMs);
    }

    [Fact]
    public void AudioSubheader_RoundTripsBigEndian()
    {
        var sub = new McstAudioSubheader(48_000, 2, 16);
        byte[] bytes = sub.Encode();
        Assert.Equal(8, bytes.Length);
        Assert.Equal(new byte[] { 0x00, 0x00, 0xBB, 0x80, 0x00, 0x02, 0x00, 0x10 }, bytes);

        var decoded = McstAudioSubheader.Decode(bytes);
        Assert.Equal(sub, decoded);
    }

    [Fact]
    public void StreamFramer_DeframesSplitChunks()
    {
        byte[] p1 = McstPacketHeader.EncodePacket(
            McstPacketType.H264,
            McstPacketFlags.Keyframe | McstPacketFlags.CameraMode,
            1920,
            1080,
            new byte[] { 0, 0, 0, 1, 0x65 },
            100);
        byte[] p2 = McstPacketHeader.EncodePacket(
            McstPacketType.PcmAudio,
            McstPacketFlags.AppAudio,
            0,
            0,
            new byte[] { 1, 2, 3, 4 },
            200);

        byte[] combined = [.. p1, .. p2];
        var framer = new McstStreamFramer();
        var packets = new List<McstPacket>();

        for (int i = 0; i < combined.Length; i += 7)
        {
            int len = Math.Min(7, combined.Length - i);
            framer.Feed(combined.AsSpan(i, len));
            while (framer.TryReadNext(out var pkt))
            {
                packets.Add(pkt);
            }
        }

        Assert.Equal(2, packets.Count);
        Assert.Equal(McstPacketType.H264, packets[0].Header.PacketType);
        Assert.True(packets[0].Header.Flags.HasFlag(McstPacketFlags.CameraMode));
        Assert.Equal(McstPacketType.PcmAudio, packets[1].Header.PacketType);
        Assert.True(packets[1].Header.Flags.HasFlag(McstPacketFlags.AppAudio));
    }

    [Fact]
    public void ControlAndTelemetryJson_RoundTrip()
    {
        var cmd = new SetVideoConfigCommand("hevc", "4k", 60, 35);
        byte[] json = McstJson.SerializeControl(cmd);
        string text = System.Text.Encoding.UTF8.GetString(json);
        Assert.Contains("\"command\":\"set_video_config\"", text);
        Assert.Contains("\"bitrate_mbps\":35", text);

        string telemetryJson = """
            {
              "device_id": "dev-1",
              "device_name": "iPhone 17 Pro Max",
              "model": "iPhone17,2",
              "ios_version": "27.3",
              "mode": "screen",
              "transport": "usb",
              "active_mic": "Bottom",
              "active_polar_pattern": "Omnidirectional",
              "preferred_microphone_mode": "voiceIsolation",
              "active_microphone_mode": "voiceIsolation",
              "available_mics": [{ "id": "Bottom", "name": "Bottom", "polar_patterns": ["Omnidirectional"] }],
              "width": 2868,
              "height": 1320,
              "capture_fps": 60.0,
              "bitrate_mbps": 25.0
            }
            """;
        var telemetry = McstJson.DeserializeTelemetry(System.Text.Encoding.UTF8.GetBytes(telemetryJson));
        Assert.NotNull(telemetry);
        Assert.Equal("voiceIsolation", telemetry!.PreferredMicrophoneMode);
        Assert.Equal("Bottom", telemetry.ActiveMic);
    }

    [Fact]
    public void Decode_InvalidMagicOrOversizedPayload_Throws()
    {
        byte[] badMagic = (byte[])GoldenBytes.Clone();
        badMagic[0] = 0x00;
        Assert.Throws<InvalidDataException>(() => McstPacketHeader.Decode(badMagic));

        var badCtrl = new McstPacketHeader(2, McstPacketType.ControlJson, McstPacketFlags.None, 0, 0, McstPacketHeader.MaxControlPayloadBytes + 1, 0);
        Assert.Throws<InvalidDataException>(() => badCtrl.Encode());
    }
}
