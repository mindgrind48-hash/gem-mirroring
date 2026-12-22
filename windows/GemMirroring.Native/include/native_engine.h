#pragma once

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

GEMM_API uint32_t gemm_native_protocol_version() noexcept;
GEMM_API uint32_t gemm_native_header_byte_size() noexcept;
GEMM_API int32_t gemm_native_has_ffmpeg() noexcept;

// Video session handle (per connected iPhone: D3D11 device + NVDEC/D3D11VA/SW decoder + renderers + optional MP4 recorder)
GEMM_API void* gemm_session_create() noexcept;
GEMM_API void gemm_session_destroy(void* session) noexcept;

// Attach or detach primary HWND (WPF HwndHost) and secondary borderless OBS pop-out HWND
GEMM_API int32_t gemm_session_attach_hwnd(void* session, void* hwnd, int32_t slot, int32_t width, int32_t height) noexcept;
GEMM_API void gemm_session_resize_hwnd(void* session, int32_t slot, int32_t width, int32_t height) noexcept;
GEMM_API void gemm_session_detach_hwnd(void* session, int32_t slot) noexcept;

// Set transform parameters:
// m00..m11: 2x2 UV rotation/flip matrix from OrientationMath
// scale_mode: 0=Fit, 1=Fill, 2=Stretch, 3=Original
// bg_rgba: packed 0xRRGGBBAA background clear color
GEMM_API void gemm_session_set_transform(
    void* session,
    int32_t m00, int32_t m01, int32_t m10, int32_t m11,
    int32_t oriented_w, int32_t oriented_h,
    int32_t scale_mode, float zoom, uint32_t bg_rgba) noexcept;

// Decode Annex-B H.264 (codec=1) or HEVC (codec=2), render to attached HWNDs on GPU, and optionally output BGRA if copy_bgra != 0
GEMM_API int32_t gemm_session_decode_and_render(
    void* session,
    int32_t codec,
    const uint8_t* annexb_data,
    int32_t data_len,
    int32_t* out_src_w,
    int32_t* out_src_h,
    int32_t* out_hw_active,
    uint8_t* out_bgra,
    int32_t out_bgra_capacity,
    int32_t* out_bgra_w,
    int32_t* out_bgra_h) noexcept;

// Re-present last decoded frame when user changes rotation/scale/background/resize without waiting for new video packet
GEMM_API void gemm_session_redraw(void* session) noexcept;

// Fixed-canvas MP4 recording (NVENC / MF / SW fallback) safe across mid-record orientation changes
GEMM_API int32_t gemm_recorder_start(void* session, const wchar_t* mp4_path, int32_t canvas_w, int32_t canvas_h, int32_t fps, int32_t audio_sample_rate, int32_t audio_channels) noexcept;
GEMM_API void gemm_recorder_push_audio_s16le(void* session, const uint8_t* pcm_data, int32_t byte_len) noexcept;
GEMM_API void gemm_recorder_stop(void* session) noexcept;
