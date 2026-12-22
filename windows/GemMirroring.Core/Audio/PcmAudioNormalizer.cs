using System.Buffers.Binary;

namespace GemMirroring.Core.Audio;

public enum PcmSourceFormat
{
    S16LeInterleaved,
    S16BeInterleaved,
    Float32Interleaved,
    Float32Planar
}

public static class PcmAudioNormalizer
{
    /// <summary>
    /// Normalizes arbitrary supported PCM layouts into interleaved 16-bit little-endian PCM.
    /// </summary>
    public static byte[] NormalizeToS16Le(
        ReadOnlySpan<byte> input,
        PcmSourceFormat sourceFormat,
        int channels)
    {
        if (channels is < 1 or > 2)
        {
            throw new ArgumentOutOfRangeException(nameof(channels), "Only mono (1) and stereo (2) channels are supported.");
        }

        switch (sourceFormat)
        {
            case PcmSourceFormat.S16LeInterleaved:
                return input.ToArray();

            case PcmSourceFormat.S16BeInterleaved:
                {
                    if (input.Length % (channels * 2) != 0)
                    {
                        throw new ArgumentException("Input byte count is not frame-aligned for S16BE.", nameof(input));
                    }

                    var output = new byte[input.Length];
                    for (int i = 0; i < input.Length; i += 2)
                    {
                        short sample = BinaryPrimitives.ReadInt16BigEndian(input.Slice(i, 2));
                        BinaryPrimitives.WriteInt16LittleEndian(output.AsSpan(i, 2), sample);
                    }
                    return output;
                }

            case PcmSourceFormat.Float32Interleaved:
                {
                    if (input.Length % (channels * 4) != 0)
                    {
                        throw new ArgumentException("Input byte count is not frame-aligned for Float32 interleaved.", nameof(input));
                    }

                    int sampleCount = input.Length / 4;
                    var output = new byte[sampleCount * 2];
                    for (int i = 0; i < sampleCount; i++)
                    {
                        float sample = BinaryPrimitives.ReadSingleLittleEndian(input.Slice(i * 4, 4));
                        BinaryPrimitives.WriteInt16LittleEndian(output.AsSpan(i * 2, 2), FloatToInt16(sample));
                    }
                    return output;
                }

            case PcmSourceFormat.Float32Planar:
                {
                    if (input.Length % (channels * 4) != 0)
                    {
                        throw new ArgumentException("Input byte count is not frame-aligned for Float32 planar.", nameof(input));
                    }

                    int frames = input.Length / (channels * 4);
                    var output = new byte[frames * channels * 2];
                    int planeBytes = frames * 4;
                    for (int frame = 0; frame < frames; frame++)
                    {
                        for (int ch = 0; ch < channels; ch++)
                        {
                            int srcOffset = ch * planeBytes + frame * 4;
                            float sample = BinaryPrimitives.ReadSingleLittleEndian(input.Slice(srcOffset, 4));
                            int dstOffset = (frame * channels + ch) * 2;
                            BinaryPrimitives.WriteInt16LittleEndian(output.AsSpan(dstOffset, 2), FloatToInt16(sample));
                        }
                    }
                    return output;
                }

            default:
                throw new ArgumentOutOfRangeException(nameof(sourceFormat));
        }
    }

    /// <summary>
    /// Converts interleaved S16LE PCM to target sample rate & channel count using linear interpolation.
    /// </summary>
    public static byte[] ResampleS16Le(
        ReadOnlySpan<byte> inputS16Le,
        int inputRate,
        int inputChannels,
        int outputRate,
        int outputChannels,
        double gain = 1.0)
    {
        if (inputRate <= 0 || outputRate <= 0)
        {
            throw new ArgumentOutOfRangeException(nameof(inputRate));
        }

        if (inputChannels is < 1 or > 2 || outputChannels is < 1 or > 2)
        {
            throw new ArgumentOutOfRangeException(nameof(inputChannels));
        }

        int frameSizeIn = inputChannels * 2;
        if (inputS16Le.Length == 0 || inputS16Le.Length % frameSizeIn != 0)
        {
            return [];
        }

        int inputFrames = inputS16Le.Length / frameSizeIn;
        int outputFrames = Math.Max(1, (int)Math.Round((double)inputFrames * outputRate / inputRate));
        var output = new byte[outputFrames * outputChannels * 2];

        double clampedGain = Math.Clamp(gain, 0.0, 2.0);
        double ratio = (double)inputRate / outputRate;

        for (int outIdx = 0; outIdx < outputFrames; outIdx++)
        {
            double srcPos = outIdx * ratio;
            int idx0 = Math.Min((int)srcPos, inputFrames - 1);
            int idx1 = Math.Min(idx0 + 1, inputFrames - 1);
            double frac = srcPos - idx0;

            float ch0 = InterpolateChannel(inputS16Le, idx0, idx1, 0, inputChannels, frac);
            float ch1 = inputChannels == 2
                ? InterpolateChannel(inputS16Le, idx0, idx1, 1, inputChannels, frac)
                : ch0;

            if (outputChannels == 1)
            {
                float mono = inputChannels == 2 ? 0.5f * (ch0 + ch1) : ch0;
                short sample = FloatToInt16((float)(mono * clampedGain));
                BinaryPrimitives.WriteInt16LittleEndian(output.AsSpan(outIdx * 2, 2), sample);
            }
            else
            {
                short left = FloatToInt16((float)(ch0 * clampedGain));
                short right = FloatToInt16((float)(ch1 * clampedGain));
                BinaryPrimitives.WriteInt16LittleEndian(output.AsSpan(outIdx * 4, 2), left);
                BinaryPrimitives.WriteInt16LittleEndian(output.AsSpan(outIdx * 4 + 2, 2), right);
            }
        }

        return output;
    }

    public static short FloatToInt16(float value)
    {
        if (float.IsNaN(value))
        {
            return 0;
        }

        float clamped = Math.Clamp(value, -1.0f, 1.0f);
        double scaled = clamped < 0 ? clamped * 32768.0 : clamped * 32767.0;
        return (short)Math.Clamp(Math.Round(scaled), short.MinValue, short.MaxValue);
    }

    private static float InterpolateChannel(
        ReadOnlySpan<byte> pcm,
        int idx0,
        int idx1,
        int channel,
        int channels,
        double frac)
    {
        short s0 = BinaryPrimitives.ReadInt16LittleEndian(pcm.Slice((idx0 * channels + channel) * 2, 2));
        short s1 = BinaryPrimitives.ReadInt16LittleEndian(pcm.Slice((idx1 * channels + channel) * 2, 2));
        double interpolated = s0 + (s1 - s0) * frac;
        return (float)(interpolated < 0 ? interpolated / 32768.0 : interpolated / 32767.0);
    }
}
