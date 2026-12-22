using System.Collections.ObjectModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using GemMirroring.Core.Output;
using GemMirroring.Core.Protocol;
using GemMirroring.Core.Video;
using GemMirroring.Networking;
using GemMirroring.UI.Audio;
using GemMirroring.UI.Interop;
using GemMirroring.UI.Output;
using GemMirroring.UI.Views;
using QRCoder;

namespace GemMirroring.UI;

public sealed class DeviceTileItem
{
    public required string SessionId { get; init; }
    public string DisplayTitle { get; set; } = "iPhone";
    public string DetailLine { get; set; } = "Connecting…";
}

public partial class MainWindow : Window
{
    private readonly McstServer _server = new();
    private readonly DualWasapiAudioMixer _audioMixer = new();
    private readonly VirtualCamOutputSink _virtualCam = new();
    private readonly HttpMjpegServer _mjpegServer;
    private readonly ObservableCollection<DeviceTileItem> _deviceTiles = [];
    private readonly Dictionary<string, nint> _nativeSessions = new();
    private readonly object _nativeLock = new();
    private readonly DispatcherTimer _uiTimer;

    private string? _focusedSessionId;
    private nint _mainHwnd;
    private int _mainW = 1280;
    private int _mainH = 720;
    private ObsFeedWindow? _obsWindow;
    private nint _obsHwnd;
    private int _obsW = 1280;
    private int _obsH = 720;

    private bool _isRecording;
    private bool _pendingScreenshot;
    private McstRotation _lastStreamRotation = McstRotation.Deg0;
    private bool _lastStreamMirror;
    private int _lastSourceW = 1920;
    private int _lastSourceH = 1080;
    private long _frameCounter;
    private long _lastFpsTick = Environment.TickCount64;
    private double _measuredFps;

    public MainWindow()
    {
        InitializeComponent();

        _mjpegServer = new HttpMjpegServer(EncodeBgraToJpeg);
        DeviceWallList.ItemsSource = _deviceTiles;

        PopulateAudioOutputs();
        UpdateQrPairingCode();

        MainViewport.HandleReady += OnMainViewportReady;
        MainViewport.ViewportResized += OnMainViewportResized;
        MainViewport.HandleDisposed += OnMainViewportDisposed;

        _server.UsbStatusChanged += OnUsbStatusChanged;
        _server.SessionConnected += OnSessionConnected;
        _server.SessionDisconnected += OnSessionDisconnected;
        _server.PacketReceived += OnPacketReceived;
        _server.Start();

        _uiTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
        _uiTimer.Tick += (_, _) => RefreshTelemetryFooter();
        _uiTimer.Start();

        Closed += async (_, _) => await ShutdownAsync();
    }

    private void PopulateAudioOutputs()
    {
        var devices = DualWasapiAudioMixer.EnumerateOutputDevices();
        AudioOutputCombo.ItemsSource = devices;
        AudioOutputCombo.DisplayMemberPath = nameof(AudioOutputDeviceItem.FriendlyName);
        if (devices.Count > 0)
        {
            AudioOutputCombo.SelectedIndex = 0;
        }
    }

    private void UpdateQrPairingCode()
    {
        var ips = WifiDiscoveryService.GetLocalIpv4Addresses();
        WifiIpText.Text = ips.Count > 0
            ? $"LAN IPs: {string.Join(", ", ips)} (TCP :{McstPorts.WifiHostTcpPort}, UDP :{McstPorts.UdpDiscoveryPort})"
            : "No active LAN IPv4 interface detected (USB mode still works).";

        string qrUri = WifiDiscoveryService.BuildQrPairingUri(ips.FirstOrDefault());
        QrUriText.Text = qrUri;

        using var generator = new QRCodeGenerator();
        using var data = generator.CreateQrCode(qrUri, QRCodeGenerator.ECCLevel.M);
        var pngQr = new PngByteQRCode(data);
        byte[] pngBytes = pngQr.GetGraphic(8);
        using var ms = new MemoryStream(pngBytes);
        var bitmap = new BitmapImage();
        bitmap.BeginInit();
        bitmap.CacheOption = BitmapCacheOption.OnLoad;
        bitmap.StreamSource = ms;
        bitmap.EndInit();
        bitmap.Freeze();
        QrCodeImage.Source = bitmap;
    }

