using System.Buffers;
using System.Buffers.Binary;

namespace GemMirroring.Core.Protocol;

public enum McstPacketType : byte
{
    H264 = 1,
    Hevc = 2,
    PcmAudio = 3,
    TelemetryJson = 4,
    ControlJson = 5,
    Heartbeat = 6
}

public enum McstRotation : byte
{
    Deg0 = 0,
    Deg90Cw = 1,
    Deg180 = 2,
    Deg90Ccw = 3
}

[Flags]
public enum McstPacketFlags : ushort
{
    None = 0,
    RotationMask = 0x0003,
    Keyframe = 1 << 2,
    CameraMode = 1 << 3,
    MirrorHorizontal = 1 << 4,
    AppAudio = 1 << 5
}

public static class McstPacketFlagsExtensions
{
    public static McstRotation GetRotation(this McstPacketFlags flags) =>
        (McstRotation)((ushort)flags & (ushort)McstPacketFlags.RotationMask);

    public static McstPacketFlags WithRotation(this McstPacketFlags flags, McstRotation rotation) =>
        (McstPacketFlags)(((ushort)flags & ~(ushort)McstPacketFlags.RotationMask) | ((ushort)rotation & 0x0003));
}

/// <summary>
/// MCST v2 24-byte big-endian binary header (!4sBBHHHIQ).
/// </summary>
public readonly record struct McstPacketHeader(
    byte Version,
    McstPacketType PacketType,
    McstPacketFlags Flags,
    ushort Width,
    ushort Height,
    uint PayloadLength,
    ulong TimestampMs)
{
    public const uint Magic = 0x4D435354; // "MCST"
    public const byte CurrentVersion = 2;
    public const int ByteSize = 24;
    public const uint MaxControlPayloadBytes = 256 * 1024;
    public const uint MaxMediaPayloadBytes = 16 * 1024 * 1024;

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

        if (Version != CurrentVersion)
        {
            throw new InvalidDataException($"Unsupported MCST version: {Version}.");
        }

        ValidatePayloadLimit(PacketType, PayloadLength);

        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(0, 4), Magic);
        destination[4] = Version;
        destination[5] = (byte)PacketType;
        BinaryPrimitives.WriteUInt16BigEndian(destination.Slice(6, 2), (ushort)Flags);
        BinaryPrimitives.WriteUInt16BigEndian(destination.Slice(8, 2), Width);
        BinaryPrimitives.WriteUInt16BigEndian(destination.Slice(10, 2), Height);
        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(12, 4), PayloadLength);
        BinaryPrimitives.WriteUInt64BigEndian(destination.Slice(16, 8), TimestampMs);
    }

    public static McstPacketHeader Decode(ReadOnlySpan<byte> source)
    {
        if (source.Length < ByteSize)
        {
            throw new InvalidDataException($"Truncated MCST header: got {source.Length} bytes, expected {ByteSize}.");
        }

        uint parsedMagic = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(0, 4));
        if (parsedMagic != Magic)
        {
            throw new InvalidDataException($"Invalid MCST magic: 0x{parsedMagic:X8}.");
        }

        byte version = source[4];
        if (version != CurrentVersion)
        {
            throw new InvalidDataException($"Unsupported MCST version: {version}.");
        }

        byte rawType = source[5];
        if (!Enum.IsDefined(typeof(McstPacketType), rawType))
        {
            throw new InvalidDataException($"Unknown MCST packet_type: {rawType}.");
        }

        var packetType = (McstPacketType)rawType;
        var flags = (McstPacketFlags)BinaryPrimitives.ReadUInt16BigEndian(source.Slice(6, 2));
        ushort width = BinaryPrimitives.ReadUInt16BigEndian(source.Slice(8, 2));
        ushort height = BinaryPrimitives.ReadUInt16BigEndian(source.Slice(10, 2));
        uint payloadLength = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(12, 4));
        ulong timestampMs = BinaryPrimitives.ReadUInt64BigEndian(source.Slice(16, 8));

        ValidatePayloadLimit(packetType, payloadLength);

        return new McstPacketHeader(version, packetType, flags, width, height, payloadLength, timestampMs);
    }

    public static byte[] EncodePacket(
        McstPacketType packetType,
        McstPacketFlags flags,
        ushort width,
        ushort height,
        ReadOnlySpan<byte> payload,
        ulong timestampMs)
    {
        var header = new McstPacketHeader(
            CurrentVersion,
            packetType,
            flags,
            width,
            height,
            (uint)payload.Length,
            timestampMs);

        var packet = new byte[ByteSize + payload.Length];
        header.Encode(packet.AsSpan(0, ByteSize));
        payload.CopyTo(packet.AsSpan(ByteSize));
        return packet;
    }

    private static void ValidatePayloadLimit(McstPacketType packetType, uint payloadLength)
    {
        uint maxAllowed = packetType is McstPacketType.ControlJson or McstPacketType.TelemetryJson
            ? MaxControlPayloadBytes
            : MaxMediaPayloadBytes;

        if (payloadLength > maxAllowed)
        {
            throw new InvalidDataException(
                $"Payload length {payloadLength} exceeds maximum {maxAllowed} bytes for {packetType}.");
        }
    }
}

