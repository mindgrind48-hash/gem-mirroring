#define DllGetClassObject DllGetClassObject_WindowsHeaderDeclaration
#define DllCanUnloadNow DllCanUnloadNow_WindowsHeaderDeclaration
#include <windows.h>
#undef DllGetClassObject
#undef DllCanUnloadNow

#include <d3d11.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mfreadwrite.h>
#include <mfvirtualcamera.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "vcam_shared_frame.hpp"

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

// {9B4F2C10-6D3E-4A81-B75A-2C8E4D1F90A1}
const CLSID CLSID_GemMirroringCameraSource =
{ 0x9b4f2c10, 0x6d3e, 0x4a81, {0xb7, 0x5a, 0x2c, 0x8e, 0x4d, 0x1f, 0x90, 0xa1} };

constexpr UINT32 kStreamId = 0;
constexpr LONGLONG kFrameDuration = 166667; // 60 FPS (100-ns units)

HRESULT CreateVideoMediaType(const GUID& subtype, IMFMediaType** result) {
    if (!result) return E_POINTER;
    *result = nullptr;
    ComPtr<IMFMediaType> type;
    HRESULT hr = MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    if (FAILED(hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video))) return hr;
    if (FAILED(hr = type->SetGUID(MF_MT_SUBTYPE, subtype))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE))) return hr;
    if (FAILED(hr = MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, gemm::vcam::kCamWidth, gemm::vcam::kCamHeight))) return hr;
    if (FAILED(hr = MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, 60, 1))) return hr;
    if (FAILED(hr = MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1))) return hr;

    const UINT32 stride = (subtype == MFVideoFormat_NV12) ? gemm::vcam::kCamWidth : gemm::vcam::kRgb32Stride;
    const UINT32 sampleSize = (subtype == MFVideoFormat_NV12) ? gemm::vcam::kNv12Bytes : gemm::vcam::kRgb32Bytes;
    if (FAILED(hr = type->SetUINT32(MF_MT_DEFAULT_STRIDE, stride))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_SAMPLE_SIZE, sampleSize))) return hr;
    return type.CopyTo(result);
}

