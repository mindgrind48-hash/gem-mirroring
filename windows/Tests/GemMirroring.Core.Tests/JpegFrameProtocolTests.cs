using System.Buffers.Binary;
using GemMirroring.Core.Protocol;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class JpegFrameProtocolTests
{
    private static readonly byte[] Jpeg = [0xFF, 0xD8, 0x10, 0x20, 0xFF, 0xD9];

    [Fact]
    public void Encode_WritesBigEndianLengthAndPayload()
    {
        byte[] packet = JpegFrameProtocol.Encode(Jpeg);

        Assert.Equal(new byte[] { 0x00, 0x00, 0x00, 0x06 }, packet[..4]);
        Assert.Equal(Jpeg, packet[4..]);
    }

    [Fact]
    public async Task ReadAsync_ReassemblesFragmentedHeaderAndPayload()
    {
        byte[] packet = JpegFrameProtocol.Encode(Jpeg);
        await using var stream = new FragmentedReadStream(packet, maxChunkSize: 2);

        byte[]? frame = await JpegFrameProtocol.ReadAsync(stream);

        Assert.Equal(Jpeg, frame);
    }

    [Fact]
    public async Task ReadAsync_ReturnsNullOnCleanEndOfStream()
    {
        await using var stream = new MemoryStream();

        Assert.Null(await JpegFrameProtocol.ReadAsync(stream));
    }

    [Fact]
    public async Task ReadAsync_RejectsTruncatedPayload()
    {
        byte[] packet = JpegFrameProtocol.Encode(Jpeg)[..^2];
        await using var stream = new MemoryStream(packet);

        await Assert.ThrowsAsync<EndOfStreamException>(async () =>
        {
            _ = await JpegFrameProtocol.ReadAsync(stream);
        });
    }

    [Fact]
    public async Task ReadAsync_RejectsOversizedFrameBeforeAllocatingPayload()
    {
        byte[] header = new byte[JpegFrameProtocol.HeaderByteCount];
        BinaryPrimitives.WriteUInt32BigEndian(header, JpegFrameProtocol.MaximumFrameBytes + 1u);
        await using var stream = new MemoryStream(header);

        await Assert.ThrowsAsync<InvalidDataException>(async () =>
        {
            _ = await JpegFrameProtocol.ReadAsync(stream);
        });
    }

    private sealed class FragmentedReadStream(byte[] bytes, int maxChunkSize) : MemoryStream(bytes)
    {
        public override ValueTask<int> ReadAsync(
            Memory<byte> buffer,
            CancellationToken cancellationToken = default)
        {
            int limitedLength = Math.Min(buffer.Length, maxChunkSize);
            return base.ReadAsync(buffer[..limitedLength], cancellationToken);
        }
    }
}
