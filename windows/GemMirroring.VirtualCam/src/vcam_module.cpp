#include <windows.h>

namespace {

// Dedicated COM CLSID reserved for Gem Mirroring's Windows 11 MFCreateVirtualCamera Media Source.
// Full IMFMediaSource / IMFMediaStream / IMFActivate implementation is scheduled for Milestone 6.
// {9B4F2C10-6D3E-4A81-B75A-2C8E4D1F90A1}
constexpr GUID kClsidGemMirroringVirtualCam = {
    0x9b4f2c10, 0x6d3e, 0x4a81, {0xb7, 0x5a, 0x2c, 0x8e, 0x4d, 0x1f, 0x90, 0xa1}
};

} // namespace

extern "C" __declspec(dllexport) HRESULT gemm_vcam_get_clsid(GUID* outClsid) noexcept {
    if (outClsid == nullptr) {
        return E_POINTER;
    }
    *outClsid = kClsidGemMirroringVirtualCam;
    return S_OK;
}