class GemVirtualCameraStream final :
    public RuntimeClass<RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFMediaStream2> {
public:
    HRESULT Initialize(IMFMediaSource* parent, IMFStreamDescriptor* descriptor) {
        if (!parent || !descriptor) return E_INVALIDARG;
        parent_ = parent;
        descriptor_ = descriptor;
        HRESULT hr = MFCreateEventQueue(&events_);
        if (FAILED(hr)) return hr;
        if (FAILED(hr = MFCreateAttributes(&attributes_, 8))) return hr;

        auto configureAttrs = [](IMFAttributes* attrs) -> HRESULT {
            HRESULT res = attrs->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
            if (FAILED(res)) return res;
            if (FAILED(res = attrs->SetUINT32(MF_DEVICESTREAM_STREAM_ID, kStreamId))) return res;
            if (FAILED(res = attrs->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1))) return res;
            if (FAILED(res = attrs->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, 1))) return res;
            return attrs->SetUINT32(MF_SA_D3D11_AWARE, 1);
        };

        if (FAILED(hr = configureAttrs(attributes_.Get()))) return hr;
        if (FAILED(hr = configureAttrs(descriptor_.Get()))) return hr;
        scratchRgb32_.resize(gemm::vcam::kRgb32Bytes);
        scratchNv12_.resize(gemm::vcam::kNv12Bytes);
        return S_OK;
    }

    void SetD3DManager(IMFDXGIDeviceManager* manager) {
        std::lock_guard<std::mutex> lock(d3dMutex_);
        d3dManager_ = manager;
    }

    HRESULT STDMETHODCALLTYPE GetEvent(DWORD flags, IMFMediaEvent** event) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->GetEvent(flags, event);
    }
    HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->BeginGetEvent(callback, state);
    }
    HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->EndGetEvent(result, event);
    }
    HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->QueueEventParamVar(type, extended, status, value);
    }
    HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** source) override {
        if (!source) return E_POINTER;
        *source = nullptr;
        if (!parent_) return MF_E_SHUTDOWN;
        return parent_.CopyTo(source);
    }
    HRESULT STDMETHODCALLTYPE GetStreamDescriptor(IMFStreamDescriptor** descriptor) override {
        if (!descriptor) return E_POINTER;
        *descriptor = nullptr;
        if (!descriptor_) return MF_E_SHUTDOWN;
        return descriptor_.CopyTo(descriptor);
    }
    HRESULT STDMETHODCALLTYPE SetStreamState(MF_STREAM_STATE state) override {
        if (!events_) return MF_E_SHUTDOWN;
        switch (state) {
        case MF_STREAM_STATE_RUNNING:
            running_ = true;
            return S_OK;
        case MF_STREAM_STATE_STOPPED:
            running_ = false;
            return S_OK;
        case MF_STREAM_STATE_PAUSED:
            if (!running_) return MF_E_INVALID_STATE_TRANSITION;
            running_ = false;
            return S_OK;
        default:
            return MF_E_INVALID_STATE_TRANSITION;
        }
    }
    HRESULT STDMETHODCALLTYPE GetStreamState(MF_STREAM_STATE* state) override {
        if (!state) return E_POINTER;
        if (!events_) return MF_E_SHUTDOWN;
        *state = running_ ? MF_STREAM_STATE_RUNNING : MF_STREAM_STATE_STOPPED;
        return S_OK;
    }
    HRESULT GetAttributes(IMFAttributes** attributes) {
        if (!attributes) return E_POINTER;
        *attributes = nullptr;
        if (!attributes_) return MF_E_SHUTDOWN;
        return attributes_.CopyTo(attributes);
    }

    HRESULT STDMETHODCALLTYPE RequestSample(IUnknown* token) override {
        if (!running_) return MF_E_INVALIDREQUEST;
        if (!events_) return MF_E_SHUTDOWN;

        const bool haveFrame = frameReader_.readRgb32(scratchRgb32_.data(), scratchRgb32_.size());
        if (!haveFrame) {
            std::memset(scratchRgb32_.data(), 0, scratchRgb32_.size());
        }

        const bool isNv12 = (activeSubtype_ == MFVideoFormat_NV12);
        if (isNv12) {
            gemm::vcam::SharedFrameRing::bgraToNv12(
                scratchRgb32_.data(), gemm::vcam::kCamWidth, gemm::vcam::kCamHeight, scratchNv12_.data());
        }

        ComPtr<IMFMediaBuffer> buffer;
        HRESULT hr = E_FAIL;

        // GPU path via IMFDXGIDeviceManager when provided by FrameServer / OBS
        {
            std::lock_guard<std::mutex> lock(d3dMutex_);
            if (d3dManager_) {
                hr = createDxgiBufferLocked(isNv12, &buffer);
            }
        }

        // Clean CPU memory buffer fallback (for Chrome/Edge/Teams or software consumers)
        if (FAILED(hr) || !buffer) {
            const DWORD byteCount = isNv12 ? gemm::vcam::kNv12Bytes : gemm::vcam::kRgb32Bytes;
            const uint8_t* srcPtr = isNv12 ? scratchNv12_.data() : scratchRgb32_.data();
            if (FAILED(hr = MFCreateMemoryBuffer(byteCount, &buffer))) return hr;

            BYTE* dst = nullptr;
            DWORD maxLen = 0, curLen = 0;
            if (FAILED(hr = buffer->Lock(&dst, &maxLen, &curLen))) return hr;
            if (!dst || maxLen < byteCount) {
                buffer->Unlock();
                return MF_E_BUFFERTOOSMALL;
            }
            std::memcpy(dst, srcPtr, byteCount);
            buffer->Unlock();
            if (FAILED(hr = buffer->SetCurrentLength(byteCount))) return hr;
        }

        ComPtr<IMFSample> sample;
        if (FAILED(hr = MFCreateSample(&sample))) return hr;
        if (FAILED(hr = sample->AddBuffer(buffer.Get()))) return hr;
        if (FAILED(hr = sample->SetSampleTime(nextSampleTime_))) return hr;
        if (FAILED(hr = sample->SetSampleDuration(kFrameDuration))) return hr;
        if (token && FAILED(hr = sample->SetUnknown(MFSampleExtension_Token, token))) return hr;

        nextSampleTime_ += kFrameDuration;
        return events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
    }

    HRESULT Start(IMFMediaType* mediaType) {
        if (!events_) return MF_E_SHUTDOWN;
        if (!mediaType) return E_INVALIDARG;
        GUID subtype = MFVideoFormat_RGB32;
        mediaType->GetGUID(MF_MT_SUBTYPE, &subtype);
        activeSubtype_ = subtype;
        running_ = true;
        nextSampleTime_ = MFGetSystemTime();
        return QueueEvent(MEStreamStarted, GUID_NULL, S_OK, nullptr);
    }

    HRESULT Stop() {
        running_ = false;
        if (!events_) return MF_E_SHUTDOWN;
        return QueueEvent(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    }

    HRESULT Shutdown() {
        running_ = false;
        {
            std::lock_guard<std::mutex> lock(d3dMutex_);
            d3dManager_.Reset();
        }
        parent_.Reset();
        descriptor_.Reset();
        attributes_.Reset();
        if (events_) {
            events_->Shutdown();
            events_.Reset();
        }
        return S_OK;
    }

private:
    HRESULT createDxgiBufferLocked(bool isNv12, IMFMediaBuffer** outBuffer) {
        if (!d3dManager_ || !outBuffer) return E_POINTER;
        HANDLE devHandle = nullptr;
        HRESULT hr = d3dManager_->OpenDeviceHandle(&devHandle);
        if (FAILED(hr)) return hr;

        ComPtr<ID3D11Device> d3dDevice;
        hr = d3dManager_->LockDevice(devHandle, IID_PPV_ARGS(&d3dDevice), TRUE);
        if (SUCCEEDED(hr) && d3dDevice) {
            ComPtr<ID3D11DeviceContext> ctx;
            d3dDevice->GetImmediateContext(&ctx);

            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = gemm::vcam::kCamWidth;
            desc.Height = gemm::vcam::kCamHeight;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = isNv12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = isNv12 ? scratchNv12_.data() : scratchRgb32_.data();
            init.SysMemPitch = isNv12 ? gemm::vcam::kCamWidth : gemm::vcam::kRgb32Stride;

            ComPtr<ID3D11Texture2D> tex;
            hr = d3dDevice->CreateTexture2D(&desc, &init, &tex);
            if (SUCCEEDED(hr) && tex) {
                hr = MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), tex.Get(), 0, FALSE, outBuffer);
                if (SUCCEEDED(hr) && *outBuffer) {
                    ComPtr<IMF2DBuffer> buf2d;
                    if (SUCCEEDED((*outBuffer)->QueryInterface(IID_PPV_ARGS(&buf2d)))) {
                        DWORD len = 0;
                        if (SUCCEEDED(buf2d->GetContiguousLength(&len))) {
                            (*outBuffer)->SetCurrentLength(len);
                        }
                    }
                }
            }
            d3dManager_->UnlockDevice(devHandle, FALSE);
        }

        d3dManager_->CloseDeviceHandle(devHandle);
        return hr;
    }

    ComPtr<IMFMediaSource> parent_;
    ComPtr<IMFStreamDescriptor> descriptor_;
    ComPtr<IMFMediaEventQueue> events_;
    ComPtr<IMFAttributes> attributes_;
    std::mutex d3dMutex_;
    ComPtr<IMFDXGIDeviceManager> d3dManager_;
    gemm::vcam::SharedFrameRing frameReader_;
    std::vector<uint8_t> scratchRgb32_;
    std::vector<uint8_t> scratchNv12_;
    GUID activeSubtype_ = MFVideoFormat_NV12;
    std::atomic<bool> running_{false};
    LONGLONG nextSampleTime_ = 0;
};

