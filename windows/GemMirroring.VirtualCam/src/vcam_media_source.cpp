#define DllGetClassObject DllGetClassObject_WindowsHeaderDeclaration
#define DllCanUnloadNow DllCanUnloadNow_WindowsHeaderDeclaration
#include <windows.h>
#undef DllGetClassObject
#undef DllCanUnloadNow
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mfreadwrite.h>
#include <mfvirtualcamera.h>
#include <ks.h>
#include <ksmedia.h>
#include <wrl.h>
#include <wrl/implements.h>
#include <atomic>
#include <cstring>
#include <string>
#include "vcam_shared_frame.hpp"

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
const CLSID CLSID_GemMirroringScreenSource =
{ 0x9b4f2c10, 0x6d3e, 0x4a81, {0xb7,0x5a,0x2c,0x8e,0x4d,0x1f,0x90,0xa1} };
constexpr wchar_t kFriendlyName[] = L"Gem Mirroring Screen";
constexpr UINT32 kStreamId = 0;
constexpr LONGLONG kFrameDuration = 333333; // 30 FPS

HRESULT CreateVideoType(IMFMediaType** result) {
    if (!result) return E_POINTER;
    *result = nullptr;
    ComPtr<IMFMediaType> type;
    HRESULT hr = MFCreateMediaType(&type);
    if (FAILED(hr)) return hr;
    if (FAILED(hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video))) return hr;
    if (FAILED(hr = type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE))) return hr;
    if (FAILED(hr = MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, gemm::vcam::kWidth, gemm::vcam::kHeight))) return hr;
    if (FAILED(hr = MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, 30, 1))) return hr;
    if (FAILED(hr = MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_DEFAULT_STRIDE, gemm::vcam::kStride))) return hr;
    if (FAILED(hr = type->SetUINT32(MF_MT_SAMPLE_SIZE, gemm::vcam::kFrameBytes))) return hr;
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
        if (FAILED(hr = attributes_->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE))) return hr;
        if (FAILED(hr = attributes_->SetUINT32(MF_DEVICESTREAM_STREAM_ID, kStreamId))) return hr;
        if (FAILED(hr = attributes_->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1))) return hr;
        if (FAILED(hr = attributes_->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, 1))) return hr; // Color frame source

        ComPtr<IMFAttributes> descriptorAttributes;
        if (FAILED(hr = descriptor_->GetAttributes(&descriptorAttributes))) return hr;
        if (FAILED(hr = descriptorAttributes->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE))) return hr;
        if (FAILED(hr = descriptorAttributes->SetUINT32(MF_DEVICESTREAM_STREAM_ID, kStreamId))) return hr;
        if (FAILED(hr = descriptorAttributes->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1))) return hr;
        if (FAILED(hr = descriptorAttributes->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, 1))) return hr;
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

        ComPtr<IMFSample> sample;
        ComPtr<IMFMediaBuffer> buffer;
        HRESULT hr = MFCreateSample(&sample);
        if (FAILED(hr)) return hr;
        if (FAILED(hr = MFCreateMemoryBuffer(gemm::vcam::kFrameBytes, &buffer))) return hr;

        BYTE* destination = nullptr;
        DWORD maxLength = 0, currentLength = 0;
        if (FAILED(hr = buffer->Lock(&destination, &maxLength, &currentLength))) return hr;
        if (!destination || maxLength < gemm::vcam::kFrameBytes) {
            buffer->Unlock();
            return MF_E_BUFFERTOOSMALL;
        }

        if (!frameReader_.read(destination, maxLength)) {
            // A black frame is sent while no phone is connected yet.
            std::memset(destination, 0, gemm::vcam::kFrameBytes);
        }
        buffer->Unlock();

        if (FAILED(hr = buffer->SetCurrentLength(gemm::vcam::kFrameBytes))) return hr;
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
    ComPtr<IMFMediaSource> parent_;
    ComPtr<IMFStreamDescriptor> descriptor_;
    ComPtr<IMFMediaEventQueue> events_;
    ComPtr<IMFAttributes> attributes_;
    gemm::vcam::SharedFrame frameReader_;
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
        if (SUCCEEDED(hr = MFCreateSensorProfileCollection(&profiles))) {
            if (SUCCEEDED(hr = MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, &profile))) {
                if (SUCCEEDED(hr = profile->AddProfileFilter(kStreamId, L"((RES==;FRT<=30,1;SUT==))"))) {
                    if (SUCCEEDED(hr = profiles->AddProfile(profile.Get()))) {
                        sourceAttributes_->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles.Get());
                    }
                }
            }
        }
        if (FAILED(hr)) return hr;

        ComPtr<IMFMediaType> type;
        if (FAILED(hr = CreateVideoType(&type))) return hr;
        ComPtr<IMFStreamDescriptor> streamDescriptor;
        if (FAILED(hr = MFCreateStreamDescriptor(kStreamId, 1, type.GetAddressOf(), &streamDescriptor))) return hr;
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
        (void)manager;
        if (state_ == State::Shutdown) return MF_E_SHUTDOWN;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetService(REFGUID service, REFIID interfaceId, LPVOID* object) override {
        (void)service;
        (void)interfaceId;
        if (!object) return E_POINTER;
        *object = nullptr;
        if (state_ == State::Shutdown) return MF_E_SHUTDOWN;
        return MF_E_UNSUPPORTED_SERVICE;
    }
    HRESULT STDMETHODCALLTYPE KsProperty(PKSPROPERTY property, ULONG propertyLength,
                                           LPVOID propertyData, ULONG dataLength,
                                           ULONG* bytesReturned) override {
        (void)property; (void)propertyLength; (void)propertyData; (void)dataLength;
        if (bytesReturned) *bytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE KsMethod(PKSMETHOD method, ULONG methodLength,
                                         LPVOID methodData, ULONG dataLength,
                                         ULONG* bytesReturned) override {
        (void)method; (void)methodLength; (void)methodData; (void)dataLength;
        if (bytesReturned) *bytesReturned = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    HRESULT STDMETHODCALLTYPE KsEvent(PKSEVENT event, ULONG eventLength,
                                        LPVOID eventData, ULONG dataLength,
                                        ULONG* bytesReturned) override {
        (void)event; (void)eventLength; (void)eventData; (void)dataLength;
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

LONG gObjectCount = 0;

HRESULT RegisterServer() {
    wchar_t modulePath[MAX_PATH]{};
    DWORD length = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), modulePath, MAX_PATH);
    if (!length || length >= MAX_PATH) return HRESULT_FROM_WIN32(GetLastError());

    wchar_t clsid[64]{};
    StringFromGUID2(CLSID_GemMirroringScreenSource, clsid, ARRAYSIZE(clsid));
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
} // namespace

extern "C" __declspec(dllexport) HRESULT __stdcall DllGetClassObject(REFCLSID clsid, REFIID iid, void** object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (clsid != CLSID_GemMirroringScreenSource) return CLASS_E_CLASSNOTAVAILABLE;
    auto factory = Microsoft::WRL::Make<GemVirtualCameraFactory>();
    if (!factory) return E_OUTOFMEMORY;
    return factory.CopyTo(iid, object);
}
extern "C" __declspec(dllexport) HRESULT __stdcall DllCanUnloadNow() { return S_FALSE; }
extern "C" __declspec(dllexport) HRESULT __stdcall DllRegisterServer() { return RegisterServer(); }
extern "C" __declspec(dllexport) HRESULT __stdcall DllUnregisterServer() {
    wchar_t clsid[64]{};
    StringFromGUID2(CLSID_GemMirroringScreenSource, clsid, ARRAYSIZE(clsid));
    std::wstring key = L"SOFTWARE\\Classes\\CLSID\\";
    key += clsid;
    const LONG result = RegDeleteTreeW(HKEY_LOCAL_MACHINE, key.c_str());
    return (result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(result);
}
extern "C" __declspec(dllexport) HRESULT gemm_vcam_get_clsid(GUID* outClsid) noexcept {
    if (!outClsid) return E_POINTER;
    *outClsid = CLSID_GemMirroringScreenSource;
    return S_OK;
}
