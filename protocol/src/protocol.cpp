#include "ss/protocol.h"

#include <algorithm>
#include <cstring>

namespace ss {
namespace {
struct W {
  std::vector<uint8_t> b;
  void u8(uint8_t v) { b.push_back(v); }
  void u16(uint16_t v) { u8(v >> 8); u8(v & 0xFF); }
  void u32(uint32_t v) { u16(v >> 16); u16(v & 0xFFFF); }
  void u64(uint64_t v) { u32(uint32_t(v >> 32)); u32(uint32_t(v)); }
  void bytes(const uint8_t* p, size_t n) { b.insert(b.end(), p, p + n); }
};
struct R {
  const std::vector<uint8_t>& b;
  size_t o = 0;
  bool ok = true;
  size_t left() const { return b.size() - o; }
  bool need(size_t n) { if (left() < n) ok = false; return ok; }
  uint8_t u8() { if (!need(1)) return 0; return b[o++]; }
  uint16_t u16() { uint16_t h = u8(); return uint16_t((h << 8) | u8()); }
  uint32_t u32() { uint32_t h = u16(); return (h << 16) | u16(); }
  uint64_t u64() { uint64_t h = u32(); return (h << 32) | u32(); }
  std::vector<uint8_t> take(size_t n) {
    if (!need(n)) return {};
    std::vector<uint8_t> v(b.begin() + o, b.begin() + o + n);
    o += n;
    return v;
  }
};
bool validCodec(uint8_t c) { return c == 1 || c == 2; }
}  // namespace

bool isKnownType(uint8_t t) {
  switch (t) {
    case 0x01: case 0x02: case 0x03: case 0x10: case 0x11: case 0x20: case 0x21:
    case 0x30: case 0x31: case 0x40: case 0x50: case 0x51: case 0x52: case 0x7F:
      return true;
  }
  return false;
}

std::vector<uint8_t> encodeFrame(Type type, uint32_t seq, uint32_t flags, const uint8_t* p, size_t n) {
  W w;
  w.u16(kMagic); w.u8(kVersion); w.u8(uint8_t(type));
  w.u32(uint32_t(n)); w.u32(seq); w.u32(flags);
  w.bytes(p, n);
  return std::move(w.b);
}

void StreamParser::feed(const uint8_t* d, size_t n) {
  if (failed_) return;
  if (off_ > 0 && off_ >= buf_.size() / 2) {  // compact
    buf_.erase(buf_.begin(), buf_.begin() + off_);
    off_ = 0;
  }
  buf_.insert(buf_.end(), d, d + n);
}

StreamParser::Status StreamParser::next(Frame& out) {
  if (failed_) return Status::Error;
  size_t avail = buf_.size() - off_;
  if (avail < kHeaderSize) return Status::NeedMore;
  const uint8_t* h = buf_.data() + off_;
  uint16_t magic = uint16_t((h[0] << 8) | h[1]);
  if (magic != kMagic) return fail("bad magic");
  if (h[2] != kVersion) return fail("unsupported version");
  if (!isKnownType(h[3])) return fail("unknown type");
  uint32_t len = (uint32_t(h[4]) << 24) | (uint32_t(h[5]) << 16) | (uint32_t(h[6]) << 8) | h[7];
  if (len > kMaxPayload) return fail("payload too large");
  uint32_t seq = (uint32_t(h[8]) << 24) | (uint32_t(h[9]) << 16) | (uint32_t(h[10]) << 8) | h[11];
  uint32_t flags = (uint32_t(h[12]) << 24) | (uint32_t(h[13]) << 16) | (uint32_t(h[14]) << 8) | h[15];
  if (avail < kHeaderSize + len) return Status::NeedMore;
  uint8_t t = h[3];
  if (seen_[t]) {
    int32_t delta = int32_t(seq - last_[t]);
    if (delta < 1 || delta > (1 << 20)) return fail("sequence out of window");
  }
  seen_[t] = true;
  last_[t] = seq;
  out.type = Type(t);
  out.seq = seq;
  out.flags = flags;
  out.payload.assign(h + kHeaderSize, h + kHeaderSize + len);
  off_ += kHeaderSize + len;
  return Status::Frame;
}

std::vector<uint8_t> encode(const Hello& m) {
  W w;
  w.u8(m.role); w.u16(m.protoMin); w.u16(m.protoMax); w.u8(m.codecMask);
  w.u16(m.maxW); w.u16(m.maxH); w.u8(m.maxFps);
  size_t n = std::min<size_t>(m.name.size(), 255);
  w.u8(uint8_t(n));
  w.bytes(reinterpret_cast<const uint8_t*>(m.name.data()), n);
  return std::move(w.b);
}
std::optional<Hello> decodeHello(const std::vector<uint8_t>& p) {
  R r{p};
  Hello m;
  m.role = r.u8(); m.protoMin = r.u16(); m.protoMax = r.u16(); m.codecMask = r.u8();
  m.maxW = r.u16(); m.maxH = r.u16(); m.maxFps = r.u8();
  uint8_t n = r.u8();
  auto s = r.take(n);
  if (!r.ok || r.left() != 0 || m.role > 1 || m.protoMin > m.protoMax) return std::nullopt;
  m.name.assign(s.begin(), s.end());
  return m;
}

std::vector<uint8_t> encode(const HelloAck& m) {
  W w;
  w.u8(m.version); w.u8(uint8_t(m.codec)); w.u16(m.width); w.u16(m.height); w.u8(m.fps); w.u32(m.bitrateKbps);
  return std::move(w.b);
}
std::optional<HelloAck> decodeHelloAck(const std::vector<uint8_t>& p) {
  R r{p};
  HelloAck m;
  m.version = r.u8();
  uint8_t c = r.u8();
  m.width = r.u16(); m.height = r.u16(); m.fps = r.u8(); m.bitrateKbps = r.u32();
  if (!r.ok || r.left() != 0 || !validCodec(c)) return std::nullopt;
  m.codec = Codec(c);
  return m;
}

std::vector<uint8_t> encode(const VideoConfig& m) {
  W w;
  w.u8(uint8_t(m.codec)); w.u16(m.width); w.u16(m.height); w.u8(m.fps); w.u8(m.rotation);
  w.u16(uint16_t(m.paramSets.size()));
  w.bytes(m.paramSets.data(), m.paramSets.size());
  return std::move(w.b);
}
std::optional<VideoConfig> decodeVideoConfig(const std::vector<uint8_t>& p) {
  R r{p};
  VideoConfig m;
  uint8_t c = r.u8();
  m.width = r.u16(); m.height = r.u16(); m.fps = r.u8(); m.rotation = r.u8();
  uint16_t n = r.u16();
  m.paramSets = r.take(n);
  if (!r.ok || r.left() != 0 || !validCodec(c) || m.rotation > 3 || m.width == 0 || m.height == 0) return std::nullopt;
  m.codec = Codec(c);
  return m;
}

std::vector<uint8_t> encode(const VideoFrame& m) {
  W w;
  w.u64(m.capturePtsNs); w.u64(m.sendTimeNs); w.u8(m.keyframe ? 1 : 0);
  w.bytes(m.data.data(), m.data.size());
  return std::move(w.b);
}
std::optional<VideoFrame> decodeVideoFrame(const std::vector<uint8_t>& p) {
  R r{p};
  VideoFrame m;
  m.capturePtsNs = r.u64(); m.sendTimeNs = r.u64();
  uint8_t k = r.u8();
  if (!r.ok || k > 1 || r.left() == 0) return std::nullopt;
  m.keyframe = k == 1;
  m.data = r.take(r.left());
  return m;
}

std::vector<uint8_t> encode(const Ping& m) { W w; w.u64(m.t1); return std::move(w.b); }
std::optional<Ping> decodePing(const std::vector<uint8_t>& p) {
  R r{p}; Ping m; m.t1 = r.u64();
  if (!r.ok || r.left() != 0) return std::nullopt;
  return m;
}
std::vector<uint8_t> encode(const Pong& m) { W w; w.u64(m.t1); w.u64(m.t2); w.u64(m.t3); return std::move(w.b); }
std::optional<Pong> decodePong(const std::vector<uint8_t>& p) {
  R r{p}; Pong m; m.t1 = r.u64(); m.t2 = r.u64(); m.t3 = r.u64();
  if (!r.ok || r.left() != 0) return std::nullopt;
  return m;
}

std::vector<uint8_t> encode(const Bye& m) {
  W w; w.u16(m.code);
  w.bytes(reinterpret_cast<const uint8_t*>(m.message.data()), std::min<size_t>(m.message.size(), 1024));
  return std::move(w.b);
}
std::optional<Bye> decodeBye(const std::vector<uint8_t>& p) {
  R r{p}; Bye m; m.code = r.u16();
  if (!r.ok) return std::nullopt;
  auto s = r.take(r.left());
  m.message.assign(s.begin(), s.end());
  return m;
}

}  // namespace ss
