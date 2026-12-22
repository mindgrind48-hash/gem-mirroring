# Gem Mirroring Wire Protocol (`MCST` v2)

* **Protocol Identifier:** `MCST` (`0x4D435354`)
* **Version:** `2`
* **Scope:** Local-only zero-cloud transport over USB (`usbmuxd`) and LAN Wi-Fi.

---

## 1. Ports & Discovery

| Port | Protocol | Direction | Purpose |
|---:|---|---|---|
| `55555` | TCP | Windows (`usbmuxd` forward) → iOS (`NWListener`) | USB wired mirroring/webcam/audio/control |
| `55556` | TCP | iOS (outbound) → Windows (`TcpListener`) | Wi-Fi LAN mirroring/webcam/audio/control |
| `55557` | UDP | iOS ↔ Windows LAN broadcast / QR pairing | PC auto-discovery & pairing beacon |
| `18080` | HTTP | Localhost (`127.0.0.1`) | OBS Browser Source (`/`) & MJPEG (`/stream.mjpg`) |

**Hybrid Failover:** When both USB (`:55555`) and Wi-Fi (`:55556`) are available, iOS and Windows prefer USB automatically and seamlessly fail over to Wi-Fi if the USB cable is unplugged.

---

## 2. Binary Packet Header (24 Bytes, Big-Endian: `!4sBBHHHIQ`)

All multi-byte integer fields are encoded in network byte order (big-endian).

| Offset | Size | Struct | Type | Field | Description |
|---:|---:|---|---|---|---|
| `0` | `4` | `4s` | `char[4]` | `magic` | Must equal `"MCST"` (`0x4D435354`). |
| `4` | `1` | `B` | `uint8` | `version` | Must equal `2`. |
| `5` | `1` | `B` | `uint8` | `packet_type` | Packet type (`1`–`6`). |
| `6` | `2` | `H` | `uint16` | `flags` | Bitfield (rotation, keyframe, camera mode, mirror, app audio). |
| `8` | `2` | `H` | `uint16` | `width` | Frame width in pixels (`0` for non-video packets). |
| `10` | `2` | `H` | `uint16` | `height` | Frame height in pixels (`0` for non-video packets). |
| `12` | `4` | `I` | `uint32` | `payload_len` | Payload length in bytes immediately following this 24-byte header. |
| `16` | `8` | `Q` | `uint64` | `timestamp_ms` | Sender monotonic timestamp in milliseconds. |

### Golden Reference Vector (24 Bytes)
`magic="MCST"`, `version=2`, `packet_type=2` (HEVC), `flags=0x0005` (`rotation=1` (90° CW) | `is_keyframe`), `width=2868`, `height=1320`, `payload_len=4096`, `timestamp_ms=1234567890`:

```text
4D 43 53 54 02 02 00 05 0B 34 05 28 00 00 10 00
00 00 00 00 49 96 02 D2
```

All Swift, C#, and C++ unit tests verify byte-exact serialization and deserialization of this vector.

---

## 3. Packet Types (`packet_type`)

| Value | Name | Payload |
|---:|---|---|
| `1` | `H264` | H.264 Annex-B elementary access unit (`0x00000001` start codes; SPS+PPS prefixed on every IDR). |
| `2` | `HEVC` | H.265/HEVC Annex-B elementary access unit (`0x00000001` start codes; VPS+SPS+PPS prefixed on every IDR). |
| `3` | `PcmAudio` | 8-byte big-endian `!IHH` subheader (`sample_rate`, `channels`, `bit_depth=16`) + interleaved **16-bit little-endian PCM**. |
| `4` | `TelemetryJson` | UTF-8 JSON telemetry object (`telemetry.schema.json`). |
| `5` | `ControlJson` | UTF-8 JSON bidirectional control command (`control-message.schema.json`). |
| `6` | `Heartbeat` | Empty (`0` bytes) or 8-byte big-endian `uint64` echo timestamp for RTT estimation. |

---

## 4. Flags Bitfield (`flags`)

| Bits | Mask | Name | Meaning |
|---:|---:|---|---|
| `0–1` | `0x0003` | `rotation` | Authoritative `CGImagePropertyOrientation` rotation: `0`=0° (`.up`), `1`=90° CW (`.right`), `2`=180° (`.down`), `3`=90° CCW / 270° CW (`.left`). |
| `2` | `0x0004` | `is_keyframe` | Video frame is an IDR random-access sync point carrying SPS/PPS/(VPS). |
| `3` | `0x0008` | `is_camera_mode` | `1` when originating from `AVCaptureSession` 4K Webcam mode; `0` for `ScreenCaptureKit` mirroring. |
| `4` | `0x0010` | `mirror_horizontal` | `1` to mirror horizontally (e.g., Front selfie camera). |
| `5` | `0x0020` | `is_app_audio` | `1` for ScreenCaptureKit app/game audio; `0` for iPhone microphone audio. |
| `6–15` | `0xFFC0` | `reserved` | Must be `0` in `MCST` v2. |

---

## 5. Audio Subheader (`packet_type = 3`, `!IHH`)

| Offset | Size | Struct | Field | Description |
|---:|---:|---|---|---|
| `0` | `4` | `I` | `sample_rate` | Sample rate in Hz (e.g., `48000`, `44100`, `16000`). |
| `4` | `2` | `H` | `channels` | Channel count (`1` = mono, `2` = stereo). |
| `6` | `2` | `H` | `bit_depth` | Must be `16` (signed 16-bit little-endian interleaved PCM). |
| `8` | `N` | — | `pcm_data` | Raw interleaved S16LE PCM samples. |

---

## 6. Bidirectional Control JSON (`packet_type = 5`)

Commands sent from Windows `.exe` → iOS:

```json
{
  "command": "request_keyframe"
}
```

```json
{
  "command": "set_video_config",
  "codec": "hevc",
  "resolution": "1080p",
  "fps": 60,
  "bitrate_mbps": 20
}
```

```json
{
  "command": "set_camera",
  "mode": "camera",
  "lens": "wide",
  "zoom": 1.0,
  "torch": false,
  "mirror_selfie": true
}
```

```json
{
  "command": "set_audio",
  "mic_source": "Bottom",
  "polar_pattern": "Omnidirectional",
  "app_audio_enabled": true,
  "mic_enabled": true,
  "prompt_voice_isolation": false
}
```

---

## 7. Telemetry JSON (`packet_type = 4`)

Sent periodically (and immediately on state/mic/orientation changes) from iOS → Windows:

```json
{
  "device_id": "iphone-17-pro-max-01",
  "device_name": "iPhone 17 Pro Max",
  "model": "iPhone17,2",
  "ios_version": "27.3",
  "mode": "screen",
  "transport": "usb",
  "active_mic": "Bottom",
  "active_polar_pattern": "Omnidirectional",
  "preferred_microphone_mode": "voiceIsolation",
  "active_microphone_mode": "voiceIsolation",
  "available_mics": [
    { "id": "Bottom", "name": "Bottom", "polar_patterns": ["Omnidirectional", "Cardioid"] }
  ],
  "width": 2868,
  "height": 1320,
  "capture_fps": 60.0,
  "bitrate_mbps": 20.0
}
```
