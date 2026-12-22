using System.Buffers.Binary;
using GemMirroring.Core.Audio;
using Xunit;

namespace GemMirroring.Core.Tests;

public sealed class PcmAudioNormalizerTests
{
    [Fact]
    public void NormalizeToS16Le_ConvertsBigEndianInt16()
    {
        byte[] be = new byte[4];
        BinaryPrimitives.WriteInt16BigEndian(be.AsSpan(0, 2), -12345);
        BinaryPrimitives.WriteInt16BigEndian(be.AsSpan(2, 2), 23456);

        byte[] le = PcmAudioNormalizer.NormalizeToS16Le(be, PcmSourceFormat.S16BeInterleaved, 2);
        Assert.Equal((short)-12345, BinaryPrimitives.ReadInt16LittleEndian(le.AsSpan(0, 2)));
        Assert.Equal((short)23456, BinaryPrimitives.ReadInt16LittleEndian(le.AsSpan(2, 2)));
    }

    [Fact]
    public void NormalizeToS16Le_ConvertsFloat32PlanarToInterleaved()
    {
        // 2 stereo frames planar: [L0, L1, R0, R1]
        float[] planar = [0.5f, -0.5f, 1.5f, -1.5f];
        byte[] raw = new byte[planar.Length * 4];
        for (int i = 0; i < planar.Length; i++)
        {
            BinaryPrimitives.WriteSingleLittleEndian(raw.AsSpan(i * 4, 4), planar[i]);
        }

        byte[] le = PcmAudioNormalizer.NormalizeToS16Le(raw, PcmSourceFormat.Float32Planar, 2);
        Assert.Equal(8, le.Length);
        Assert.Equal((short)16384, BinaryPrimitives.ReadInt16LittleEndian(le.AsSpan(0, 2))); // L0 ~ 0.5*32767
        Assert.Equal(short.MaxValue, BinaryPrimitives.ReadInt16LittleEndian(le.AsSpan(2, 2))); // R0 clamped 1.5 -> 1.0
        Assert.Equal((short)-16384, BinaryPrimitives.ReadInt16LittleEndian(le.AsSpan(4, 2))); // L1 = -0.5*32768
        Assert.Equal(short.MinValue, BinaryPrimitives.ReadInt16LittleEndian(le.AsSpan(6, 2))); // R1 clamped -1.5 -> -1.0
    }

    [Fact]
    public void ResampleS16Le_MonoToStereoAndRateScale_ProducesExpectedLength()
    {
        byte[] mono16k = new byte[160 * 2]; // 10 ms @ 16kHz mono
        for (int i = 0; i < 160; i++)
        {
            BinaryPrimitives.WriteInt16LittleEndian(mono16k.AsSpan(i * 2, 2), 10000);
        }

        byte[] stereo48k = PcmAudioNormalizer.ResampleS16Le(mono16k, 16_000, 1, 48_000, 2, gain: 0.5);
        Assert.Equal(480 * 4, stereo48k.Length);
        short sampleL = BinaryPrimitives.ReadInt16LittleEndian(stereo48k.AsSpan(0, 2));
        short sampleR = BinaryPrimitives.ReadInt16LittleEndian(stereo48k.AsSpan(2, 2));
        Assert.InRange(sampleL, 4990, 5010);
        Assert.Equal(sampleL, sampleR);
    }
}
