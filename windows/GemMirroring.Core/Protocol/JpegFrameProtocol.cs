using System.Buffers.Binary;

namespace GemMirroring.Core.Protocol;

/// <summary>
/// MVP wire format: 4-byte unsigned big-endian JPEG length, then exactly that many JPEG bytes.
/// TCP is a byte stream, so receivers must read the prefix and payload exactly.
/// </summary>
public static class JpegFrameProtocol
{
    public const int HeaderByteCount = 4;
    public const int MaximumFrameBytes = 4 * 1024 * 1024;
    private const int MinimumJpegBytes = 4;

    public static byte[] Encode(ReadOnlySpan<byte> jpeg)
    {
        ValidateJpeg(jpeg);
        if (jpeg.Length > MaximumFrameBytes)
        {
            throw new InvalidDataException($"JPEG frame exceeds {MaximumFrameBytes} bytes.");
        }

        var packet = new byte[HeaderByteCount + jpeg.Length];
        BinaryPrimitives.WriteUInt32BigEndian(packet.AsSpan(0, HeaderByteCount), (uint)jpeg.Length);
        jpeg.CopyTo(packet.AsSpan(HeaderByteCount));
        return packet;
    }

    /// <summary>
    /// Returns null only when the peer closes cleanly before sending another frame header.
    /// A partial header or payload is treated as a truncated frame and throws.
    /// </summary>
    public static async ValueTask<byte[]?> ReadAsync(
        Stream stream,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(stream);

        var header = new byte[HeaderByteCount];
        int firstRead = await stream.ReadAsync(header.AsMemory(0, HeaderByteCount), cancellationToken)
            .ConfigureAwait(false);
        if (firstRead == 0)
        {
            return null;
        }

        if (firstRead < HeaderByteCount)
        {
            await stream.ReadExactlyAsync(header.AsMemory(firstRead), cancellationToken).ConfigureAwait(false);
        }

        uint payloadLength = BinaryPrimitives.ReadUInt32BigEndian(header);
        if (payloadLength < MinimumJpegBytes || payloadLength > MaximumFrameBytes)
        {
            throw new InvalidDataException($"Invalid JPEG frame length: {payloadLength} bytes.");
        }

        var jpeg = new byte[checked((int)payloadLength)];
        await stream.ReadExactlyAsync(jpeg.AsMemory(), cancellationToken).ConfigureAwait(false);
        ValidateJpeg(jpeg);
        return jpeg;
    }

    private static void ValidateJpeg(ReadOnlySpan<byte> jpeg)
    {
        if (jpeg.Length < MinimumJpegBytes
            || jpeg[0] != 0xFF
            || jpeg[1] != 0xD8
            || jpeg[^2] != 0xFF
            || jpeg[^1] != 0xD9)
        {
            throw new InvalidDataException("Payload is not a complete JPEG image.");
        }
    }
}