/// <summary>
/// 8-byte big-endian PCM audio subheader (!IHH): sample_rate, channels, bit_depth=16.
/// </summary>
public readonly record struct McstAudioSubheader(uint SampleRate, ushort Channels, ushort BitDepth)
{
    public const int ByteSize = 8;
    public const ushort RequiredBitDepth = 16;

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

        if (SampleRate < 8000 || SampleRate > 192000)
        {
            throw new InvalidDataException($"Invalid PCM sample rate: {SampleRate}.");
        }

        if (Channels is < 1 or > 2)
        {
            throw new InvalidDataException($"Unsupported PCM channel count: {Channels}.");
        }

        if (BitDepth != RequiredBitDepth)
        {
            throw new InvalidDataException($"Unsupported PCM bit depth {BitDepth}; expected 16.");
        }

        BinaryPrimitives.WriteUInt32BigEndian(destination.Slice(0, 4), SampleRate);
        BinaryPrimitives.WriteUInt16BigEndian(destination.Slice(4, 2), Channels);
        BinaryPrimitives.WriteUInt16BigEndian(destination.Slice(6, 2), BitDepth);
    }

    public static McstAudioSubheader Decode(ReadOnlySpan<byte> source)
    {
        if (source.Length < ByteSize)
        {
            throw new InvalidDataException($"Truncated audio subheader: {source.Length} bytes.");
        }

        uint sampleRate = BinaryPrimitives.ReadUInt32BigEndian(source.Slice(0, 4));
        ushort channels = BinaryPrimitives.ReadUInt16BigEndian(source.Slice(4, 2));
        ushort bitDepth = BinaryPrimitives.ReadUInt16BigEndian(source.Slice(6, 2));

        if (sampleRate < 8000 || sampleRate > 192000)
        {
            throw new InvalidDataException($"Invalid PCM sample rate: {sampleRate}.");
        }

        if (channels is < 1 or > 2)
        {
            throw new InvalidDataException($"Unsupported PCM channel count: {channels}.");
        }

        if (bitDepth != RequiredBitDepth)
        {
            throw new InvalidDataException($"Unsupported PCM bit depth {bitDepth}; expected 16.");
        }

        return new McstAudioSubheader(sampleRate, channels, bitDepth);
    }
}

public readonly record struct McstPacket(McstPacketHeader Header, byte[] Payload);

/// <summary>
/// Incremental TCP stream deframer for MCST v2 packets.
/// </summary>
public sealed class McstStreamFramer
{
    private byte[] _buffer = new byte[64 * 1024];
    private int _offset;
    private int _count;

    public void Feed(ReadOnlySpan<byte> data)
    {
        if (data.IsEmpty)
        {
            return;
        }

        if (_offset > 0 && _offset + _count + data.Length > _buffer.Length)
        {
            Buffer.BlockCopy(_buffer, _offset, _buffer, 0, _count);
            _offset = 0;
        }

        if (_count + data.Length > _buffer.Length)
        {
            int newSize = Math.Max(_buffer.Length * 2, _count + data.Length);
            var grown = new byte[newSize];
            Buffer.BlockCopy(_buffer, _offset, grown, 0, _count);
            _buffer = grown;
            _offset = 0;
        }

        data.CopyTo(_buffer.AsSpan(_offset + _count));
        _count += data.Length;
    }

    public bool TryReadNext(out McstPacket packet)
    {
        packet = default;
        if (_count < McstPacketHeader.ByteSize)
        {
            return false;
        }

        var header = McstPacketHeader.Decode(_buffer.AsSpan(_offset, McstPacketHeader.ByteSize));
        int totalLength = checked(McstPacketHeader.ByteSize + (int)header.PayloadLength);
        if (_count < totalLength)
        {
            return false;
        }

        var payload = new byte[header.PayloadLength];
        Buffer.BlockCopy(_buffer, _offset + McstPacketHeader.ByteSize, payload, 0, payload.Length);
        _offset += totalLength;
        _count -= totalLength;

        if (_count == 0)
        {
            _offset = 0;
        }

        packet = new McstPacket(header, payload);
        return true;
    }
}