    private void OnMainViewportReady(nint hwnd, int w, int h)
    {
        _mainHwnd = hwnd;
        _mainW = w;
        _mainH = h;
        AttachViewportToFocusedSession();
    }

    private void OnMainViewportResized(int w, int h)
    {
        _mainW = w;
        _mainH = h;
        if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
        {
            NativeEngineInterop.gemm_session_resize_hwnd(ptr, 0, w, h);
        }
    }

    private void OnMainViewportDisposed()
    {
        if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
        {
            NativeEngineInterop.gemm_session_detach_hwnd(ptr, 0);
        }
        _mainHwnd = nint.Zero;
    }

    private void OnUsbStatusChanged(UsbmuxdServiceState state, string message)
    {
        Dispatcher.BeginInvoke(() => UsbStatusText.Text = message);
    }

    private void OnSessionConnected(McstDeviceSession session)
    {
        nint nativePtr = nint.Zero;
        try
        {
            nativePtr = NativeEngineInterop.gemm_session_create();
        }
        catch
        {
            // Native DLL might be absent in design-time checks
        }

        lock (_nativeLock)
        {
            if (nativePtr != nint.Zero)
            {
                _nativeSessions[session.SessionId] = nativePtr;
            }
        }

        Dispatcher.BeginInvoke(() =>
        {
            var tile = new DeviceTileItem
            {
                SessionId = session.SessionId,
                DisplayTitle = $"{session.RemoteEndpoint} ({session.Transport})",
                DetailLine = "Connected — waiting for video/telemetry"
            };
            _deviceTiles.Add(tile);
            if (_focusedSessionId is null)
            {
                FocusSession(session.SessionId);
            }
        });
    }

    private void OnSessionDisconnected(McstDeviceSession session)
    {
        nint toDestroy = nint.Zero;
        lock (_nativeLock)
        {
            if (_nativeSessions.Remove(session.SessionId, out nint ptr))
            {
                toDestroy = ptr;
            }
        }

        if (toDestroy != nint.Zero)
        {
            NativeEngineInterop.gemm_session_destroy(toDestroy);
        }

        Dispatcher.BeginInvoke(() =>
        {
            var existing = _deviceTiles.FirstOrDefault(t => t.SessionId == session.SessionId);
            if (existing is not null)
            {
                _deviceTiles.Remove(existing);
            }

            if (_focusedSessionId == session.SessionId)
            {
                _focusedSessionId = _deviceTiles.FirstOrDefault()?.SessionId;
                if (_focusedSessionId is not null)
                {
                    AttachViewportToFocusedSession();
                }
            }
        });
    }

    private void OnPacketReceived(McstDeviceSession session, McstPacket packet)
    {
        switch (packet.Header.PacketType)
        {
            case McstPacketType.TelemetryJson:
                if (session.LastTelemetry is { } t)
                {
                    Dispatcher.BeginInvoke(() => UpdateTelemetryUi(session, t));
                }
                break;

            case McstPacketType.PcmAudio:
                HandleAudioPacket(session, packet);
                break;

            case McstPacketType.H264:
            case McstPacketType.Hevc:
                HandleVideoPacket(session, packet);
                break;
        }
    }

    private void HandleAudioPacket(McstDeviceSession session, McstPacket packet)
    {
        if (packet.Payload.Length <= McstAudioSubheader.ByteSize)
        {
            return;
        }

        McstAudioSubheader sub = McstAudioSubheader.Decode(packet.Payload.AsSpan(0, McstAudioSubheader.ByteSize));
        byte[] pcm = packet.Payload.AsSpan(McstAudioSubheader.ByteSize).ToArray();
        bool isAppAudio = packet.Header.Flags.HasFlag(McstPacketFlags.AppAudio);

        if (session.SessionId == _focusedSessionId)
        {
            _audioMixer.SubmitPcm(pcm, (int)sub.SampleRate, sub.Channels, isAppAudio);
            if (_isRecording && TryGetNativeSession(session.SessionId, out nint ptr))
            {
                NativeEngineInterop.gemm_recorder_push_audio_s16le(ptr, pcm, pcm.Length);
            }
        }
    }

