// Screen-share streaming protocol v1 (see docs/03-protocol-draft.md). Portable C++17, no dependencies.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ss {

constexpr uint16_t kMagic = 0x5353;
constexpr uint8_t kVersion = 1;
constexpr size_t kHeaderSize = 16;
constexpr uint32_t kMaxPayload = 16u * 1024u * 1024u;

enum class Type : uint8_t {
  Hello = 0x01, HelloAck = 0x02, Auth = 0x03,
  VideoConfig = 0x10, VideoFrame = 0x11,
  AudioConfig = 0x20, AudioFrame = 0x21,
  Ping = 0x30, Pong = 0x31, Stats = 0x40,
  RequestKeyframe = 0x50, SetQuality = 0x51, Orientation = 0x52,
  Bye = 0x7F
};
enum class Codec : uint8_t { H264 = 1, HEVC = 2 };

bool isKnownType(uint8_t t);

struct Frame {
  Type type{};
  uint32_t seq = 0;
  uint32_t flags = 0;
  std::vector<uint8_t> payload;
};

std::vector<uint8_t> encodeFrame(Type type, uint32_t seq, uint32_t flags,
                                 const uint8_t* payload, size_t n);
inline std::vector<uint8_t> encodeFrame(Type t, uint32_t seq, const std::vector<uint8_t>& p) {
  return encodeFrame(t, seq, 0, p.data(), p.size());
}

// Incremental, validating parser. Once it reports Error it stays in Error (caller must drop the connection).
class StreamParser {
 public:
  enum class Status { NeedMore, Frame, Error };
  void feed(const uint8_t* data, size_t n);
  Status next(Frame& out);
  const std::string& error() const { return err_; }

 private:
  Status fail(const char* m) { err_ = m; failed_ = true; return Status::Error; }
  std::vector<uint8_t> buf_;
  size_t off_ = 0;
  bool failed_ = false;
  std::string err_;
  bool seen_[256] = {};
  uint32_t last_[256] = {};
};

// ---- payloads ----
struct Hello {
  uint8_t role = 0;          // 0 = sender (phone), 1 = receiver (PC)
  uint16_t protoMin = 1, protoMax = 1;
  uint8_t codecMask = 0;     // bit0 H264, bit1 HEVC
  uint16_t maxW = 0, maxH = 0;
  uint8_t maxFps = 0;
  std::string name;          // <= 255 bytes
};
struct HelloAck {
  uint8_t version = 1;
  Codec codec = Codec::H264;
  uint16_t width = 0, height = 0;
  uint8_t fps = 0;
  uint32_t bitrateKbps = 0;
};
struct VideoConfig {
  Codec codec = Codec::H264;
  uint16_t width = 0, height = 0;
  uint8_t fps = 0;
  uint8_t rotation = 0;      // 0..3 = 0/90/180/270 degrees
  std::vector<uint8_t> paramSets;  // Annex B SPS/PPS(/VPS)
};
struct VideoFrame {
  uint64_t capturePtsNs = 0;  // sender monotonic clock
  uint64_t sendTimeNs = 0;    // sender monotonic clock at send
  bool keyframe = false;
  std::vector<uint8_t> data;  // one access unit, Annex B
};
struct Ping { uint64_t t1 = 0; };
struct Pong { uint64_t t1 = 0, t2 = 0, t3 = 0; };
struct Bye { uint16_t code = 0; std::string message; };

std::vector<uint8_t> encode(const Hello&);
std::vector<uint8_t> encode(const HelloAck&);
std::vector<uint8_t> encode(const VideoConfig&);
std::vector<uint8_t> encode(const VideoFrame&);
std::vector<uint8_t> encode(const Ping&);
std::vector<uint8_t> encode(const Pong&);
std::vector<uint8_t> encode(const Bye&);

std::optional<Hello> decodeHello(const std::vector<uint8_t>&);
std::optional<HelloAck> decodeHelloAck(const std::vector<uint8_t>&);
std::optional<VideoConfig> decodeVideoConfig(const std::vector<uint8_t>&);
std::optional<VideoFrame> decodeVideoFrame(const std::vector<uint8_t>&);
std::optional<Ping> decodePing(const std::vector<uint8_t>&);
std::optional<Pong> decodePong(const std::vector<uint8_t>&);
std::optional<Bye> decodeBye(const std::vector<uint8_t>&);

}  // namespace ss
