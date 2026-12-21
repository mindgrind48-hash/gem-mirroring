#include "gemm_packet.hpp"

#include <cstdint>

#if defined(_WIN32)
#if defined(GEMM_NATIVE_EXPORTS)
#define GEMM_API extern "C" __declspec(dllexport)
#else
#define GEMM_API extern "C" __declspec(dllimport)
#endif
#else
#define GEMM_API extern "C"
#endif

/// Minimal Milestone 1 ABI export verifying DLL linkage and GEMM protocol version alignment.
/// D3D11/NVDEC, NVENC, WASAPI, and usbmuxd subsystems will be added in Milestones 2–5.
GEMM_API uint32_t gemm_native_protocol_version() noexcept {
    return static_cast<uint32_t>(gemm::kProtocolVersion);
}

GEMM_API uint32_t gemm_native_header_byte_size() noexcept {
    return static_cast<uint32_t>(gemm::kHeaderByteSize);
}
