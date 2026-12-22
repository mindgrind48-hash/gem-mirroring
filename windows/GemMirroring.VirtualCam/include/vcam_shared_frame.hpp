#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>

namespace gemm::vcam {

constexpr uint32_t kCamWidth = 1920;
constexpr uint32_t kCamHeight = 1080;
constexpr uint32_t kRgb32Stride = kCamWidth * 4;
constexpr uint32_t kRgb32Bytes = kRgb32Stride * kCamHeight;
constexpr uint32_t kNv12Bytes = kCamWidth * kCamHeight * 3 / 2;
constexpr uint32_t kMagic = 0x564D4D32; // "GMM2"

struct SharedSlot {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t frameBytes;
    uint8_t bgra[kRgb32Bytes];
};

struct SharedMappingLayout {
    uint32_t magic;
    uint32_t reserved;
    volatile LONGLONG sequence;
    SharedSlot slots[2];
};

class SharedFrameRing final {
public:
    SharedFrameRing() = default;
    SharedFrameRing(const SharedFrameRing&) = delete;
    SharedFrameRing& operator=(const SharedFrameRing&) = delete;
    ~SharedFrameRing() { close(); }

    static std::wstring getSharedFilePath() {
        wchar_t programData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, programData))) {
            std::wstring dir(programData);
            dir += L"\\GemMirroring";
            CreateDirectoryW(dir.c_str(), nullptr);
            return dir + L"\\vcam_frame.shm";
        }
        return L"C:\\ProgramData\\GemMirroring\\vcam_frame.shm";
    }

    bool open(bool writable) {
        if (layout_ && (!writable || writable_)) return true;
        close();

        const std::wstring path = getSharedFilePath();
        const DWORD desiredAccess = writable ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
        const DWORD creation = writable ? OPEN_ALWAYS : OPEN_EXISTING;
        file_ = CreateFileW(
            path.c_str(),
            desiredAccess,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            creation,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);

        if (file_ == INVALID_HANDLE_VALUE) {
            file_ = nullptr;
            return false;
        }

        const uint64_t totalSize = sizeof(SharedMappingLayout);
        const DWORD sizeHigh = static_cast<DWORD>((totalSize >> 32) & 0xFFFFFFFFu);
        const DWORD sizeLow = static_cast<DWORD>(totalSize & 0xFFFFFFFFu);

        if (writable) {
            LARGE_INTEGER li{};
            if (!GetFileSizeEx(file_, &li) || static_cast<uint64_t>(li.QuadPart) < totalSize) {
                LARGE_INTEGER target{};
                target.QuadPart = static_cast<LONGLONG>(totalSize);
                if (!SetFilePointerEx(file_, target, nullptr, FILE_BEGIN) || !SetEndOfFile(file_)) {
                    close();
                    return false;
                }
            }
        }

        mapping_ = CreateFileMappingW(
            file_,
            nullptr,
            writable ? PAGE_READWRITE : PAGE_READONLY,
            sizeHigh,
            sizeLow,
            nullptr);
        if (!mapping_) {
            close();
            return false;
        }

        layout_ = static_cast<SharedMappingLayout*>(
            MapViewOfFile(mapping_, writable ? FILE_MAP_ALL_ACCESS : FILE_MAP_READ, 0, 0, totalSize));
        if (!layout_) {
            close();
            return false;
        }

        if (writable && layout_->magic != kMagic) {
            layout_->sequence = 0;
            layout_->slots[0].width = kCamWidth;
            layout_->slots[0].height = kCamHeight;
            layout_->slots[0].stride = kRgb32Stride;
            layout_->slots[0].frameBytes = kRgb32Bytes;
            layout_->slots[1].width = kCamWidth;
            layout_->slots[1].height = kCamHeight;
            layout_->slots[1].stride = kRgb32Stride;
            layout_->slots[1].frameBytes = kRgb32Bytes;
            MemoryBarrier();
            layout_->magic = kMagic;
        }

        writable_ = writable;
        return true;
    }

    // Fit arbitrary-aspect BGRA frame centered onto the 1920x1080 virtual camera canvas.
    bool publishBgra(const uint8_t* srcBgra, int32_t srcW, int32_t srcH, int32_t srcStride) {
        if (!srcBgra || srcW <= 0 || srcH <= 0 || srcStride < srcW * 4) return false;
        if (!open(true)) return false;

        const LONGLONG nextSeq = layout_->sequence + 1;
        SharedSlot& slot = layout_->slots[static_cast<size_t>(nextSeq & 1LL)];
        slot.width = kCamWidth;
        slot.height = kCamHeight;
        slot.stride = kRgb32Stride;
        slot.frameBytes = kRgb32Bytes;

        std::memset(slot.bgra, 0, kRgb32Bytes);

        const double scale = std::min(
            static_cast<double>(kCamWidth) / static_cast<double>(srcW),
            static_cast<double>(kCamHeight) / static_cast<double>(srcH));
        const uint32_t dstW = std::clamp(static_cast<uint32_t>(srcW * scale) & ~1u, 2u, kCamWidth);
        const uint32_t dstH = std::clamp(static_cast<uint32_t>(srcH * scale) & ~1u, 2u, kCamHeight);
        const uint32_t offX = (kCamWidth - dstW) / 2;
        const uint32_t offY = (kCamHeight - dstH) / 2;

        if (dstW == static_cast<uint32_t>(srcW) && dstH == static_cast<uint32_t>(srcH)) {
            for (uint32_t y = 0; y < dstH; ++y) {
                std::memcpy(
                    slot.bgra + static_cast<size_t>(offY + y) * kRgb32Stride + static_cast<size_t>(offX) * 4,
                    srcBgra + static_cast<size_t>(y) * srcStride,
                    static_cast<size_t>(dstW) * 4);
            }
        } else {
            for (uint32_t y = 0; y < dstH; ++y) {
                const uint32_t sy = std::min(static_cast<uint32_t>(srcH - 1), (y * static_cast<uint32_t>(srcH)) / dstH);
                const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(srcBgra + static_cast<size_t>(sy) * srcStride);
                uint32_t* dstRow = reinterpret_cast<uint32_t*>(
                    slot.bgra + static_cast<size_t>(offY + y) * kRgb32Stride + static_cast<size_t>(offX) * 4);
                for (uint32_t x = 0; x < dstW; ++x) {
                    const uint32_t sx = std::min(static_cast<uint32_t>(srcW - 1), (x * static_cast<uint32_t>(srcW)) / dstW);
                    dstRow[x] = srcRow[sx];
                }
            }
        }

        MemoryBarrier();
        InterlockedExchange64(&layout_->sequence, nextSeq);
        return true;
    }

    bool readRgb32(uint8_t* dstRgb32, size_t capacity) {
        if (!dstRgb32 || capacity < kRgb32Bytes) return false;
        if (!open(false) || layout_->magic != kMagic) return false;

        for (int attempt = 0; attempt < 3; ++attempt) {
            const LONGLONG s1 = InterlockedCompareExchange64(&layout_->sequence, 0, 0);
            if (s1 <= 0) return false;
            const SharedSlot& slot = layout_->slots[static_cast<size_t>(s1 & 1LL)];
            MemoryBarrier();
            std::memcpy(dstRgb32, slot.bgra, kRgb32Bytes);
            MemoryBarrier();
            const LONGLONG s2 = InterlockedCompareExchange64(&layout_->sequence, 0, 0);
            if (s1 == s2) return true;
        }
        return false;
    }

    static void bgraToNv12(const uint8_t* bgra, uint32_t width, uint32_t height, uint8_t* dstNv12) {
        uint8_t* yPlane = dstNv12;
        uint8_t* uvPlane = dstNv12 + static_cast<size_t>(width) * height;
        for (uint32_t y = 0; y < height; ++y) {
            const uint8_t* row = bgra + static_cast<size_t>(y) * width * 4;
            uint8_t* yRow = yPlane + static_cast<size_t>(y) * width;
            uint8_t* uvRow = (y % 2 == 0) ? (uvPlane + static_cast<size_t>(y / 2) * width) : nullptr;
            for (uint32_t x = 0; x < width; ++x) {
                const int b = row[x * 4 + 0];
                const int g = row[x * 4 + 1];
                const int r = row[x * 4 + 2];
                const int yVal = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
                yRow[x] = static_cast<uint8_t>(std::clamp(yVal, 16, 235));
                if (uvRow && (x % 2 == 0)) {
                    const int uVal = ((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128;
                    const int vVal = ((112 * r - 94 * g - 18 * b + 128) >> 8) + 128;
                    uvRow[x + 0] = static_cast<uint8_t>(std::clamp(uVal, 16, 240));
                    uvRow[x + 1] = static_cast<uint8_t>(std::clamp(vVal, 16, 240));
                }
            }
        }
    }

private:
    void close() {
        if (layout_) { UnmapViewOfFile(layout_); layout_ = nullptr; }
        if (mapping_) { CloseHandle(mapping_); mapping_ = nullptr; }
        if (file_) { CloseHandle(file_); file_ = nullptr; }
        writable_ = false;
    }

    HANDLE file_ = nullptr;
    HANDLE mapping_ = nullptr;
    SharedMappingLayout* layout_ = nullptr;
    bool writable_ = false;
};

} // namespace gemm::vcam
