using GemMirroring.Core.Protocol;

namespace GemMirroring.Core.Video;

/// <summary>
/// Apple CGImagePropertyOrientation raw values (1..8).
/// </summary>
public enum CgImagePropertyOrientation : uint
{
    Up = 1,
    UpMirrored = 2,
    Down = 3,
    DownMirrored = 4,
    LeftMirrored = 5,
    Right = 6,
    RightMirrored = 7,
    Left = 8
}

public sealed record OrientationSettings(
    bool AutoRotate = true,
    bool SwapLandscape = false,
    McstRotation ManualRotation = McstRotation.Deg0,
    bool FlipHorizontal = false,
    bool FlipVertical = false);

public readonly record struct ResolvedOrientation(
    McstRotation Rotation,
    bool MirrorHorizontal,
    bool MirrorVertical,
    int OrientedWidth,
    int OrientedHeight,
    int M00,
    int M01,
    int M10,
    int M11);

public static class OrientationMath
{
    /// <summary>
    /// Maps CGImagePropertyOrientation strictly to clockwise MCST rotation codes:
    /// .up -> 0°, .right -> 90° CW, .down -> 180°, .left -> 90° CCW (270° CW).
    /// </summary>
    public static (McstRotation Rotation, bool Mirrored) FromCgImageOrientation(CgImagePropertyOrientation orientation) =>
        orientation switch
        {
            CgImagePropertyOrientation.Up => (McstRotation.Deg0, false),
            CgImagePropertyOrientation.UpMirrored => (McstRotation.Deg0, true),
            CgImagePropertyOrientation.Down => (McstRotation.Deg180, false),
            CgImagePropertyOrientation.DownMirrored => (McstRotation.Deg180, true),
            CgImagePropertyOrientation.Right => (McstRotation.Deg90Cw, false),
            CgImagePropertyOrientation.RightMirrored => (McstRotation.Deg90Cw, true),
            CgImagePropertyOrientation.Left => (McstRotation.Deg90Ccw, false),
            CgImagePropertyOrientation.LeftMirrored => (McstRotation.Deg90Ccw, true),
            _ => (McstRotation.Deg0, false)
        };

    /// <summary>
    /// Computes the authoritative single-pass GPU rotation and flip transform.
    /// </summary>
    public static ResolvedOrientation Resolve(
        int sourceWidth,
        int sourceHeight,
        McstRotation streamRotation,
        bool streamMirrorHorizontal,
        OrientationSettings settings)
    {
        int baseRot = settings.AutoRotate ? (int)streamRotation : 0;

        if (settings.SwapLandscape && (baseRot == (int)McstRotation.Deg90Cw || baseRot == (int)McstRotation.Deg90Ccw))
        {
            // Swap 90° CW (1) <-> 90° CCW / 270° CW (3)
            baseRot ^= 2;
        }

        var effectiveRotation = (McstRotation)((baseRot + (int)settings.ManualRotation) & 3);
        bool mirrorH = streamMirrorHorizontal ^ settings.FlipHorizontal;
        bool mirrorV = settings.FlipVertical;

        bool swapsDimensions = effectiveRotation is McstRotation.Deg90Cw or McstRotation.Deg90Ccw;
        int orientedW = swapsDimensions ? sourceHeight : sourceWidth;
        int orientedH = swapsDimensions ? sourceWidth : sourceHeight;

        // Normalized source-UV sample direction matrix for screen-aligned quad:
        // uv_src = center + M * (uv_dst - center)
        (int m00, int m01, int m10, int m11) = effectiveRotation switch
        {
            McstRotation.Deg0 => (1, 0, 0, 1),
            McstRotation.Deg90Cw => (0, 1, -1, 0),
            McstRotation.Deg180 => (-1, 0, 0, -1),
            McstRotation.Deg90Ccw => (0, -1, 1, 0),
            _ => (1, 0, 0, 1)
        };

        if (mirrorH)
        {
            m00 = -m00;
            m10 = -m10;
        }

        if (mirrorV)
        {
            m01 = -m01;
            m11 = -m11;
        }

        return new ResolvedOrientation(
            effectiveRotation,
            mirrorH,
            mirrorV,
            orientedW,
            orientedH,
            m00,
            m01,
            m10,
            m11);
    }

    /// <summary>
    /// Transforms normalized destination UV coordinates (0..1) into source texture UV coordinates (0..1)
    /// using the resolved transform matrix.
    /// </summary>
    public static (double U, double V) TransformUv(double u, double v, ResolvedOrientation resolved)
    {
        double du = u - 0.5;
        double dv = v - 0.5;
        double su = 0.5 + resolved.M00 * du + resolved.M01 * dv;
        double sv = 0.5 + resolved.M10 * du + resolved.M11 * dv;
        return (su, sv);
    }
}
