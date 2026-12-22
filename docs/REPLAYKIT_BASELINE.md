# ReplayKit implementation baseline

This document records the implementation imported from the owner's `screenshare-` repository.

## Protocol

- TCP port: `5005`.
- Bonjour service: `_screenshare._tcp`.
- Binary frame header: 16 bytes, magic `0x5353`, protocol version `1`.
- Video codec: H.264 or HEVC Annex-B access units.
- Video configuration carries codec, dimensions, advertised frame rate, rotation and codec parameter sets.
- Video frame messages carry capture timestamp, send timestamp, key-frame flag and access-unit bytes.
- Periodic PING/PONG messages estimate RTT and clock offset; the receiver can request a new key frame.

## iOS

- Main app: SwiftUI app with `RPSystemBroadcastPickerView` and Bonjour browser.
- Extension: `RPBroadcastSampleHandler` receives ReplayKit video sample buffers.
- Encoding: VideoToolbox real-time H.264/HEVC, no B-frame reordering, bounded TCP send backlog.
- Local network permissions and Bonjour service declaration are present in both app and extension Info.plist configurations.
- iOS deployment target: 16.0.

## Windows

- Native Win32 receiver listens on TCP 5005 and advertises the Bonjour service.
- FFmpeg decodes H.264/HEVC; D3D11VA is attempted with software decode fallback.
- Direct3D 11 renders decoded frames; keyboard controls and raw elementary-stream recording are documented in `windows/README.txt`.

## Known limitations

- Wi-Fi/LAN only; USB transport is not part of this implementation.
- Video only; no audio forwarding.
- No pairing or transport encryption.
- No OBS virtual camera integration.
- User action is required to initiate each system broadcast.
