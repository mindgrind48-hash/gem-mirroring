using GemMirroring.Core.Output;
using GemMirroring.UI.Interop;

namespace GemMirroring.UI.Output;

public sealed class VirtualCamOutputSink : IVideoOutputSink
{
    public string Name => "Gem Mirroring Camera (Windows MF Virtual Camera)";
    public bool IsActive { get; private set; }

    public bool Start(string friendlyName = "Gem Mirroring Camera")
    {
        try
        {
            IsActive = NativeEngineInterop.gemm_vcam_start(friendlyName) != 0;
            return IsActive;
        }
        catch
        {
            IsActive = false;
            return false;
        }
    }

    public void Stop()
    {
        IsActive = false;
        try
        {
            NativeEngineInterop.gemm_vcam_stop();
        }
        catch
        {
            // Ignore if DLL not present
        }
    }

    public ValueTask PublishBgraFrameAsync(
        ReadOnlyMemory<byte> bgraBytes,
        int width,
        int height,
        int stride,
        ulong timestampMs,
        CancellationToken cancellationToken = default)
    {
        if (!IsActive || bgraBytes.IsEmpty)
        {
            return ValueTask.CompletedTask;
        }

        try
        {
            byte[] array = bgraBytes.ToArray();
            NativeEngineInterop.gemm_vcam_publish_bgra(array, width, height, stride);
        }
        catch
        {
            // Ignore transient native publish errors
        }

        return ValueTask.CompletedTask;
    }

    public ValueTask DisposeAsync()
    {
        Stop();
        return ValueTask.CompletedTask;
    }
}
