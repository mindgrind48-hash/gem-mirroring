# GEMM v1 — Gem Mirroring Wire & Control Protocol Specification

* **Protocol Identifier:** `GEMM` (`0x47454D4D`)
* **Major Version:** `1`
* **Status:** Milestone 1 Baseline
* **Transports Supported:** USB Loopback TCP Tunnel (`usbmuxd`), Wi-Fi TLS 1.3 over TCP, Wi-Fi DTLS-Encrypted UDP

---

## 1. Design Goals

1. **Single Framing Format Across USB and Wi-Fi:** Both TCP stream transports and UDP datagram transports share the exact same 28-byte big-endian binary header.
2. **Low-Latency Media First:** Zero variable-length header parsing on the video/audio hot path, 64-bit microsecond presentation timestamps, and explicit keyframe/config flags.
3. **Platform Cryptography Only:** No custom ciphers, hand-rolled AEAD constructions, or homegrown key exchange. All confidentiality and integrity rely on Apple `Network.framework` / `Security.framework` / `CryptoKit` and Windows Schannel / OpenSSL 3.x / DPAPI.
4. **Deterministic Bounds:** Hard packet size ceilings and bounded queue rules prevent memory exhaustion inside iOS extensions and Windows decoders.

---

## 2. Fixed Binary Packet Header (28 Bytes, Big-Endian)

All multi-byte integers are encoded in **network byte order (Big-Endian)**.

| Offset | Size (Bytes) | Type | Field | Description |
|---:|---:|---|---|---|
| `0` | `4` | `uint32` | `magic` | Must equal `0x47454D4D` (ASCII `"GEMM"`). |
| `4` | `1` | `uint8` | `version` | Protocol major version. Must equal `1` for GEMM v1. |
| `5` | `1` | `uint8` | `messageType` | Packet class identifier (see Section 3). |
| `6` | `2` | `uint16` | `flags` | Bitmask flags (see Section 4). |
| `8` | `4` | `uint32` | `streamId` | Logical stream channel ID (see Section 5). |
| `12` | `4` | `uint32` | `sequenceNumber` | Monotonically increasing unsigned 32-bit counter scoped per `streamId` (wraps modulo $2^{32}$). |
| `16` | `8` | `uint64` | `ptsMicros` | Presentation timestamp in microseconds relative to session monotonic clock (`0` for non-timed control packets). |
| `24` | `4` | `uint32` | `payloadLength` | Exact length in bytes of the payload immediately following this 28-byte header. |

### Golden Reference Test Vector (28 Bytes)
Parameters: `magic=0x47454D4D`, `version=1`, `messageType=0x02` (`VideoFrame`), `flags=0x0001` (`Keyframe`), `streamId=1`, `sequenceNumber=42`, `ptsMicros=1000000`, `payloadLength=1024`.

~~~text
47 45 4D 4D 01 02 00 01 00 00 00 01 00 00 00 2A
00 00 00 00 00 0F 42 40 00 00 04 00
~~~

All Swift, C#, and C++20 unit test suites must verify byte-exact serialization and deserialization of this vector.

---

## 3. Message Types (`messageType`)

| Value | Name | Payload Format |
|---:|---|---|
| `0x01` | `ControlJson` | UTF-8 JSON object conforming to `control-message.schema.json`. |
| `0x02` | `VideoFrame` | Annex-B H.264 or HEVC access unit (or fragment when `Fragmented` flag is set). |
| `0x03` | `AudioApp` | Encoded application audio frame (Opus 48 kHz or AAC-LC) with 8-byte audio subheader. |
| `0x04` | `AudioMic` | Encoded microphone audio frame (Opus 48 kHz or AAC-LC) with 8-byte audio subheader. |
| `0x05` | `HeartbeatPing` | 8-byte big-endian `uint64` sender monotonic timestamp (microseconds). |
| `0x06` | `HeartbeatPong` | 16-byte payload: echoed 8-byte ping timestamp + 8-byte responder timestamp (microseconds). |
| `0x07` | `TransportProbe` | 16-byte payload: `sessionId` hash prefix + probe nonce for hybrid transport verification. |

---

## 4. Header Flags (`flags` Bitmask)

| Bit | Mask | Name | Meaning |
|---:|---:|---|---|
| `0` | `0x0001` | `Keyframe` | Video payload contains an IDR / random-access sync frame. |
| `1` | `0x0002` | `CodecConfig` | Video payload carries SPS/PPS (H.264) or VPS/SPS/PPS (HEVC) parameter sets. |
| `2` | `0x0004` | `Fragmented` | Payload begins with a 4-byte Fragment Header (`uint16 fragmentIndex`, `uint16 fragmentCount`). |
| `3` | `0x0008` | `LastFragment` | Final fragment of a fragmented access unit. |
| `4` | `0x0010` | `Discontinuity` | Preceding frames were intentionally dropped due to backpressure or format switch; decoder should await keyframe if needed. |
| `5` | `0x0020` | `AudioFormatChanged` | Indicates sample rate or channel count changed (e.g., BGMI VoIP switch); receiver must reinitialize resampler. |
| `6..15` | `0xFFC0` | Reserved | Must be `0` in GEMM v1; receivers ignore unknown reserved bits in minor revisions. |

---

## 5. Stream Identifiers (`streamId`)

| Stream ID | Assignment |
|---:|---|
| `0` | Session Control, Pairing, Telemetry, Heartbeats |
| `1` | Screen Mirroring Video (`ScreenCaptureKit` / `ReplayKit`) |
| `2` | Phone Camera Studio Video (`AVFoundation`) |
| `3` | Application Audio (`audioApp`) |
| `4` | Microphone Audio (`audioMic`) |

---

