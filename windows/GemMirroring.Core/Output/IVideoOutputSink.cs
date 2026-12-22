namespace GemMirroring.Core.Output;

/// <summary>
/// Extensible video output sink abstraction (D3D11 window, MF Virtual Camera, HTTP MJPEG, Spout2/NDI).
/// </summary>
public interface IVideoOutputSink : IAsyncDisposable
{
    string Name { get; }
    bool IsActive { get; }

    ValueTask PublishBgraFrameAsync(
        ReadOnlyMemory<byte> bgraBytes,
        int width,
        int height,
        int stride,
        ulong timestampMs,
        CancellationToken cancellationToken = default);
}