    private void HandleVideoPacket(McstDeviceSession session, McstPacket packet)
    {
        if (!TryGetNativeSession(session.SessionId, out nint ptr))
        {
            return;
        }

        bool isFocused = session.SessionId == _focusedSessionId;
        if (isFocused)
        {
            _lastStreamRotation = packet.Header.Flags.GetRotation();
            _lastStreamMirror = packet.Header.Flags.HasFlag(McstPacketFlags.MirrorHorizontal);
            ApplyTransformToSession(ptr);
        }

        bool needBgra = isFocused && (_virtualCam.IsActive || _mjpegServer.IsActive || _pendingScreenshot);
        byte[]? bgraBuf = needBgra ? new byte[3840 * 2160 * 4] : null;

        int codec = packet.Header.PacketType == McstPacketType.Hevc ? 2 : 1;
        int ok = NativeEngineInterop.gemm_session_decode_and_render(
            ptr,
            codec,
            packet.Payload,
            packet.Payload.Length,
            out int srcW,
            out int srcH,
            out int hwActive,
            bgraBuf,
            bgraBuf?.Length ?? 0,
            out int bgraW,
            out int bgraH);

        if (ok == 0 || !isFocused)
        {
            return;
        }

        _lastSourceW = srcW;
        _lastSourceH = srcH;
        Interlocked.Increment(ref _frameCounter);

        if (bgraBuf is not null && bgraW > 0 && bgraH > 0)
        {
            int bytes = bgraW * bgraH * 4;
            var slice = new ReadOnlyMemory<byte>(bgraBuf, 0, bytes);
            if (_virtualCam.IsActive)
            {
                _ = _virtualCam.PublishBgraFrameAsync(slice, bgraW, bgraH, bgraW * 4, packet.Header.TimestampMs);
            }
            if (_mjpegServer.IsActive)
            {
                _ = _mjpegServer.PublishBgraFrameAsync(slice, bgraW, bgraH, bgraW * 4, packet.Header.TimestampMs);
            }
            if (_pendingScreenshot)
            {
                _pendingScreenshot = false;
                SavePngScreenshot(bgraBuf, bgraW, bgraH);
            }
        }
    }

    private void UpdateTelemetryUi(McstDeviceSession session, McstTelemetryReport telemetry)
    {
        var tile = _deviceTiles.FirstOrDefault(t => t.SessionId == session.SessionId);
        if (tile is not null)
        {
            tile.DisplayTitle = $"{telemetry.DeviceName} ({telemetry.Transport.ToUpperInvariant()})";
            tile.DetailLine = $"{telemetry.Mode} | {telemetry.Width}×{telemetry.Height} @ {telemetry.CaptureFps:F0}fps | Mic: {telemetry.ActiveMic}";
            DeviceWallList.Items.Refresh();
        }

        if (session.SessionId == _focusedSessionId)
        {
            VoiceIsolationStatusText.Text =
                $"Mic: {telemetry.ActiveMic} ({telemetry.ActivePolarPattern ?? "Auto"}) | Mode: {telemetry.PreferredMicrophoneMode}";
        }
    }

    private void FocusSession(string sessionId)
    {
        if (_focusedSessionId is { } prev && TryGetNativeSession(prev, out nint prevPtr))
        {
            NativeEngineInterop.gemm_session_detach_hwnd(prevPtr, 0);
            NativeEngineInterop.gemm_session_detach_hwnd(prevPtr, 1);
        }

        _focusedSessionId = sessionId;
        AttachViewportToFocusedSession();
    }

