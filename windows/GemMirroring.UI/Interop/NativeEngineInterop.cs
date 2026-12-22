using System.Runtime.InteropServices;

namespace GemMirroring.UI.Interop;

internal static class NativeEngineInterop
{
    private const string NativeDll = "GemMirroring.Native.dll";
    private const string VirtualCamDll = "GemMirroring.VirtualCam.dll";

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint gemm_native_protocol_version();

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint gemm_native_header_byte_size();

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int gemm_native_has_ffmpeg();

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern nint gemm_session_create();

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_session_destroy(nint session);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int gemm_session_attach_hwnd(nint session, nint hwnd, int slot, int width, int height);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_session_resize_hwnd(nint session, int slot, int width, int height);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_session_detach_hwnd(nint session, int slot);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_session_set_transform(
        nint session,
        int m00, int m01, int m10, int m11,
        int orientedW, int orientedH,
        int scaleMode, float zoom, uint bgRgba);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int gemm_session_decode_and_render(
        nint session,
        int codec,
        byte[] annexbData,
        int dataLen,
        out int outSrcW,
        out int outSrcH,
        out int outHwActive,
        byte[]? outBgra,
        int outBgraCapacity,
        out int outBgraW,
        out int outBgraH);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_session_redraw(nint session);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern int gemm_recorder_start(
        nint session,
        string mp4Path,
        int canvasW,
        int canvasH,
        int fps,
        int audioSampleRate,
        int audioChannels);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_recorder_push_audio_s16le(nint session, byte[] pcmData, int byteLen);

    [DllImport(NativeDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_recorder_stop(nint session);

    [DllImport(VirtualCamDll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern int gemm_vcam_start(string friendlyName);

    [DllImport(VirtualCamDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern void gemm_vcam_stop();

    [DllImport(VirtualCamDll, CallingConvention = CallingConvention.Cdecl)]
    internal static extern int gemm_vcam_publish_bgra(byte[] bgra, int width, int height, int stride);
}
