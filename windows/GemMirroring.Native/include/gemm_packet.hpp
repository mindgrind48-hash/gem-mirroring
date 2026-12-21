#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gemm {

constexpr uint32_t kMagic = 0x47454D4Du; // "GEMM"
constexpr uint8_t kProtocolVersion = 1u;
constexpr std::size_t kHeaderByteSize = 28u;
constexpr uint32_t kMaxControlPayloadBytes = 65536u;
constexpr uint32_t kMaxMediaPayloadBytes = 4194304u;

enum class MessageType : uint8_t {
    ControlJson = 0x01,
    VideoFrame = 0x02,
    AudioApp = 0x03,
    AudioMic = 0x04,
    HeartbeatPing = 0x05,
    HeartbeatPong = 0x06,
    TransportProbe = 0x07
};

enum class PacketFlags : uint16_t {
    None = 0,
    Keyframe = 1u << 0,
    CodecConfig = 1u << 1,
    Fragmented = 1u << 2,
    LastFragment = 1u << 3,
    Discontinuity = 1u << 4,
    AudioFormatChanged = 1u << 5
};

enum class ParseError {
    TruncatedHeader,
    InvalidMagic,
    UnsupportedVersion,
    UnknownMessageType,
    PayloadTooLarge
};

struct PacketHeader {
    uint8_t version = kProtocolVersion;
    MessageType message_type = MessageType::ControlJson;
    uint16_t flags = 0;
    uint32_t stream_id = 0;
    uint32_t sequence_number = 0;
    uint64_t pts_micros = 0;
    uint32_t payload_length = 0;

    bool operator==(const PacketHeader&) const = default;
};

struct DecodeResult {
    std::optional<PacketHeader> header;
    std::optional<ParseError> error;
};

namespace detail {

inline void write_be16(uint8_t* dst, uint16_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 8) & 0xFFu);
    dst[1] = static_cast<uint8_t>(val & 0xFFu);
}

inline void write_be32(uint8_t* dst, uint32_t val) noexcept {
    dst[0] = static_cast<uint8_t>((val >> 24) & 0xFFu);
    dst[1] = static_cast<uint8_t>((val >> 16) & 0xFFu);
    dst[2] = static_cast<uint8_t>((val >> 8) & 0xFFu);
    dst[3] = static_cast<uint8_t>(val & 0xFFu);
}

inline void write_be64(uint8_t* dst, uint64_t val) noexcept {
    write_be32(dst, static_cast<uint32_t>((val >> 32) & 0xFFFFFFFFu));
    write_be32(dst + 4, static_cast<uint32_t>(val & 0xFFFFFFFFu));
}

inline uint16_t read_be16(const uint8_t* src) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(src[0]) << 8) | src[1]);
}

inline uint32_t read_be32(const uint8_t* src) noexcept {
    return (static_cast<uint32_t>(src[0]) << 24) |
           (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8) |
           static_cast<uint32_t>(src[3]);
}

inline uint64_t read_be64(const uint8_t* src) noexcept {
    return (static_cast<uint64_t>(read_be32(src)) << 32) |
           static_cast<uint64_t>(read_be32(src + 4));
}

inline bool is_valid_message_type(uint8_t raw) noexcept {
    return raw >= static_cast<uint8_t>(MessageType::ControlJson) &&
           raw <= static_cast<uint8_t>(MessageType::TransportProbe);
}

inline uint32_t max_payload_for(MessageType type) noexcept {
    return type == MessageType::ControlJson ? kMaxControlPayloadBytes : kMaxMediaPayloadBytes;
}

} // namespace detail

inline std::optional<std::array<uint8_t, kHeaderByteSize>> encode_header(const PacketHeader& hdr) noexcept {
    if (hdr.version != kProtocolVersion) {
        return std::nullopt;
    }
    if (hdr.payload_length > detail::max_payload_for(hdr.message_type)) {
        return std::nullopt;
    }

    std::array<uint8_t, kHeaderByteSize> out{};
    detail::write_be32(out.data() + 0, kMagic);
    out[4] = hdr.version;
    out[5] = static_cast<uint8_t>(hdr.message_type);
    detail::write_be16(out.data() + 6, hdr.flags);
    detail::write_be32(out.data() + 8, hdr.stream_id);
    detail::write_be32(out.data() + 12, hdr.sequence_number);
    detail::write_be64(out.data() + 16, hdr.pts_micros);
    detail::write_be32(out.data() + 24, hdr.payload_length);
    return out;
}

inline DecodeResult decode_header(std::span<const uint8_t> bytes) noexcept {
    if (bytes.size() < kHeaderByteSize) {
        return {std::nullopt, ParseError::TruncatedHeader};
    }

    if (detail::read_be32(bytes.data()) != kMagic) {
        return {std::nullopt, ParseError::InvalidMagic};
    }

    const uint8_t version = bytes[4];
    if (version != kProtocolVersion) {
        return {std::nullopt, ParseError::UnsupportedVersion};
    }

    const uint8_t raw_type = bytes[5];
    if (!detail::is_valid_message_type(raw_type)) {
        return {std::nullopt, ParseError::UnknownMessageType};
    }

    const auto type = static_cast<MessageType>(raw_type);
    const uint32_t payload_len = detail::read_be32(bytes.data() + 24);
    if (payload_len > detail::max_payload_for(type)) {
        return {std::nullopt, ParseError::PayloadTooLarge};
    }

    PacketHeader hdr{};
    hdr.version = version;
    hdr.message_type = type;
    hdr.flags = detail::read_be16(bytes.data() + 6);
    hdr.stream_id = detail::read_be32(bytes.data() + 8);
    hdr.sequence_number = detail::read_be32(bytes.data() + 12);
    hdr.pts_micros = detail::read_be64(bytes.data() + 16);
    hdr.payload_length = payload_len;
    return {hdr, std::nullopt};
}

} // namespace gemm
