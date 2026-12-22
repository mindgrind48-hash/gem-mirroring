# Known Limitations — Wi-Fi MVP

## Included

- iOS 27+ ScreenCaptureKit system picker for full-display capture.
- Local TCP connection to a manually entered Windows IPv4 address.
- JPEG frame transport with a 4 MiB maximum.
- Windows WinUI preview receiver.
- Bounded sender behavior: while one frame is being sent, newer capture callbacks are dropped rather than queued without limit.

## Not included

1. Audio capture or playback.
2. USB-C/usbmuxd transport or USB/Wi-Fi failover.
3. Bonjour discovery or authenticated TLS pairing.
4. H.264/HEVC VideoToolbox encoding or hardware decoding.
5. Recording, virtual-camera streaming, OBS integration, or Phone Camera Studio.
6. Multiple simultaneous iPhones.
7. Physical-device end-to-end verification.

## Platform and network notes

- iOS requires the person to approve screen sharing through Apple's system picker.
- DRM-protected content and secure input surfaces may be blanked by iOS.
- Both devices must be on the same reachable LAN. Guest Wi-Fi client isolation can block the connection.
- TCP port 49000 must be allowed through Windows Defender Firewall on a private network.
- The preview transport is unencrypted and should only be used on a trusted local network.
- An unsigned IPA must be signed with a valid Apple development/distribution identity and matching provisioning profile before normal iPhone installation.