## 6. Media Subheaders

### 6.1 Video Payload (`messageType = 0x02`)
* Encoded elementary stream in **Annex-B** byte-stream format (`0x00 00 00 01` start codes) for uniform compatibility across `VideoToolbox` (converted from AVCC/HVCC length prefixes), `NVDEC`, `FFmpeg`, and `MP4` muxing.
* Every IDR frame (`Keyframe` flag set) **must** prepend current SPS/PPS (H.264) or VPS/SPS/PPS (HEVC) and also set `CodecConfig`, allowing instant recovery after Wi-Fi packet loss or USB-to-Wi-Fi transport switching.
* B-frames are **forbidden** (`ptsMicros == dtsMicros`) so receivers never buffer frames for reordering.

### 6.2 Audio Subheader (`messageType = 0x03` or `0x04`)
First 8 bytes of payload (Big-Endian):
* Byte `0` (`uint8`): `codec` (`1 = Opus`, `2 = AAC-LC`, `3 = PCM_S16LE` diagnostic only)
* Byte `1` (`uint8`): `channels` (`1 = Mono`, `2 = Stereo`)
* Bytes `2..3` (`uint16`): `sampleRateHzDiv100` (e.g., `480` = 48,000 Hz, `441` = 44,100 Hz, `160` = 16,000 Hz)
* Bytes `4..5` (`uint16`): `frameSamplesPerChannel` (e.g., `480` for 10 ms @ 48 kHz Opus)
* Bytes `6..7` (`uint16`): `reserved` (`0`)
* Bytes `8..N`: Raw encoded audio frame bytes.

---

## 7. Transport Security, Pairing & Authentication

1. **Transport Encryption (Mandatory on Wi-Fi, Recommended on USB):**
   * **Control & TCP Media:** TLS 1.3 via `Network.framework` (`NWProtocolTLS`) on iOS and Schannel / `.NET SslStream` on Windows.
   * **UDP Media (Wi-Fi Low-Latency Mode):** DTLS 1.2+ / DTLS 1.3 via platform TLS/OpenSSL 3.x bindings.
2. **Device Identity & Pairing (TOFU + PIN Verification):**
   * On first launch, both iOS and Windows generate a persistent local ECDSA P-256 identity keypair and self-signed certificate stored in **iOS Keychain** (`kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly`) and **Windows DPAPI / Credential Manager**.
   * During pairing, Windows displays a 6-digit one-time pairing code (and QR payload containing IP, port, certificate SHA-256 fingerprint, and one-time nonce).
   * After verifying the code via `pair_request` / `pair_response` over TLS, both endpoints pin the peer certificate's SHA-256 fingerprint (`peerFingerprint`). Subsequent sessions authenticate mutually using pinned TLS certificates without re-entering a PIN.
3. **Zero Cloud Dependency:** No pairing tokens, telemetry, or media ever leave the local USB link or local subnet.

---

## 8. Session Lifecycle, Heartbeats & Hybrid Transport Switching

1. **Handshake:**
   * Client connects over TLS -> sends `hello` (`protocolVersion`, `deviceId`, `appVersion`, `capabilities`).
   * Host validates version compatibility and pinned fingerprint -> replies `hello_ack` (`sessionId`, negotiated `selectedProfile`, server capabilities).
2. **Heartbeats & Disconnect Detection:**
   * Host sends `HeartbeatPing` every `1000 ms`; peer replies immediately with `HeartbeatPong`.
   * If `3000 ms` elapse without any packet or pong, transport enters `Degraded`; at `5000 ms`, transport transitions to `Disconnected` and triggers automatic reconnection or hybrid failover.
3. **Hybrid Transport Switch (`transport_switch_prepare` -> `transport_switch_commit`):**
   * Windows establishes the secondary transport (e.g., newly plugged USB tunnel) and authenticates using the active `sessionId` and pinned certificate.
   * Windows sends `transport_switch_prepare` on the new transport and requests an immediate IDR keyframe (`request_keyframe`).
   * iOS begins emitting media starting with an IDR frame on the new transport.
   * Upon decoding the first valid IDR frame on the new transport, Windows sends `transport_switch_commit` and closes the old media transport cleanly.

---

## 9. Maximum Packet & Queue Size Limits

| Parameter | Limit | Rationale |
|---|---:|---|
| Fixed Header Size | `28 bytes` | Constant O(1) parse |
| Max Control JSON Payload | `65,536 bytes` (64 KiB) | Prevents control-plane memory abuse |
| Recommended Max UDP Datagram | `1,200 bytes` (including 28-byte header) | Avoids IPv4/IPv6 LAN MTU fragmentation |
| Max Single TCP Media Packet | `4,194,304 bytes` (4 MiB) | Hard ceiling for 4K IDR frame; larger frames rejected with `PAYLOAD_TOO_LARGE` |
| iOS Capture/Encode Queue Depth | `2 frames` (drop-oldest) | Enforces low latency and <50 MB ReplayKit extension budget |
| Windows Low-Latency Decode Queue | `2 frames` (drop-non-reference / request IDR on overflow) | Bounds latency and VRAM usage |
| Windows Recorder Input Queue | `30 frames` (~0.5 s at 60 FPS) | Bounded ring buffer; drops & logs warning rather than growing RAM unbounded |

---

## 10. Version Compatibility Rules

* **Major Version (`header.version`):** Must match exactly (`1`). If an endpoint receives an unsupported major version, it returns an `error` control message (`UNSUPPORTED_PROTOCOL_VERSION`) and closes the connection cleanly.
* **Minor Extensions:** Added JSON fields in `control-message.schema.json` must be optional; receivers must ignore unknown optional fields when `protocolMinor` differs within major version `1`.
