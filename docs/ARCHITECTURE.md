# Architecture — Clean Wi-Fi MVP

## Active data path

1. The iPhone app connects to the manually entered Windows IPv4 address on TCP port 49000.
2. The app presents Apple's SCContentSharingPicker.
3. The user selects Entire Screen. The returned SCContentFilter configures an SCStream.
4. Screen buffers arrive through SCStreamOutput.
5. The sender converts each pixel buffer to JPEG, caps the longest edge at 1280 pixels, and targets 15 FPS.
6. A four-byte unsigned big-endian frame length and JPEG payload are sent on the TCP stream.
7. The Windows receiver reads exactly four header bytes, validates the length, reads exactly one JPEG payload, and displays it.

## Reliability rules

- TCP is treated as a byte stream; send calls are not assumed to map to receive calls.
- Frame length is validated before payload allocation.
- Truncated frames and invalid JPEG signatures are rejected.
- iOS drops a newly captured frame while a previous frame send is in flight, preventing an unbounded queue.
- Windows displays one frame at a time, applying backpressure to the socket reader.

## Explicitly out of scope

The existing GEMM v1 specification is reserved for the future H.264/HEVC media pipeline. It is not used by this JPEG preview MVP. TLS pairing, USB/usbmuxd, Bonjour discovery, audio, recording, GPU decoding, and Media Foundation virtual-camera output remain future work.
