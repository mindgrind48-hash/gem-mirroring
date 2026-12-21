using System.Text.Json.Serialization;

namespace GemMirroring.Core.Protocol;

public sealed record GemmControlEnvelope<TPayload>(
    [property: JsonPropertyName("protocolVersion")] string ProtocolVersion,
    [property: JsonPropertyName("messageId")] string MessageId,
    [property: JsonPropertyName("sessionId")] string? SessionId,
    [property: JsonPropertyName("type")] string Type,
    [property: JsonPropertyName("timestampMicros")] ulong TimestampMicros,
    [property: JsonPropertyName("payload")] TPayload Payload);

public sealed record GemmStreamConfiguration(
    [property: JsonPropertyName("mode")] string Mode,
    [property: JsonPropertyName("codec")] string Codec,
    [property: JsonPropertyName("targetWidth")] int TargetWidth,
    [property: JsonPropertyName("targetHeight")] int TargetHeight,
    [property: JsonPropertyName("targetFps")] int TargetFps,
    [property: JsonPropertyName("targetBitrateBps")] int TargetBitrateBps,
    [property: JsonPropertyName("qualityPreset")] string QualityPreset);

public sealed record GemmTelemetryReport(
    [property: JsonPropertyName("sessionId")] string SessionId,
    [property: JsonPropertyName("activeTransport")] string ActiveTransport,
    [property: JsonPropertyName("captureFps")] double CaptureFps,
    [property: JsonPropertyName("receivedFps")] double ReceivedFps,
    [property: JsonPropertyName("displayFps")] double DisplayFps,
    [property: JsonPropertyName("droppedFrames")] long DroppedFrames,
    [property: JsonPropertyName("videoBitrateBps")] long VideoBitrateBps,
    [property: JsonPropertyName("networkRttMs")] double NetworkRttMs);
