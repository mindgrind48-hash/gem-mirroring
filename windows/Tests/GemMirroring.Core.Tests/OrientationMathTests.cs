using GemMirroring.Core.Protocol;
using GemMirroring.Core.Video;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class OrientationMathTests
{
    [Theory]
    [InlineData(CgImagePropertyOrientation.Up, McstRotation.Deg0, false)]
    [InlineData(CgImagePropertyOrientation.Right, McstRotation.Deg90Cw, false)]
    [InlineData(CgImagePropertyOrientation.Down, McstRotation.Deg180, false)]
    [InlineData(CgImagePropertyOrientation.Left, McstRotation.Deg90Ccw, false)]
    public void CgImageOrientation_MapsAuthoritativelyWithoutSwappingRightAndLeft(
        CgImagePropertyOrientation cg,
        McstRotation expectedRot,
        bool expectedMirror)
    {
        var (rot, mirror) = OrientationMath.FromCgImageOrientation(cg);
        Assert.Equal(expectedRot, rot);
        Assert.Equal(expectedMirror, mirror);
    }

    [Theory]
    [InlineData(McstRotation.Deg0, 2868, 1320, 0.0, 0.0, 0.0, 0.0)]
    [InlineData(McstRotation.Deg90Cw, 1320, 2868, 0.0, 0.0, 0.0, 1.0)]
    [InlineData(McstRotation.Deg180, 2868, 1320, 0.0, 0.0, 1.0, 1.0)]
    [InlineData(McstRotation.Deg90Ccw, 1320, 2868, 0.0, 0.0, 1.0, 0.0)]
    public void Resolve_RotatesDimensionsAndTopLeftUvCorrectly(
        McstRotation streamRot,
        int expectedW,
        int expectedH,
        double dstU,
        double dstV,
        double expectedSrcU,
        double expectedSrcV)
    {
        var resolved = OrientationMath.Resolve(2868, 1320, streamRot, false, new OrientationSettings());
        Assert.Equal(expectedW, resolved.OrientedWidth);
        Assert.Equal(expectedH, resolved.OrientedHeight);

        var (su, sv) = OrientationMath.TransformUv(dstU, dstV, resolved);
        Assert.Equal(expectedSrcU, su, precision: 6);
        Assert.Equal(expectedSrcV, sv, precision: 6);
    }

    [Fact]
    public void Resolve_SwapLandscape_Flips90CwAnd270CwOnly()
    {
        var swapSettings = new OrientationSettings(AutoRotate: true, SwapLandscape: true);

        Assert.Equal(
            McstRotation.Deg90Ccw,
            OrientationMath.Resolve(1920, 1080, McstRotation.Deg90Cw, false, swapSettings).Rotation);

        Assert.Equal(
            McstRotation.Deg90Cw,
            OrientationMath.Resolve(1920, 1080, McstRotation.Deg90Ccw, false, swapSettings).Rotation);

        Assert.Equal(
            McstRotation.Deg0,
            OrientationMath.Resolve(1920, 1080, McstRotation.Deg0, false, swapSettings).Rotation);

        Assert.Equal(
            McstRotation.Deg180,
            OrientationMath.Resolve(1920, 1080, McstRotation.Deg180, false, swapSettings).Rotation);
    }

    [Fact]
    public void Resolve_FlipHorizontalAndVertical_ComposeWithStreamMirror()
    {
        var settings = new OrientationSettings(AutoRotate: true, FlipHorizontal: true, FlipVertical: true);
        var resolved = OrientationMath.Resolve(1920, 1080, McstRotation.Deg0, streamMirrorHorizontal: true, settings);

        // Stream mirror + user FlipHorizontal cancel each other out; FlipVertical stays active
        Assert.False(resolved.MirrorHorizontal);
        Assert.True(resolved.MirrorVertical);
        var (u, v) = OrientationMath.TransformUv(0.0, 0.0, resolved);
        Assert.Equal(0.0, u, precision: 6);
        Assert.Equal(1.0, v, precision: 6);
    }
}