class GemVirtualCameraSource final :
    public RuntimeClass<RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFMediaSourceEx, IMFGetService, IKsControl> {
public:
    HRESULT Initialize() {
        HRESULT hr = MFCreateEventQueue(&events_);
        if (FAILED(hr)) return hr;
        if (FAILED(hr = MFCreateAttributes(&sourceAttributes_, 8))) return hr;

        ComPtr<IMFSensorProfileCollection> profiles;
        ComPtr<IMFSensorProfile> profile;
        if (SUCCEEDED(MFCreateSensorProfileCollection(&profiles))) {
            if (SUCCEEDED(MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, &profile))) {
                if (SUCCEEDED(profile->AddProfileFilter(kStreamId, L"((RES==;FRT<=60,1;SUT==))"))) {
                    if (SUCCEEDED(profiles->AddProfile(profile.Get()))) {
                        sourceAttributes_->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles.Get());
                    }
                }
            }
        }

        ComPtr<IMFMediaType> nv12Type;
        ComPtr<IMFMediaType> rgbType;
        if (FAILED(hr = CreateVideoMediaType(MFVideoFormat_NV12, &nv12Type))) return hr;
        if (FAILED(hr = CreateVideoMediaType(MFVideoFormat_RGB32, &rgbType))) return hr;

        IMFMediaType* types[2] = {nv12Type.Get(), rgbType.Get()};
        ComPtr<IMFStreamDescriptor> streamDescriptor;
        if (FAILED(hr = MFCreateStreamDescriptor(kStreamId, 2, types, &streamDescriptor))) return hr;
        ComPtr<IMFMediaTypeHandler> handler;
        if (SUCCEEDED(streamDescriptor->GetMediaTypeHandler(&handler))) {
            handler->SetCurrentMediaType(nv12Type.Get());
        }

        if (FAILED(hr = MFCreatePresentationDescriptor(1, streamDescriptor.GetAddressOf(), &presentation_))) return hr;
        if (FAILED(hr = presentation_->SelectStream(0))) return hr;

        stream_ = Microsoft::WRL::Make<GemVirtualCameraStream>();
        if (!stream_) return E_OUTOFMEMORY;
        if (FAILED(hr = stream_->Initialize(this, streamDescriptor.Get()))) return hr;
        state_ = State::Stopped;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetEvent(DWORD flags, IMFMediaEvent** event) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->GetEvent(flags, event);
    }
    HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->BeginGetEvent(callback, state);
    }
    HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->EndGetEvent(result, event);
    }
    HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType type, REFGUID extended, HRESULT status, const PROPVARIANT* value) override {
        if (!events_) return MF_E_SHUTDOWN;
        return events_->QueueEventParamVar(type, extended, status, value);
    }
    HRESULT STDMETHODCALLTYPE GetSourceAttributes(IMFAttributes** attributes) override {
        if (!attributes) return E_POINTER;
        *attributes = nullptr;
        if (state_ == State::Shutdown || !sourceAttributes_) return MF_E_SHUTDOWN;
        return sourceAttributes_.CopyTo(attributes);
    }
    HRESULT STDMETHODCALLTYPE GetStreamAttributes(DWORD streamId, IMFAttributes** attributes) override {
        if (!attributes) return E_POINTER;
        *attributes = nullptr;
        if (state_ == State::Shutdown || !stream_) return MF_E_SHUTDOWN;
        if (streamId != kStreamId) return MF_E_NOT_FOUND;
        return stream_->GetAttributes(attributes);
    }
    HRESULT STDMETHODCALLTYPE SetD3DManager(IUnknown* manager) override {
        if (state_ == State::Shutdown || !stream_) return MF_E_SHUTDOWN;
        if (!manager) {
            stream_->SetD3DManager(nullptr);
            return S_OK;
        }
        ComPtr<IMFDXGIDeviceManager> dxgiManager;
        HRESULT hr = manager->QueryInterface(IID_PPV_ARGS(&dxgiManager));
        if (FAILED(hr)) return hr;
        stream_->SetD3DManager(dxgiManager.Get());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetService(REFGUID service, REFIID interfaceId, LPVOID* object) override {
        (void)service; (void)interfaceId;
        if (!object) return E_POINTER;
        *object = nullptr;
        if (state_ == State::Shutdown) return MF_E_SHUTDOWN;
        return MF_E_UNSUPPORTED_SERVICE;
    }
    HRESULT STDMETHODCALLTYPE KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* bytesReturned) override {
        if (bytesReturned) *bytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* bytesReturned) override {
        if (bytesReturned) *bytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* bytesReturned) override {
        if (bytesReturned) *bytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE CreatePresentationDescriptor(IMFPresentationDescriptor** descriptor) override {
        if (!descriptor) return E_POINTER;
        *descriptor = nullptr;
        if (state_ == State::Shutdown || !presentation_) return MF_E_SHUTDOWN;
        return presentation_->Clone(descriptor);
    }
    HRESULT STDMETHODCALLTYPE GetCharacteristics(DWORD* characteristics) override {
        if (!characteristics) return E_POINTER;
        *characteristics = MFMEDIASOURCE_IS_LIVE;
        return state_ == State::Shutdown ? MF_E_SHUTDOWN : S_OK;
    }
    HRESULT STDMETHODCALLTYPE Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    HRESULT STDMETHODCALLTYPE Shutdown() override {
        if (state_ == State::Shutdown) return S_OK;
        state_ = State::Shutdown;
        if (stream_) stream_->Shutdown();
        stream_.Reset();
        presentation_.Reset();
        if (events_) {
            events_->Shutdown();
            events_.Reset();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Start(IMFPresentationDescriptor* descriptor, const GUID* timeFormat, const PROPVARIANT* startPosition) override {
        if (state_ == State::Shutdown || !events_ || !stream_) return MF_E_SHUTDOWN;
        if (!descriptor || !startPosition) return E_INVALIDARG;
        if (timeFormat && *timeFormat != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;

        DWORD count = 0;
        HRESULT hr = descriptor->GetStreamDescriptorCount(&count);
        if (FAILED(hr)) return hr;
        if (count != 1) return MF_E_INVALIDMEDIATYPE;

        BOOL selected = FALSE;
        ComPtr<IMFStreamDescriptor> selectedDescriptor;
        if (FAILED(hr = descriptor->GetStreamDescriptorByIndex(0, &selected, &selectedDescriptor))) return hr;
        if (!selected) return MF_E_INVALIDREQUEST;

        ComPtr<IMFMediaTypeHandler> typeHandler;
        ComPtr<IMFMediaType> currentType;
        if (FAILED(hr = selectedDescriptor->GetMediaTypeHandler(&typeHandler))) return hr;
        if (FAILED(hr = typeHandler->GetCurrentMediaType(&currentType))) return hr;

        if (FAILED(hr = events_->QueueEventParamUnk(
            streamSelected_ ? MEUpdatedStream : MENewStream, GUID_NULL, S_OK, stream_.Get()))) return hr;
        if (FAILED(hr = stream_->Start(currentType.Get()))) return hr;

        PROPVARIANT startTime;
        PropVariantInit(&startTime);
        startTime.vt = VT_I8;
        startTime.hVal.QuadPart = MFGetSystemTime();
        hr = events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &startTime);
        PropVariantClear(&startTime);
        if (SUCCEEDED(hr)) {
            state_ = State::Started;
            streamSelected_ = true;
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE Stop() override {
        if (state_ == State::Shutdown) return MF_E_SHUTDOWN;
        if (state_ != State::Started) return MF_E_INVALID_STATE_TRANSITION;
        if (stream_) stream_->Stop();
        if (presentation_) presentation_->DeselectStream(0);
        streamSelected_ = false;
        state_ = State::Stopped;
        return QueueEvent(MESourceStopped, GUID_NULL, S_OK, nullptr);
    }

private:
    enum class State { Invalid, Stopped, Started, Shutdown };
    ComPtr<IMFMediaEventQueue> events_;
    ComPtr<IMFAttributes> sourceAttributes_;
    ComPtr<IMFPresentationDescriptor> presentation_;
    ComPtr<GemVirtualCameraStream> stream_;
    bool streamSelected_ = false;
    State state_ = State::Invalid;
};

class GemVirtualCameraFactory final :
    public RuntimeClass<RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IClassFactory> {
public:
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        ComPtr<GemVirtualCameraSource> source = Microsoft::WRL::Make<GemVirtualCameraSource>();
        if (!source) return E_OUTOFMEMORY;
        HRESULT hr = source->Initialize();
        if (FAILED(hr)) return hr;
        return source.CopyTo(iid, object);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};

HRESULT RegisterServer() {
    wchar_t modulePath[MAX_PATH]{};
    DWORD length = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), modulePath, MAX_PATH);
    if (!length || length >= MAX_PATH) return HRESULT_FROM_WIN32(GetLastError());

    wchar_t clsid[64]{};
    StringFromGUID2(CLSID_GemMirroringCameraSource, clsid, ARRAYSIZE(clsid));
    std::wstring key = L"SOFTWARE\\Classes\\CLSID\\";
    key += clsid;
    key += L"\\InprocServer32";

    HKEY handle = nullptr;
    LONG result = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, nullptr, 0,
        KEY_WRITE | KEY_WOW64_64KEY, nullptr, &handle, nullptr);
    if (result != ERROR_SUCCESS) return HRESULT_FROM_WIN32(result);
    result = RegSetValueExW(handle, nullptr, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(modulePath),
        static_cast<DWORD>((wcslen(modulePath) + 1) * sizeof(wchar_t)));
    if (result == ERROR_SUCCESS) {
        const wchar_t threading[] = L"Both";
        result = RegSetValueExW(handle, L"ThreadingModel", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(threading), sizeof(threading));
    }
    RegCloseKey(handle);
    return HRESULT_FROM_WIN32(result);
}

ComPtr<IMFVirtualCamera> gActiveVirtualCamera;
bool gMfStarted = false;
gemm::vcam::SharedFrameRing gFramePublisher;
std::mutex gControlMutex;

} // namespace

