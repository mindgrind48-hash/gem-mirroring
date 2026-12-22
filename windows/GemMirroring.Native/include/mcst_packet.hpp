#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace mcst {

constexpr uint32_t kMagic = 0x4D435354u; // "MCST"
constexpr uint8_t kProtocolVersion = 2u;
constexpr std::size_t kHeaderByteSize = 24u;
constexpr uint32_t kMaxControlPayloadBytes = 256u * 1024u;
constexpr uint32_t kMaxMediaPayloadBytes = 16u * 1024u * 1024u;

enum class PacketType : uint8_t {
    H264 = 1,
    Hevc = 2,
    PcmAudio = 3,
    TelemetryJson = 4,
    ControlJson = 5,
    Heartbeat = 6
};

enum class Rotation : uint8_t {
    Deg0 = 0,
    Deg90Cw = 1,
    Deg180 = 2,
    Deg90Ccw = 3
};

enum class PacketFlags : uint16_t {
    None = 0,
    RotationMask = 0x0003u,
    Keyframe = 1u << 2,
    CameraMode = 1u << 3,
    MirrorHorizontal = 1u << 4,
    AppAudio = 1u << 5
};

enum class ParseError {
    TruncatedHeader,
    InvalidMagic,
    UnsupportedVersion,
    UnknownPacketType,
    PayloadTooLarge
};

struct PacketHeader {
    uint8_t version = kProtocolVersion;
    PacketType packet_type = PacketType::H264;
    uint16_t flags = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint32_t payload_length = 0;
    uint64_t timestamp_ms = 0;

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

inline bool is_valid_packet_type(uint8_t raw) noexcept {
    return raw >= static_cast<uint8_t>(PacketType::H264) &&
           raw <= static_cast<uint8_t>(PacketType::Heartbeat);
}

inline uint32_t max_payload_for(PacketType type) noexcept {
    return (type == PacketType::ControlJson || type == PacketType::TelemetryJson)
        ? kMaxControlPayloadBytes
        : kMaxMediaPayloadBytes;
}

} // namespace detail

inline std::optional<std::array<uint8_t, kHeaderByteSize>> encode_header(const PacketHeader& hdr) noexcept {
    if (hdr.version != kProtocolVersion) {
        return std::nullopt;
    }
    if (hdr.payload_length > detail::max_payload_for(hdr.packet_type)) {
        return std::nullopt;
    }

    std::array<uint8_t, kHeaderByteSize> out{};
    detail::write_be32(out.data() + 0, kMagic);
    out[4] = hdr.version;
    out[5] = static_cast<uint8_t>(hdr.packet_type);
    detail::write_be16(out.data() + 6, hdr.flags);
    detail::write_be16(out.data() + 8, hdr.width);
    detail::write_be16(out.data() + 10, hdr.height);
    detail::write_be32(out.data() + 12, hdr.payload_length);
    detail::write_be64(out.data() + 16, hdr.timestamp_ms);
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
    if (!detail::is_valid_packet_type(raw_type)) {
        return {std::nullopt, ParseError::UnknownPacketType};
    }

    const auto type = static_cast<PacketType>(raw_type);
    const uint32_t payload_len = detail::read_be32(bytes.data() + 12);
    if (payload_len > detail::max_payload_for(type)) {
        return {std::nullopt, ParseError::PayloadTooLarge};
    }

    PacketHeader hdr{};
    hdr.version = version;
    hdr.packet_type = type;
    hdr.flags = detail::read_be16(bytes.data() + 6);
    hdr.width = detail::read_be16(bytes.data() + 8);
    hdr.height = detail::read_be16(bytes.data() + 10);
    hdr.payload_length = payload_len;
    hdr.timestamp_ms = detail::read_be64(bytes.data() + 16);
    return {hdr, std::nullopt};
}

} // namespace mcst
