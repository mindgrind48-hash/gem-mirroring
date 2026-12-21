using System.Text.Json;
using GemMirroring.Core.Protocol;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class GemmPacketHeaderTests
{
    private static readonly byte[] GoldenBytes =
    [
        0x47, 0x45, 0x4D, 0x4D, // magic "GEMM"
        0x01,                   // version 1
        0x02,                   // VideoFrame
        0x00, 0x01,             // Keyframe
        0x00, 0x00, 0x00, 0x01, // streamId 1
        0x00, 0x00, 0x00, 0x2A, // sequenceNumber 42
        0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x42, 0x40, // ptsMicros 1_000_000
        0x00, 0x00, 0x04, 0x00  // payloadLength 1024
    ];

    [Fact]
    public void Encode_MatchesGoldenVector()
    {
        var header = new GemmPacketHeader(
            GemmPacketHeader.CurrentVersion,
            GemmMessageType.VideoFrame,
            GemmPacketFlags.Keyframe,
            StreamId: 1,
            SequenceNumber: 42,
            PtsMicros: 1_000_000,
            PayloadLength: 1024);

        byte[] encoded = header.Encode();
        Assert.Equal(GemmPacketHeader.ByteSize, encoded.Length);
        Assert.Equal(GoldenBytes, encoded);
    }

    [Fact]
    public void Decode_GoldenVector_ReturnsExpectedHeader()
    {
        var decoded = GemmPacketHeader.Decode(GoldenBytes);

        Assert.Equal(1, decoded.Version);
        Assert.Equal(GemmMessageType.VideoFrame, decoded.MessageType);
        Assert.Equal(GemmPacketFlags.Keyframe, decoded.Flags);
        Assert.Equal(1u, decoded.StreamId);
        Assert.Equal(42u, decoded.SequenceNumber);
        Assert.Equal(1_000_000ul, decoded.PtsMicros);
        Assert.Equal(1024u, decoded.PayloadLength);
    }

    [Fact]
    public void Decode_InvalidMagic_ThrowsInvalidDataException()
    {
        byte[] corrupted = (byte[])GoldenBytes.Clone();
        corrupted[0] = 0x00;

        Assert.Throws<InvalidDataException>(() => GemmPacketHeader.Decode(corrupted));
    }

    [Fact]
    public void Encode_OversizedControlPayload_ThrowsInvalidDataException()
    {
        var header = new GemmPacketHeader(
            GemmPacketHeader.CurrentVersion,
            GemmMessageType.ControlJson,
            GemmPacketFlags.None,
            StreamId: 0,
            SequenceNumber: 1,
            PtsMicros: 0,
            PayloadLength: GemmPacketHeader.MaxControlPayloadBytes + 1);

        Assert.Throws<InvalidDataException>(() => header.Encode());
    }

    [Fact]
    public void ControlEnvelope_JsonRoundTrip_PreservesFields()
    {
        var config = new GemmStreamConfiguration(
            Mode: "screen_mirroring",
            Codec: "hevc",
            TargetWidth: 1920,
            TargetHeight: 1080,
            TargetFps: 60,
            TargetBitrateBps: 15_000_000,
            QualityPreset: "low_latency");

        var envelope = new GemmControlEnvelope<GemmStreamConfiguration>(
            ProtocolVersion: "1.0",
            MessageId: "msg-001",
            SessionId: "sess-001",
            Type: "configure_stream",
            TimestampMicros: 123_456,
            Payload: config);

        string json = JsonSerializer.Serialize(envelope);
        var roundTripped = JsonSerializer.Deserialize<GemmControlEnvelope<GemmStreamConfiguration>>(json);

        Assert.NotNull(roundTripped);
        Assert.Equal(config, roundTripped!.Payload);
    }
}