extern "C" __declspec(dllexport) HRESULT __stdcall DllGetClassObject(REFCLSID clsid, REFIID iid, void** object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (clsid != CLSID_GemMirroringCameraSource) return CLASS_E_CLASSNOTAVAILABLE;
    auto factory = Microsoft::WRL::Make<GemVirtualCameraFactory>();
    if (!factory) return E_OUTOFMEMORY;
    return factory.CopyTo(iid, object);
}

extern "C" __declspec(dllexport) HRESULT __stdcall DllCanUnloadNow() { return S_FALSE; }
extern "C" __declspec(dllexport) HRESULT __stdcall DllRegisterServer() { return RegisterServer(); }
extern "C" __declspec(dllexport) HRESULT __stdcall DllUnregisterServer() {
    wchar_t clsid[64]{};
    StringFromGUID2(CLSID_GemMirroringCameraSource, clsid, ARRAYSIZE(clsid));
    std::wstring key = L"SOFTWARE\\Classes\\CLSID\\";
    key += clsid;
    const LONG result = RegDeleteTreeW(HKEY_LOCAL_MACHINE, key.c_str());
    return (result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(result);
}

extern "C" __declspec(dllexport) HRESULT gemm_vcam_get_clsid(GUID* outClsid) noexcept {
    if (!outClsid) return E_POINTER;
    *outClsid = CLSID_GemMirroringCameraSource;
    return S_OK;
}

extern "C" __declspec(dllexport) int32_t gemm_vcam_start(const wchar_t* friendlyName) noexcept {
    std::lock_guard<std::mutex> lock(gControlMutex);
    if (gActiveVirtualCamera) return 1;

    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
    if (FAILED(hr)) return 0;
    gMfStarted = true;

    const wchar_t* name = (friendlyName && friendlyName[0]) ? friendlyName : L"Gem Mirroring Camera";
    static constexpr wchar_t kClsidStr[] = L"{9B4F2C10-6D3E-4A81-B75A-2C8E4D1F90A1}";
    hr = MFCreateVirtualCamera(
        MFVirtualCameraType_SoftwareCameraSource,
        MFVirtualCameraLifetime_Session,
        MFVirtualCameraAccess_CurrentUser,
        name,
        kClsidStr,
        nullptr,
        0,
        &gActiveVirtualCamera);

    if (SUCCEEDED(hr)) {
        hr = gActiveVirtualCamera->Start(nullptr);
    }

    if (FAILED(hr)) {
        gActiveVirtualCamera.Reset();
        if (gMfStarted) {
            MFShutdown();
            gMfStarted = false;
        }
        return 0;
    }
    return 1;
}

extern "C" __declspec(dllexport) void gemm_vcam_stop() noexcept {
    std::lock_guard<std::mutex> lock(gControlMutex);
    if (gActiveVirtualCamera) {
        gActiveVirtualCamera->Stop();
        gActiveVirtualCamera->Shutdown();
        gActiveVirtualCamera.Reset();
    }
    if (gMfStarted) {
        MFShutdown();
        gMfStarted = false;
    }
}

extern "C" __declspec(dllexport) int32_t gemm_vcam_publish_bgra(
    const uint8_t* bgra, int32_t width, int32_t height, int32_t stride) noexcept {
    return gFramePublisher.publishBgra(bgra, width, height, stride) ? 1 : 0;
}
