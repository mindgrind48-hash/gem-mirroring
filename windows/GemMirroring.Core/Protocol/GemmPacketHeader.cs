using System.Buffers.Binary;

namespace GemMirroring.Core.Protocol;

public enum GemmMessageType : byte
{
    ControlJson = 0x01,
    VideoFrame = 0x02,
    AudioApp = 0x03,
    AudioMic = 0x04,
    HeartbeatPing = 0x05,
    HeartbeatPong = 0x06,
    TransportProbe = 0x07
}

[Flags]
public enum GemmPacketFlags : ushort
{
    None = 0,
    Keyframe = 1 << 0,
    CodecConfig = 1 << 1,
    Fragmented = 1 << 2,
    LastFragment = 1 << 3,
    Discontinuity = 1 << 4,
    AudioFormatChanged = 1 << 5
}

public readonly record struct GemmPacketHeader(
    byte Version,
    GemmMessageType MessageType,
    GemmPacketFlags Flags,
    uint StreamId,
    uint SequenceNumber,
    ulong PtsMicros,
    uint PayloadLength)
{
    public const uint Magic = 0x47454D4D; // "GEMM"
    public const byte CurrentVersion = 1;
    public const int ByteSize = 28;
    public const uint MaxControlPayloadBytes = 65_536;
    public const uint MaxMediaPayloadBytes = 4_194_304;

    public byte[] Encode()
    {
        var buffer = new byte[ByteSize];
        Encode(buffer);
        return buffer;
    }

    public void Encode(Span<byte> destination)
    {
        if (destination.Length < ByteSize)
        {
            throw new ArgumentException($"Destination buffer must be at least {ByteSize} bytes.", nameof(destination));
        }

        ValidatePayloadLimit(MessageType, PayloadLength);

        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(0, 4), Magic);
        destination[4] = Version;
        destination[5] = (byte)MessageType;
        BinaryPrimitives.WriteUInt16BigEndian(destination.Slice(6, 2), (ushort)Flags);
        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(8, 4), StreamId);
        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(12, 4), SequenceNumber);
        BinaryPrimitives.WriteUInt64BigEndian(destination.Slice(16, 8), PtsMicros);
        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(24, 4), PayloadLength);
    }

    public static GemmPacketHeader Decode(ReadOnlySpan<byte> source)
    {
        if (source.Length < ByteSize)
        {
            throw new InvalidDataException($"Truncated GEMM header: got {source.Length} bytes, expected {ByteSize}.");
        }

        uint parsedMagic = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(0, 4));
        if (parsedMagic != Magic)
        {
            throw new InvalidDataException($"Invalid GEMM magic: 0x{parsedMagic:X8}.");
        }

        byte version = source[4];
        if (version != CurrentVersion)
        {
            throw new InvalidDataException($"Unsupported GEMM version: {version}.");
        }

        byte rawType = source[5];
        if (!Enum.IsDefined(typeof(GemmMessageType), rawType))
        {
            throw new InvalidDataException($"Unknown GEMM message type: 0x{rawType:X2}.");
        }

        var messageType = (GemmMessageType)rawType;
        var flags = (GemmPacketFlags)BinaryPrimitives.ReadUInt16BigEndian(source.Slice(6, 2));
        uint streamId = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(8, 4));
        uint sequenceNumber = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(12, 4));
        ulong ptsMicros = BinaryPrimitives.ReadUInt64BigEndian(source.Slice(16, 8));
        uint payloadLength = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(24, 4));

        ValidatePayloadLimit(messageType, payloadLength);

        return new GemmPacketHeader(
            version,
            messageType,
            flags,
            streamId,
            sequenceNumber,
            ptsMicros,
            payloadLength);
    }

    private static void ValidatePayloadLimit(GemmMessageType messageType, uint payloadLength)
    {
        uint maxAllowed = messageType == GemmMessageType.ControlJson
            ? MaxControlPayloadBytes
            : MaxMediaPayloadBytes;

        if (payloadLength > maxAllowed)
        {
            throw new InvalidDataException(
                $"Payload length {payloadLength} exceeds maximum {maxAllowed} bytes for {messageType}.");
        }
    }
}