    private void AttachViewportToFocusedSession()
    {
        if (_focusedSessionId is null || !TryGetNativeSession(_focusedSessionId, out nint ptr))
        {
            return;
        }

        if (_mainHwnd != nint.Zero)
        {
            NativeEngineInterop.gemm_session_attach_hwnd(ptr, _mainHwnd, 0, _mainW, _mainH);
        }
        if (_obsHwnd != nint.Zero)
        {
            NativeEngineInterop.gemm_session_attach_hwnd(ptr, _obsHwnd, 1, _obsW, _obsH);
        }
        ApplyTransformToSession(ptr);
        NativeEngineInterop.gemm_session_redraw(ptr);
    }

    private void ApplyTransformToSession(nint ptr)
    {
        Dispatcher.InvokeAsync(() =>
        {
            var settings = new OrientationSettings(
                AutoRotate: AutoRotateCheck.IsChecked == true,
                SwapLandscape: SwapLandscapeCheck.IsChecked == true,
                ManualRotation: (McstRotation)GetSelectedIntTag(ManualRotationCombo, 0),
                FlipHorizontal: FlipHCheck.IsChecked == true,
                FlipVertical: FlipVCheck.IsChecked == true);

            var resolved = OrientationMath.Resolve(
                _lastSourceW,
                _lastSourceH,
                _lastStreamRotation,
                _lastStreamMirror,
                settings);

            int scaleMode = GetSelectedIntTag(ScaleModeCombo, 0);
            uint bgRgba = GetSelectedStringTag(ObsBgCombo, "black") switch
            {
                "green" => 0x00FF00FFu,
                "magenta" => 0xFF00FFFFu,
                _ => 0x020617FFu
            };

            NativeEngineInterop.gemm_session_set_transform(
                ptr,
                resolved.M00, resolved.M01, resolved.M10, resolved.M11,
                resolved.OrientedWidth, resolved.OrientedHeight,
                scaleMode, 1.0f, bgRgba);
            NativeEngineInterop.gemm_session_redraw(ptr);
        });
    }

    private bool TryGetNativeSession(string id, out nint ptr)
    {
        lock (_nativeLock)
        {
            return _nativeSessions.TryGetValue(id, out ptr);
        }
    }

    private McstDeviceSession? GetFocusedNetworkSession() =>
        _focusedSessionId is null ? null : _server.Sessions.FirstOrDefault(s => s.SessionId == _focusedSessionId);

    private void DeviceWallList_MouseDoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
    {
        if (DeviceWallList.SelectedItem is DeviceTileItem tile)
        {
            FocusSession(tile.SessionId);
        }
    }

