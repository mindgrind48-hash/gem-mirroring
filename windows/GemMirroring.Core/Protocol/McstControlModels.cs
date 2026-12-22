using System.Text.Json;
using System.Text.Json.Serialization;

namespace GemMirroring.Core.Protocol;

public sealed record McstMicInfo(
    [property: JsonPropertyName("id")] string Id,
    [property: JsonPropertyName("name")] string Name,
    [property: JsonPropertyName("polar_patterns")] IReadOnlyList<string> PolarPatterns);

public sealed record McstTelemetryReport(
    [property: JsonPropertyName("device_id")] string DeviceId,
    [property: JsonPropertyName("device_name")] string DeviceName,
    [property: JsonPropertyName("model")] string Model,
    [property: JsonPropertyName("ios_version")] string IosVersion,
    [property: JsonPropertyName("mode")] string Mode,
    [property: JsonPropertyName("transport")] string Transport,
    [property: JsonPropertyName("active_mic")] string ActiveMic,
    [property: JsonPropertyName("active_polar_pattern")] string? ActivePolarPattern,
    [property: JsonPropertyName("preferred_microphone_mode")] string PreferredMicrophoneMode,
    [property: JsonPropertyName("active_microphone_mode")] string? ActiveMicrophoneMode,
    [property: JsonPropertyName("available_mics")] IReadOnlyList<McstMicInfo>? AvailableMics,
    [property: JsonPropertyName("width")] int Width = 0,
    [property: JsonPropertyName("height")] int Height = 0,
    [property: JsonPropertyName("capture_fps")] double CaptureFps = 0,
    [property: JsonPropertyName("bitrate_mbps")] double BitrateMbps = 0);

public sealed record RequestKeyframeCommand(
    [property: JsonPropertyName("command")] string Command = "request_keyframe");

public sealed record SetVideoConfigCommand(
    [property: JsonPropertyName("codec")] string Codec,
    [property: JsonPropertyName("resolution")] string Resolution,
    [property: JsonPropertyName("fps")] int Fps,
    [property: JsonPropertyName("bitrate_mbps")] int BitrateMbps,
    [property: JsonPropertyName("command")] string Command = "set_video_config");

public sealed record SetCameraCommand(
    [property: JsonPropertyName("mode")] string Mode,
    [property: JsonPropertyName("lens")] string Lens,
    [property: JsonPropertyName("zoom")] double Zoom,
    [property: JsonPropertyName("torch")] bool Torch,
    [property: JsonPropertyName("mirror_selfie")] bool MirrorSelfie,
    [property: JsonPropertyName("lock_exposure")] bool? LockExposure = null,
    [property: JsonPropertyName("lock_focus")] bool? LockFocus = null,
    [property: JsonPropertyName("command")] string Command = "set_camera");

public sealed record SetAudioCommand(
    [property: JsonPropertyName("mic_source")] string? MicSource = null,
    [property: JsonPropertyName("polar_pattern")] string? PolarPattern = null,
    [property: JsonPropertyName("app_audio_enabled")] bool? AppAudioEnabled = null,
    [property: JsonPropertyName("mic_enabled")] bool? MicEnabled = null,
    [property: JsonPropertyName("prompt_voice_isolation")] bool? PromptVoiceIsolation = null,
    [property: JsonPropertyName("command")] string Command = "set_audio");

public static class McstJson
{
    public static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };

    public static byte[] SerializeControl<T>(T command) =>
        JsonSerializer.SerializeToUtf8Bytes(command, Options);

    public static McstTelemetryReport? DeserializeTelemetry(ReadOnlySpan<byte> utf8Json) =>
        JsonSerializer.Deserialize<McstTelemetryReport>(utf8Json, Options);
}
