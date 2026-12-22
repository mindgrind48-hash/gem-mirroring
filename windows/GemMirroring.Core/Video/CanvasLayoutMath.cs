namespace GemMirroring.Core.Video;

public enum CanvasScaleMode
{
    Fit = 0,
    Fill = 1,
    Stretch = 2,
    Original = 3
}

public sealed record CanvasPreset(string Name, int Width, int Height)
{
    public static readonly CanvasPreset Native = new("Native Source", 0, 0);
    public static readonly CanvasPreset Hd1080p = new("1920×1080 (16:9)", 1920, 1080);
    public static readonly CanvasPreset Vertical1080 = new("1080×1920 (9:16)", 1080, 1920);
    public static readonly CanvasPreset Vertical1440 = new("1440×2560 (9:16)", 1440, 2560);
    public static readonly CanvasPreset Qhd1440p = new("2560×1440 (16:9)", 2560, 1440);
    public static readonly CanvasPreset Uhd4K = new("3840×2160 (16:9)", 3840, 2160);

    public static IReadOnlyList<CanvasPreset> AllPresets { get; } =
    [
        Native,
        Hd1080p,
        Vertical1080,
        Vertical1440,
        Qhd1440p,
        Uhd4K
    ];
}

public readonly record struct ViewportRect(double X, double Y, double Width, double Height);

public static class CanvasLayoutMath
{
    public static ViewportRect ComputeViewport(
        int sourceWidth,
        int sourceHeight,
        int canvasWidth,
        int canvasHeight,
        CanvasScaleMode mode,
        double zoom = 1.0)
    {
        if (sourceWidth <= 0 || sourceHeight <= 0 || canvasWidth <= 0 || canvasHeight <= 0)
        {
            return new ViewportRect(0, 0, Math.Max(0, canvasWidth), Math.Max(0, canvasHeight));
        }

        double clampedZoom = Math.Clamp(zoom, 0.1, 8.0);
        double sw = sourceWidth;
        double sh = sourceHeight;
        double cw = canvasWidth;
        double ch = canvasHeight;

        double targetW;
        double targetH;

        switch (mode)
        {
            case CanvasScaleMode.Stretch:
                targetW = cw;
                targetH = ch;
                break;

            case CanvasScaleMode.Fill:
                {
                    double scale = Math.Max(cw / sw, ch / sh);
                    targetW = sw * scale;
                    targetH = sh * scale;
                    break;
                }

            case CanvasScaleMode.Original:
                targetW = sw;
                targetH = sh;
                break;

            case CanvasScaleMode.Fit:
            default:
                {
                    double scale = Math.Min(cw / sw, ch / sh);
                    targetW = sw * scale;
                    targetH = sh * scale;
                    break;
                }
        }

        targetW *= clampedZoom;
        targetH *= clampedZoom;

        double x = (cw - targetW) / 2.0;
        double y = (ch - targetH) / 2.0;
        return new ViewportRect(x, y, targetW, targetH);
    }

    /// <summary>
    /// Computes an even-dimension target encode size bounded by maxWidth/maxHeight while preserving source aspect ratio and avoiding upscaling.
    /// </summary>
    public static (int Width, int Height) ComputeBoundedEvenDimensions(
        int sourceWidth,
        int sourceHeight,
        int maxWidth,
        int maxHeight)
    {
        if (sourceWidth <= 0 || sourceHeight <= 0)
        {
            return (0, 0);
        }

        if (maxWidth <= 0 || maxHeight <= 0)
        {
            return (Math.Max(2, sourceWidth & ~1), Math.Max(2, sourceHeight & ~1));
        }

        int boundW = sourceWidth >= sourceHeight ? maxWidth : maxHeight;
        int boundH = sourceWidth >= sourceHeight ? maxHeight : maxWidth;
        double scale = Math.Min(1.0, Math.Min((double)boundW / sourceWidth, (double)boundH / sourceHeight));

        int outW = Math.Max(2, ((int)(sourceWidth * scale) / 2) * 2);
        int outH = Math.Max(2, ((int)(sourceHeight * scale) / 2) * 2);
        return (outW, outH);
    }
}