    private void DeviceWallList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (DeviceWallList.SelectedItem is DeviceTileItem tile)
        {
            FocusSession(tile.SessionId);
        }
    }

    private void TransformChanged(object sender, RoutedEventArgs e)
    {
        if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
        {
            ApplyTransformToSession(ptr);
        }
    }

    private void TransformComboChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!IsLoaded) return;
        if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
        {
            ApplyTransformToSession(ptr);
        }
    }

    private void BitrateSlider_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (BitrateLabel is not null)
        {
            BitrateLabel.Text = $"Bitrate: {(int)BitrateSlider.Value} Mbps";
        }
    }

    private void CamZoomSlider_ValueChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (ZoomLabel is not null)
        {
            ZoomLabel.Text = $"Camera Zoom: {CamZoomSlider.Value:F1}x";
        }
    }

    private async void RequestKeyframeButton_Click(object sender, RoutedEventArgs e)
    {
        if (GetFocusedNetworkSession() is { } session)
        {
            await session.SendControlAsync(new RequestKeyframeCommand());
        }
    }

    private async void ApplyVideoConfig_Click(object sender, RoutedEventArgs e)
    {
        if (GetFocusedNetworkSession() is not { } session) return;
        var cmd = new SetVideoConfigCommand(
            Codec: GetSelectedStringTag(CodecCombo, "hevc"),
            Resolution: GetSelectedStringTag(ResolutionCombo, "native"),
            Fps: GetSelectedIntTag(FpsCombo, 60),
            BitrateMbps: (int)BitrateSlider.Value);
        await session.SendControlAsync(cmd);
    }

    private async void ApplyCamera_Click(object sender, RoutedEventArgs e)
    {
        if (GetFocusedNetworkSession() is not { } session) return;
        var cmd = new SetCameraCommand(
            Mode: GetSelectedStringTag(StreamModeCombo, "screen"),
            Lens: GetSelectedStringTag(LensCombo, "wide"),
            Zoom: CamZoomSlider.Value,
            Torch: TorchCheck.IsChecked == true,
            MirrorSelfie: MirrorSelfieCheck.IsChecked == true);
        await session.SendControlAsync(cmd);
    }

    private async void ApplyMic_Click(object sender, RoutedEventArgs e)
    {
        if (GetFocusedNetworkSession() is not { } session) return;
        var cmd = new SetAudioCommand(
            MicSource: GetSelectedStringTag(MicSourceCombo, "Bottom"),
            PolarPattern: GetSelectedStringTag(PolarPatternCombo, "Omnidirectional"),
            AppAudioEnabled: AppMuteCheck.IsChecked != true,
            MicEnabled: MicMuteCheck.IsChecked != true,
            PromptVoiceIsolation: false);
        await session.SendControlAsync(cmd);
    }

    private async void PromptVoiceIsolation_Click(object sender, RoutedEventArgs e)
    {
        if (GetFocusedNetworkSession() is not { } session) return;
        await session.SendControlAsync(new SetAudioCommand(PromptVoiceIsolation: true));
    }

    private void AudioOutputCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (AudioOutputCombo.SelectedItem is AudioOutputDeviceItem item)
        {
            _audioMixer.SelectOutputDevice(item.Id);
        }
    }

    private void AudioMixerChanged(object sender, RoutedEventArgs e)
    {
        if (!IsLoaded) return;
        SyncAudioMixerValues();
    }

    private void AudioSliderChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!IsLoaded) return;
        SyncAudioMixerValues();
    }

    private void SyncAudioMixerValues()
    {
        _audioMixer.AppVolume = AppVolumeSlider.Value;
        _audioMixer.AppMuted = AppMuteCheck.IsChecked == true;
        _audioMixer.MicVolume = MicVolumeSlider.Value;
        _audioMixer.MicMuted = MicMuteCheck.IsChecked == true;
        _audioMixer.DelayMs = (int)AudioDelaySlider.Value;
        AudioDelayLabel.Text = $"Audio Sync Delay: {_audioMixer.DelayMs} ms";
    }

    private void RecordButton_Click(object sender, RoutedEventArgs e)
    {
        if (_focusedSessionId is null || !TryGetNativeSession(_focusedSessionId, out nint ptr))
        {
            MessageBox.Show("Connect an iPhone first before recording.", "Gem Mirroring");
            return;
        }

        if (!_isRecording)
        {
            string videosDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.MyVideos),
                "GemMirroring");
            Directory.CreateDirectory(videosDir);
            string path = Path.Combine(videosDir, $"GemMirroring-{DateTime.Now:yyyyMMdd-HHmmss}.mp4");

            int recW = _lastSourceW > 0 ? (_lastSourceW & ~1) : 1920;
            int recH = _lastSourceH > 0 ? (_lastSourceH & ~1) : 1080;
            int ok = NativeEngineInterop.gemm_recorder_start(ptr, path, recW, recH, 60, 48000, 2);
            if (ok != 0)
            {
                _isRecording = true;
                RecordButton.Content = "Stop MP4 Record";
                TelemetryFooterText.Text = $"Recording fixed-canvas MP4 -> {path}";
            }
            else
            {
                MessageBox.Show("FFmpeg recorder could not initialize (check FFmpeg DLLs beside GemMirroring.exe).", "Recording");
            }
        }
        else
        {
            NativeEngineInterop.gemm_recorder_stop(ptr);
            _isRecording = false;
            RecordButton.Content = "Start MP4 Record";
            TelemetryFooterText.Text = "MP4 recording finalized cleanly.";
        }
    }

    private void ScreenshotButton_Click(object sender, RoutedEventArgs e)
    {
        if (_focusedSessionId is null)
        {
            MessageBox.Show("No active stream to capture.", "Gem Mirroring");
            return;
        }
        _pendingScreenshot = true;
    }

    private void SavePngScreenshot(byte[] bgra, int w, int h)
    {
        Dispatcher.BeginInvoke(() =>
        {
            string picsDir = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.MyPictures),
                "GemMirroring");
            Directory.CreateDirectory(picsDir);
            string path = Path.Combine(picsDir, $"GemMirroring-{DateTime.Now:yyyyMMdd-HHmmss}.png");

            var bmp = BitmapSource.Create(w, h, 96, 96, PixelFormats.Bgra32, null, bgra, w * 4);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bmp));
            using FileStream fs = File.Create(path);
            encoder.Save(fs);
            TelemetryFooterText.Text = $"Screenshot saved: {path}";
        });
    }

    private void VirtualCamButton_Click(object sender, RoutedEventArgs e)
    {
        if (_virtualCam.IsActive)
        {
            _virtualCam.Stop();
            VirtualCamButton.Content = "Start Virtual Cam";
            return;
        }

        if (_virtualCam.Start("Gem Mirroring Camera"))
        {
            VirtualCamButton.Content = "Stop Virtual Cam";
        }
        else
        {
            MessageBox.Show(
                "Could not start Gem Mirroring Camera. Click 'Register (Admin)' once to install GemMirroring.VirtualCam.dll into C:\\Program Files\\GemMirroring\\VirtualCam\\.",
                "Windows 11 Virtual Camera",
                MessageBoxButton.OK,
                MessageBoxImage.Warning);
        }
    }

    private void RegisterVirtualCam_Click(object sender, RoutedEventArgs e)
    {
        string script = Path.Combine(AppContext.BaseDirectory, "Register-VirtualCam.ps1");
        if (!File.Exists(script))
        {
            MessageBox.Show($"Registration script not found: {script}", "Virtual Camera");
            return;
        }

        try
        {
            Process.Start(new ProcessStartInfo
            {
                FileName = "powershell.exe",
                Arguments = $"-ExecutionPolicy Bypass -File \"{script}\"",
                Verb = "runas",
                UseShellExecute = true
            });
        }
        catch (Exception ex)
        {
            MessageBox.Show($"Admin registration cancelled or failed: {ex.Message}", "Virtual Camera");
        }
    }

    private void ObsPopoutButton_Click(object sender, RoutedEventArgs e)
    {
        if (_obsWindow is not null)
        {
            _obsWindow.Close();
            return;
        }

        string preset = GetSelectedStringTag(ObsCanvasCombo, "1920x1080");
        string[] parts = preset.Split('x');
        int cw = parts.Length == 2 && int.TryParse(parts[0], out int pw) ? pw : 1920;
        int ch = parts.Length == 2 && int.TryParse(parts[1], out int ph) ? ph : 1080;

        _obsWindow = new ObsFeedWindow
        {
            Topmost = ObsTopmostCheck.IsChecked == true
        };
        _obsWindow.ApplyCanvasSize(cw, ch);
        _obsWindow.ViewportReady += (hwnd, w, h) =>
        {
            _obsHwnd = hwnd;
            _obsW = w;
            _obsH = h;
            if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
            {
                NativeEngineInterop.gemm_session_attach_hwnd(ptr, hwnd, 1, w, h);
                ApplyTransformToSession(ptr);
            }
        };
        _obsWindow.ViewportResized += (w, h) =>
        {
            _obsW = w;
            _obsH = h;
            if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
            {
                NativeEngineInterop.gemm_session_resize_hwnd(ptr, 1, w, h);
            }
        };
        _obsWindow.Closed += (_, _) =>
        {
            if (_focusedSessionId is { } id && TryGetNativeSession(id, out nint ptr))
            {
                NativeEngineInterop.gemm_session_detach_hwnd(ptr, 1);
            }
            _obsHwnd = nint.Zero;
            _obsWindow = null;
            ObsPopoutButton.Content = "Open OBS Feed Window";
        };
        _obsWindow.Show();
        ObsPopoutButton.Content = "Close OBS Feed Window";
    }

    private async void HttpMjpegButton_Click(object sender, RoutedEventArgs e)
    {
        if (_mjpegServer.IsActive)
        {
            await _mjpegServer.DisposeAsync();
            HttpMjpegButton.Content = "Start HTTP MJPEG (:18080)";
        }
        else
        {
            _mjpegServer.Start();
            HttpMjpegButton.Content = "Stop HTTP MJPEG (:18080)";
            TelemetryFooterText.Text = $"OBS Browser Source active at {_mjpegServer.BaseUrl} ({_mjpegServer.StreamUrl})";
        }
    }

    private void CopyMjpegUrl_Click(object sender, RoutedEventArgs e)
    {
        Clipboard.SetText(_mjpegServer.BaseUrl);
        TelemetryFooterText.Text = $"Copied {_mjpegServer.BaseUrl} to clipboard for OBS Browser Source.";
    }

    private void GuidesButton_Click(object sender, RoutedEventArgs e)
    {
        const string guide =
            "1) Bluetooth A2DP Audio Workaround (BGMI / Free Fire / CODM VoIP):\n" +
            "   When games open their in-game squad mic, iOS switches AVAudioSession into voice chat mode.\n" +
            "   Use Windows 'Bluetooth Audio Receiver' (Microsoft Store) + pair iPhone via Bluetooth A2DP,\n" +
            "   or keep squad mic on your PC headset while mirroring clean game audio over USB/Wi-Fi.\n\n" +
            "2) Mouse / Keyboard Control Reality Note:\n" +
            "   Third-party iOS apps cannot inject arbitrary touchscreen taps through ScreenCaptureKit.\n" +
            "   To control iOS with a PC mouse/keyboard, pair Windows as a Bluetooth HID device and enable\n" +
            "   iPhone Settings → Accessibility → Touch → AssistiveTouch.";

        MessageBox.Show(guide, "Audio & Control Guides", MessageBoxButton.OK, MessageBoxImage.Information);
    }

    private byte[]? EncodeBgraToJpeg(ReadOnlyMemory<byte> bgraBytes, int width, int height, int stride)
    {
        byte[] raw = bgraBytes.ToArray();
        var bmp = BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, raw, stride);
        var encoder = new JpegBitmapEncoder { QualityLevel = 82 };
        encoder.Frames.Add(BitmapFrame.Create(bmp));
        using var ms = new MemoryStream();
        encoder.Save(ms);
        return ms.ToArray();
    }

    private void RefreshTelemetryFooter()
    {
        long now = Environment.TickCount64;
        long dt = now - _lastFpsTick;
        if (dt >= 500)
        {
            long frames = Interlocked.Exchange(ref _frameCounter, 0);
            _measuredFps = frames * 1000.0 / dt;
            _lastFpsTick = now;
        }

        if (GetFocusedNetworkSession() is { } session)
        {
            TelemetryFooterText.Text =
                $"Session {session.SessionId} ({session.Transport}) | Source: {_lastSourceW}×{_lastSourceH} | Rendered: {_measuredFps:F1} fps | Connected Devices: {_server.Sessions.Count}";
        }
    }

    private async Task ShutdownAsync()
    {
        _uiTimer.Stop();
        _obsWindow?.Close();
        await _mjpegServer.DisposeAsync();
        await _virtualCam.DisposeAsync();
        await _server.DisposeAsync();
        _audioMixer.Dispose();
        lock (_nativeLock)
        {
            foreach (nint ptr in _nativeSessions.Values)
            {
                NativeEngineInterop.gemm_session_destroy(ptr);
            }
            _nativeSessions.Clear();
        }
    }

    private static int GetSelectedIntTag(ComboBox combo, int fallback) =>
        combo.SelectedItem is ComboBoxItem item && int.TryParse(item.Tag?.ToString(), out int val) ? val : fallback;

    private static string GetSelectedStringTag(ComboBox combo, string fallback) =>
        (combo.SelectedItem as ComboBoxItem)?.Tag?.ToString() ?? fallback;
}
