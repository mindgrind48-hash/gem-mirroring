#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gemm::vcam {
constexpr uint32_t kWidth = 1280;
constexpr uint32_t kHeight = 720;
constexpr uint32_t kStride = kWidth * 4;
constexpr uint32_t kFrameBytes = kStride * kHeight;
constexpr uint32_t kMagic = 0x564D4D47; // "GMMV"
constexpr wchar_t kMappingName[] = L"Local\\GemMirroring.VirtualCamera.Frame.v1";
constexpr wchar_t kMutexName[] = L"Local\\GemMirroring.VirtualCamera.FrameLock.v1";

struct SharedFrameHeader {
    uint32_t magic;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t frameBytes;
    uint32_t reserved;
    uint64_t sequence;
};

class SharedFrame final {
public:
    SharedFrame() = default;
    SharedFrame(const SharedFrame&) = delete;
    SharedFrame& operator=(const SharedFrame&) = delete;

    ~SharedFrame() { close(); }

    bool open() {
        if (view_) return true;
        mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
            0, static_cast<DWORD>(sizeof(SharedFrameHeader) + kFrameBytes), kMappingName);
        if (!mapping_) return false;
        view_ = static_cast<uint8_t*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0,
            sizeof(SharedFrameHeader) + kFrameBytes));
        if (!view_) { close(); return false; }
        mutex_ = CreateMutexW(nullptr, FALSE, kMutexName);
        if (!mutex_) { close(); return false; }

        if (lock(1000)) {
            auto* header = reinterpret_cast<SharedFrameHeader*>(view_);
            if (header->magic != kMagic) {
                std::memset(view_, 0, sizeof(SharedFrameHeader) + kFrameBytes);
                header->magic = kMagic;
                header->width = kWidth;
                header->height = kHeight;
                header->stride = kStride;
                header->frameBytes = kFrameBytes;
                header->sequence = 0;
            }
            unlock();
        }
        return true;
    }

    bool publish(const uint8_t* bgra, size_t size) {
        if (!bgra || size != kFrameBytes || !open() || !lock(20)) return false;
        auto* header = reinterpret_cast<SharedFrameHeader*>(view_);
        header->magic = kMagic;
        header->width = kWidth;
        header->height = kHeight;
        header->stride = kStride;
        header->frameBytes = kFrameBytes;
        std::memcpy(view_ + sizeof(SharedFrameHeader), bgra, kFrameBytes);
        MemoryBarrier();
        ++header->sequence;
        unlock();
        return true;
    }

    bool read(uint8_t* bgra, size_t capacity) {
        if (!bgra || capacity < kFrameBytes || !open() || !lock(50)) return false;
        auto* header = reinterpret_cast<SharedFrameHeader*>(view_);
        const bool valid = header->magic == kMagic &&
            header->width == kWidth && header->height == kHeight &&
            header->stride == kStride && header->frameBytes == kFrameBytes;
        if (valid) std::memcpy(bgra, view_ + sizeof(SharedFrameHeader), kFrameBytes);
        unlock();
        return valid;
    }

    static constexpr size_t frameBytes() { return kFrameBytes; }

private:
    bool lock(DWORD timeout) {
        if (!mutex_) return false;
        const DWORD result = WaitForSingleObject(mutex_, timeout);
        return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }

    void unlock() { if (mutex_) ReleaseMutex(mutex_); }

    void close() {
        if (view_) { UnmapViewOfFile(view_); view_ = nullptr; }
        if (mapping_) { CloseHandle(mapping_); mapping_ = nullptr; }
        if (mutex_) { CloseHandle(mutex_); mutex_ = nullptr; }
    }

    HANDLE mapping_ = nullptr;
    HANDLE mutex_ = nullptr;
    uint8_t* view_ = nullptr;
};
} // namespace gemm::vcam
