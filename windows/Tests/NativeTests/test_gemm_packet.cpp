#include "gemm_packet.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace {

constexpr std::array<uint8_t, gemm::kHeaderByteSize> kGoldenBytes = {
    0x47, 0x45, 0x4D, 0x4D, // magic "GEMM"
    0x01,                   // version 1
    0x02,                   // VideoFrame
    0x00, 0x01,             // Keyframe
    0x00, 0x00, 0x00, 0x01, // streamId 1
    0x00, 0x00, 0x00, 0x2A, // sequenceNumber 42
    0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x42, 0x40, // ptsMicros 1_000_000
    0x00, 0x00, 0x04, 0x00  // payloadLength 1024
};

} // namespace

TEST(GemmPacketHeaderTest, EncodeMatchesGoldenVector) {
    gemm::PacketHeader hdr{};
    hdr.version = gemm::kProtocolVersion;
    hdr.message_type = gemm::MessageType::VideoFrame;
    hdr.flags = static_cast<uint16_t>(gemm::PacketFlags::Keyframe);
    hdr.stream_id = 1;
    hdr.sequence_number = 42;
    hdr.pts_micros = 1000000ULL;
    hdr.payload_length = 1024;

    const auto encoded = gemm::encode_header(hdr);
    ASSERT_TRUE(encoded.has_value());
    EXPECT_EQ(*encoded, kGoldenBytes);
}

TEST(GemmPacketHeaderTest, DecodeGoldenVector) {
    const auto result = gemm::decode_header(kGoldenBytes);
    ASSERT_FALSE(result.error.has_value());
    ASSERT_TRUE(result.header.has_value());

    EXPECT_EQ(result.header->version, 1u);
    EXPECT_EQ(result.header->message_type, gemm::MessageType::VideoFrame);
    EXPECT_EQ(result.header->flags, static_cast<uint16_t>(gemm::PacketFlags::Keyframe));
    EXPECT_EQ(result.header->stream_id, 1u);
    EXPECT_EQ(result.header->sequence_number, 42u);
    EXPECT_EQ(result.header->pts_micros, 1000000ULL);
    EXPECT_EQ(result.header->payload_length, 1024u);
}

TEST(GemmPacketHeaderTest, RejectsInvalidMagic) {
    auto corrupted = kGoldenBytes;
    corrupted[0] = 0x00;

    const auto result = gemm::decode_header(corrupted);
    EXPECT_FALSE(result.header.has_value());
    ASSERT_TRUE(result.error.has_value());
    EXPECT_EQ(*result.error, gemm::ParseError::InvalidMagic);
}

TEST(GemmPacketHeaderTest, RejectsOversizedControlPayload) {
    gemm::PacketHeader hdr{};
    hdr.message_type = gemm::MessageType::ControlJson;
    hdr.payload_length = gemm::kMaxControlPayloadBytes + 1;

    EXPECT_FALSE(gemm::encode_header(hdr).has_value());
}
