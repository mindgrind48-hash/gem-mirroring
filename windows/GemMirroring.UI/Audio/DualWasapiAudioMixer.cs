using System.Collections.Concurrent;
using GemMirroring.Core.Audio;
using NAudio.CoreAudioApi;
using NAudio.Wave;

namespace GemMirroring.UI.Audio;

public sealed record AudioOutputDeviceItem(string Id, string FriendlyName);

/// <summary>
/// Dual-bus WASAPI shared-mode audio mixer with independent App/Game and iPhone Mic gain/mute
/// plus 0-1000 ms audio sync delay calibration.
/// </summary>
public sealed class DualWasapiAudioMixer : IDisposable
{
    private const int TargetRate = 48_000;
    private const int TargetChannels = 2;

    private readonly object _sync = new();
    private readonly ConcurrentQueue<(long DueMs, byte[] Pcm)> _appDelayQueue = new();
    private readonly ConcurrentQueue<(long DueMs, byte[] Pcm)> _micDelayQueue = new();
    private readonly CancellationTokenSource _cts = new();
    private readonly Task _pumpTask;

    private WasapiOut? _appOut;
    private WasapiOut? _micOut;
    private BufferedWaveProvider? _appBuffer;
    private BufferedWaveProvider? _micBuffer;
    private string? _selectedDeviceId;

    public double AppVolume { get; set; } = 1.0;
    public bool AppMuted { get; set; }
    public double MicVolume { get; set; } = 1.0;
    public bool MicMuted { get; set; }
    public int DelayMs { get; set; }

    public DualWasapiAudioMixer()
    {
        InitializeDevice(null);
        _pumpTask = Task.Run(() => PumpDelayQueuesAsync(_cts.Token));
    }

    public static IReadOnlyList<AudioOutputDeviceItem> EnumerateOutputDevices()
    {
        var list = new List<AudioOutputDeviceItem>
        {
            new("", "System Default Output")
        };

        try
        {
            using var enumerator = new MMDeviceEnumerator();
            foreach (MMDevice dev in enumerator.EnumerateAudioEndPoints(DataFlow.Render, DeviceState.Active))
            {
                list.Add(new AudioOutputDeviceItem(dev.ID, dev.FriendlyName));
            }
        }
        catch
        {
            // Return at least System Default if WASAPI enumeration is unavailable (e.g. headless CI)
        }

        return list;
    }

    public void SelectOutputDevice(string? deviceId)
    {
        if (string.Equals(_selectedDeviceId, deviceId, StringComparison.Ordinal))
        {
            return;
        }
        InitializeDevice(deviceId);
    }

    public void SubmitPcm(byte[] s16LePcm, int sampleRate, int channels, bool isAppAudio)
    {
        if (s16LePcm.Length == 0)
        {
            return;
        }

        bool muted = isAppAudio ? AppMuted : MicMuted;
        double gain = muted ? 0.0 : (isAppAudio ? AppVolume : MicVolume);
        if (gain <= 0.001)
        {
            return;
        }

        byte[] normalized = PcmAudioNormalizer.ResampleS16Le(
            s16LePcm, sampleRate, channels, TargetRate, TargetChannels, gain);
        if (normalized.Length == 0)
        {
            return;
        }

        int delay = Math.Clamp(DelayMs, 0, 1000);
        if (delay <= 5)
        {
            WriteDirect(normalized, isAppAudio);
        }
        else
        {
            long due = Environment.TickCount64 + delay;
            var queue = isAppAudio ? _appDelayQueue : _micDelayQueue;
            while (queue.Count > 250)
            {
                queue.TryDequeue(out _);
            }
            queue.Enqueue((due, normalized));
        }
    }

    private void WriteDirect(byte[] pcm48kStereo, bool isAppAudio)
    {
        lock (_sync)
        {
            BufferedWaveProvider? target = isAppAudio ? _appBuffer : _micBuffer;
            if (target is null)
            {
                return;
            }
            if (target.BufferedBytes > target.BufferLength / 2)
            {
                target.ClearBuffer();
            }
            target.AddSamples(pcm48kStereo, 0, pcm48kStereo.Length);
        }
    }

    private async Task PumpDelayQueuesAsync(CancellationToken ct)
    {
        using var timer = new PeriodicTimer(TimeSpan.FromMilliseconds(5));
        while (await timer.WaitForNextTickAsync(ct).ConfigureAwait(false))
        {
            long now = Environment.TickCount64;
            DrainDue(_appDelayQueue, now, isAppAudio: true);
            DrainDue(_micDelayQueue, now, isAppAudio: false);
        }
    }

    private void DrainDue(ConcurrentQueue<(long DueMs, byte[] Pcm)> queue, long nowMs, bool isAppAudio)
    {
        while (queue.TryPeek(out var head) && head.DueMs <= nowMs)
        {
            if (queue.TryDequeue(out var item))
            {
                WriteDirect(item.Pcm, isAppAudio);
            }
        }
    }

    private void InitializeDevice(string? deviceId)
    {
        lock (_sync)
        {
            DisposeOutputsLocked();
            _selectedDeviceId = deviceId;

            try
            {
                using var enumerator = new MMDeviceEnumerator();
                MMDevice device = string.IsNullOrWhiteSpace(deviceId)
                    ? enumerator.GetDefaultAudioEndpoint(DataFlow.Render, Role.Multimedia)
                    : enumerator.GetDevice(deviceId);

                var format = new WaveFormat(TargetRate, 16, TargetChannels);
                _appBuffer = new BufferedWaveProvider(format)
                {
                    DiscardOnBufferOverflow = true,
                    BufferDuration = TimeSpan.FromMilliseconds(500)
                };
                _micBuffer = new BufferedWaveProvider(format)
                {
                    DiscardOnBufferOverflow = true,
                    BufferDuration = TimeSpan.FromMilliseconds(500)
                };

                _appOut = new WasapiOut(device, AudioClientShareMode.Shared, useEventSync: false, latency: 25);
                _appOut.Init(_appBuffer);
                _appOut.Play();

                _micOut = new WasapiOut(device, AudioClientShareMode.Shared, useEventSync: false, latency: 25);
                _micOut.Init(_micBuffer);
                _micOut.Play();
            }
            catch
            {
                DisposeOutputsLocked();
            }
        }
    }

    private void DisposeOutputsLocked()
    {
        try { _appOut?.Stop(); } catch { }
        try { _micOut?.Stop(); } catch { }
        _appOut?.Dispose();
        _micOut?.Dispose();
        _appOut = null;
        _micOut = null;
        _appBuffer = null;
        _micBuffer = null;
    }

    public void Dispose()
    {
        _cts.Cancel();
        try { _pumpTask.Wait(300); } catch { }
        lock (_sync)
        {
            DisposeOutputsLocked();
        }
        _cts.Dispose();
    }
}
