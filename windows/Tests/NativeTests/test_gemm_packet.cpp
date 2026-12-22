#include "mcst_packet.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace {

constexpr std::array<uint8_t, mcst::kHeaderByteSize> kGoldenBytes = {
    0x4D, 0x43, 0x53, 0x54, // "MCST"
    0x02,                   // version 2
    0x02,                   // HEVC
    0x00, 0x05,             // flags: rotation 1 (90 CW) | keyframe (0x0004)
    0x0B, 0x34,             // width 2868
    0x05, 0x28,             // height 1320
    0x00, 0x00, 0x10, 0x00, // payload_len 4096
    0x00, 0x00, 0x00, 0x00, 0x49, 0x96, 0x02, 0xD2 // timestamp_ms 1234567890
};

} // namespace

TEST(McstPacketHeaderTest, EncodeMatchesGoldenVector) {
    mcst::PacketHeader hdr{};
    hdr.version = mcst::kProtocolVersion;
    hdr.packet_type = mcst::PacketType::Hevc;
    hdr.flags = static_cast<uint16_t>(mcst::Rotation::Deg90Cw) |
                static_cast<uint16_t>(mcst::PacketFlags::Keyframe);
    hdr.width = 2868;
    hdr.height = 1320;
    hdr.payload_length = 4096;
    hdr.timestamp_ms = 1234567890ULL;

    const auto encoded = mcst::encode_header(hdr);
    ASSERT_TRUE(encoded.has_value());
    EXPECT_EQ(*encoded, kGoldenBytes);
}

TEST(McstPacketHeaderTest, DecodeGoldenVector) {
    const auto result = mcst::decode_header(kGoldenBytes);
    ASSERT_FALSE(result.error.has_value());
    ASSERT_TRUE(result.header.has_value());

    EXPECT_EQ(result.header->version, 2u);
    EXPECT_EQ(result.header->packet_type, mcst::PacketType::Hevc);
    EXPECT_EQ(result.header->flags & 0x3u, 1u);
    EXPECT_NE(result.header->flags & static_cast<uint16_t>(mcst::PacketFlags::Keyframe), 0u);
    EXPECT_EQ(result.header->width, 2868u);
    EXPECT_EQ(result.header->height, 1320u);
    EXPECT_EQ(result.header->payload_length, 4096u);
    EXPECT_EQ(result.header->timestamp_ms, 1234567890ULL);
}

TEST(McstPacketHeaderTest, RejectsInvalidMagic) {
    auto corrupted = kGoldenBytes;
    corrupted[0] = 0x00;

    const auto result = mcst::decode_header(corrupted);
    EXPECT_FALSE(result.header.has_value());
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(*result.error, mcst::ParseError::InvalidMagic);
}

TEST(McstPacketHeaderTest, RejectsOversizedControlPayload) {
    mcst::PacketHeader hdr{};
    hdr.packet_type = mcst::PacketType::ControlJson;
    hdr.payload_length = mcst::kMaxControlPayloadBytes + 1u;

    EXPECT_FALSE(mcst::encode_header(hdr).has_value());
}
