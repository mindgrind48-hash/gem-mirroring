using GemMirroring.Core.Video;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class CanvasLayoutMathTests
{
    [Fact]
    public void FitMode_VerticalPhoneOnVertical1440x2560Canvas_PreservesAspect()
    {
        // iPhone 17 Pro Max portrait: 1320x2868
        var vp = CanvasLayoutMath.ComputeViewport(1320, 2868, 1440, 2560, CanvasScaleMode.Fit);
        Assert.Equal(2560.0, vp.Height, precision: 3);
        Assert.True(vp.Width < 1440.0);
        Assert.True(vp.X > 0.0);
        Assert.Equal(0.0, vp.Y, precision: 3);
    }

    [Fact]
    public void FillAndStretch_ProduceExpectedBounds()
    {
        var fill = CanvasLayoutMath.ComputeViewport(1920, 1080, 1440, 2560, CanvasScaleMode.Fill);
        Assert.Equal(2560.0, fill.Height, precision: 3);
        Assert.True(fill.Width > 1440.0);
        Assert.True(fill.X < 0.0);

        var stretch = CanvasLayoutMath.ComputeViewport(1920, 1080, 1440, 2560, CanvasScaleMode.Stretch);
        Assert.Equal(new ViewportRect(0, 0, 1440, 2560), stretch);
    }

    [Fact]
    public void ComputeBoundedEvenDimensions_NeverUpscalesAndAlwaysEven()
    {
        var (w1, h1) = CanvasLayoutMath.ComputeBoundedEvenDimensions(2868, 1320, 3840, 2160);
        Assert.Equal((2868, 1320), (w1, h1));

        var (w2, h2) = CanvasLayoutMath.ComputeBoundedEvenDimensions(2868, 1320, 1920, 1080);
        Assert.True(w2 <= 1920 && h2 <= 1080);
        Assert.Equal(0, w2 % 2);
        Assert.Equal(0, h2 % 2);
    }
}
