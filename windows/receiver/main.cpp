// ScreenShare Receiver (Windows 11). Listens for the iPhone sender, decodes H.264/HEVC (D3D11VA hardware
// decode with software fallback via FFmpeg) and renders with Direct3D 11.
// Keys: F11/Enter fullscreen | M scale mode (fit/stretch/crop/original) | R rotate 90 | wheel zoom | 0 reset
//       T always-on-top | F9 record stream-copy (raw .h264/.hevc to Videos\ScreenShare) | Esc leave fullscreen
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <windns.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/base.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ks.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <mfapi.h>
#include <mfvirtualcamera.h>
#include "../GemMirroring.VirtualCam/include/vcam_shared_frame.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/channel_layout.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}
#include "ss/protocol.h"

using Microsoft::WRL::ComPtr;

static constexpr uint16_t kPort = 5005;

static uint64_t nowNs() {
  static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
  LARGE_INTEGER c; QueryPerformanceCounter(&c);
  return uint64_t(double(c.QuadPart) * 1e9 / double(f.QuadPart));
}

// ---------------- shared state ----------------
struct Item { bool isConfig = false; ss::VideoConfig cfg; std::vector<uint8_t> data; uint64_t sendNs = 0, recvNs = 0; bool key = false; };
struct Nv12 { int w = 0, h = 0; std::vector<uint8_t> y, uv; };

static std::atomic<bool> gVirtualCameraPublishing{false};
static gemm::vcam::SharedFrame gVirtualCameraFrame;
static Microsoft::WRL::ComPtr<IMFVirtualCamera> gVirtualCamera;
static bool gMediaFoundationStarted = false;
static bool gIsSessionWorker = false;

static void setStatus(const std::string& s);
static bool publishVirtualCameraFrame(const Nv12& frame) {
  if (!gVirtualCameraPublishing.load() || frame.w <= 0 || frame.h <= 0) return false;

  const double scale = std::min(
    double(gemm::vcam::kWidth) / double(frame.w),
    double(gemm::vcam::kHeight) / double(frame.h));
  int outputWidth = std::max(2, (int(std::floor(frame.w * scale)) & ~1));
  int outputHeight = std::max(2, (int(std::floor(frame.h * scale)) & ~1));
  outputWidth = std::min<int>(outputWidth, gemm::vcam::kWidth);
  outputHeight = std::min<int>(outputHeight, gemm::vcam::kHeight);

  static thread_local SwsContext* context = nullptr;
  context = sws_getCachedContext(
    context, frame.w, frame.h, AV_PIX_FMT_NV12,
    outputWidth, outputHeight, AV_PIX_FMT_BGRA,
    SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
  if (!context) return false;

  static thread_local std::vector<uint8_t> canvas;
  canvas.assign(gemm::vcam::kFrameBytes, 0);

  const uint8_t* sourcePlanes[4] = { frame.y.data(), frame.uv.data(), nullptr, nullptr };
  const int sourceStrides[4] = { frame.w, frame.w, 0, 0 };
  const int offsetX = ((int(gemm::vcam::kWidth) - outputWidth) / 2) & ~1;
  const int offsetY = ((int(gemm::vcam::kHeight) - outputHeight) / 2) & ~1;
  uint8_t* destinationPlanes[4] = {
    canvas.data() + size_t(offsetY) * gemm::vcam::kStride + size_t(offsetX) * 4,
    nullptr, nullptr, nullptr
  };
  const int destinationStrides[4] = { int(gemm::vcam::kStride), 0, 0, 0 };

  const int rows = sws_scale(context, sourcePlanes, sourceStrides, 0, frame.h,
                             destinationPlanes, destinationStrides);
  if (rows != outputHeight) return false;
  return gVirtualCameraFrame.publish(canvas.data(), canvas.size());
}

static bool startVirtualCamera(HWND owner) {
  if (!gIsSessionWorker) {
    MessageBoxW(owner, L"Open a connected phone-session window first, then start the virtual camera from that window.",
                L"Gem Mirroring Screen", MB_OK | MB_ICONINFORMATION);
    return false;
  }
  if (gVirtualCamera) return true;

  HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
  if (FAILED(hr)) {
    MessageBoxA(owner, "Media Foundation could not start.", "Gem Mirroring Screen", MB_OK | MB_ICONERROR);
    return false;
  }
  gMediaFoundationStarted = true;

  static const wchar_t sourceId[] = L"{9B4F2C10-6D3E-4A81-B75A-2C8E4D1F90A1}";
  hr = MFCreateVirtualCamera(
    MFVirtualCameraType_SoftwareCameraSource,
    MFVirtualCameraLifetime_Session,
    MFVirtualCameraAccess_CurrentUser,
    L"Gem Mirroring Screen",
    sourceId,
    nullptr,
    0,
    &gVirtualCamera
  );
  if (SUCCEEDED(hr)) hr = gVirtualCamera->Start(nullptr);

  if (FAILED(hr)) {
    gVirtualCamera.Reset();
    gMediaFoundationStarted = false;
    MFShutdown();
    MessageBoxW(owner,
      L"Could not start the Gem Mirroring Screen camera. First run Register-GemMirroringVirtualCamera.ps1 from the extracted package as Administrator, then restart ScreenShareReceiver. Also check Windows camera privacy settings.",
      L"Gem Mirroring Screen", MB_OK | MB_ICONWARNING);
    return false;
  }

  gVirtualCameraPublishing = true;
  setStatus("Gem Mirroring Screen virtual camera is active for this phone session.");
  return true;
}

static void stopVirtualCamera() {
  gVirtualCameraPublishing = false;
  if (gVirtualCamera) {
    gVirtualCamera->Stop();
    gVirtualCamera->Shutdown();
    gVirtualCamera.Reset();
  }
  if (gMediaFoundationStarted) {
    MFShutdown();
    gMediaFoundationStarted = false;
  }
}

static std::atomic<bool> gQuit{false};
static std::mutex gSessionM;
static std::mutex gWorkerM;
static std::vector<HANDLE> gSessionWorkers;
static HANDLE gUsbWorkerProcess = nullptr;
static std::atomic<bool> gUsbSessionActive{false};
static std::atomic<int> gBlePeripheralSupported{-1};
static std::mutex gAudioM;
static std::deque<std::vector<uint8_t>> gAudioQueue;
static std::atomic<int> gAudioSampleRate{48000};
static std::atomic<int> gAudioChannels{2};
static std::atomic<bool> gAudioConfigured{false};
static std::atomic<bool> gAudioMuted{false};
static std::atomic<uint64_t> gAudioDropped{0};
static std::string receiverDirectory();
static HANDLE gIproxyProcess = nullptr;
static bool gUsbBridgeAvailable = false;
static std::mutex gQm; static std::condition_variable gQcv; static std::deque<Item> gQ;
static std::atomic<bool> gNeedKey{true}, gRequestKey{false};
static std::mutex gFm; static Nv12 gPending; static bool gHavePending = false;
static HWND gWnd = nullptr;

static std::atomic<uint64_t> sFrames{0}, sBytes{0}, sDropped{0}, sDecodeNsSum{0}, sDecodeCount{0};
static std::atomic<int> sW{0}, sH{0}, sCodec{0}, sStreamRot{0}, sHw{0}, sConnected{0}, sFps{0};
static std::atomic<double> sOneWayMs{-1}, sRttMs{-1};
static std::atomic<bool> gRecord{false};
static std::atomic<bool> gVirtualCameraPublishing{false};
static gemm::vcam::SharedFrame gVirtualCameraFrame;
static Microsoft::WRL::ComPtr<IMFVirtualCamera> gVirtualCamera;
static bool gMediaFoundationStarted = false;
static bool gIsSessionWorker = false;
static std::atomic<uint8_t> gTargetFps{60};
static std::atomic<uint32_t> gTargetBitrateKbps{20000};
static std::atomic<bool> gPreferHevc{false};
static std::atomic<uint16_t> gMaxWidth{0};
static std::atomic<uint16_t> gMaxHeight{0};
static std::atomic<bool> gLowLatency{true};
static std::atomic<size_t> gMaxQueueDepth{3};
static std::string gStatus = "starting";
static std::mutex gStatusM;
static void setStatus(const std::string& s) { std::lock_guard<std::mutex> g(gStatusM); gStatus = s; }


static std::string ffmpegError(int code) {
  char text[AV_ERROR_MAX_STRING_SIZE] = {};
  av_strerror(code, text, sizeof(text));
  return std::string(text);
}

// Convert the captured Annex-B elementary stream to a standard MP4 file.
// The raw stream is retained if FFmpeg cannot safely remux it.
static bool remuxRecordingToMp4(const std::string& rawPath, const std::string& mp4Path) {
  AVFormatContext* input = nullptr;
  AVFormatContext* output = nullptr;
  AVPacket* packet = nullptr;
  AVDictionary* inputOptions = nullptr;
  bool outputOpened = false;
  bool success = false;
  int videoIndex = -1;

  av_dict_set(&inputOptions, "framerate", "60", 0);
  int result = avformat_open_input(&input, rawPath.c_str(), nullptr, &inputOptions);
  av_dict_free(&inputOptions);
  if (result < 0) {
    setStatus("Recording saved as raw stream; MP4 input error: " + ffmpegError(result));
    goto cleanup;
  }

  result = avformat_find_stream_info(input, nullptr);
  if (result < 0) {
    setStatus("Recording saved as raw stream; MP4 probe error: " + ffmpegError(result));
    goto cleanup;
  }

  videoIndex = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (videoIndex < 0) {
    setStatus("Recording saved as raw stream; no video stream found for MP4.");
    goto cleanup;
  }

  result = avformat_alloc_output_context2(&output, nullptr, "mp4", mp4Path.c_str());
  if (result < 0 || !output) {
    setStatus("Recording saved as raw stream; MP4 container unavailable.");
    goto cleanup;
  }

  {
    AVStream* source = input->streams[videoIndex];
    AVStream* destination = avformat_new_stream(output, nullptr);
    if (!destination) {
      setStatus("Recording saved as raw stream; could not create MP4 stream.");
      goto cleanup;
    }
    result = avcodec_parameters_copy(destination->codecpar, source->codecpar);
    if (result < 0) {
      setStatus("Recording saved as raw stream; codec copy failed: " + ffmpegError(result));
      goto cleanup;
    }
    destination->codecpar->codec_tag = 0;
    destination->time_base = source->time_base.num > 0 && source->time_base.den > 0
      ? source->time_base : AVRational{1, 60};
    destination->avg_frame_rate = AVRational{60, 1};
  }

  if (!(output->oformat->flags & AVFMT_NOFILE)) {
    result = avio_open(&output->pb, mp4Path.c_str(), AVIO_FLAG_WRITE);
    if (result < 0) {
      setStatus("Recording saved as raw stream; MP4 file error: " + ffmpegError(result));
      goto cleanup;
    }
    outputOpened = true;
  }

  result = avformat_write_header(output, nullptr);
  if (result < 0) {
    setStatus("Recording saved as raw stream; MP4 header error: " + ffmpegError(result));
    goto cleanup;
  }

  packet = av_packet_alloc();
  if (!packet) {
    setStatus("Recording saved as raw stream; packet allocation failed.");
    goto cleanup;
  }

  {
    AVStream* source = input->streams[videoIndex];
    AVStream* destination = output->streams[0];
    int64_t fallbackPts = 0;
    unsigned int packetCount = 0;
    while ((result = av_read_frame(input, packet)) >= 0) {
      if (packet->stream_index != videoIndex) {
        av_packet_unref(packet);
        continue;
      }
      if (packet->pts == AV_NOPTS_VALUE && packet->dts == AV_NOPTS_VALUE) {
        packet->pts = fallbackPts;
        packet->dts = fallbackPts;
      } else {
        if (packet->pts == AV_NOPTS_VALUE) packet->pts = packet->dts;
        if (packet->dts == AV_NOPTS_VALUE) packet->dts = packet->pts;
      }
      if (packet->duration <= 0) packet->duration = 1;
      fallbackPts = std::max(fallbackPts, packet->pts + packet->duration);
      packet->stream_index = destination->index;
      packet->pos = -1;
      av_packet_rescale_ts(packet, source->time_base, destination->time_base);
      int writeResult = av_interleaved_write_frame(output, packet);
      av_packet_unref(packet);
      if (writeResult < 0) {
        result = writeResult;
        break;
      }
      ++packetCount;
    }
    if (result == AVERROR_EOF && packetCount > 0) {
      result = av_write_trailer(output);
      if (result >= 0) success = true;
    } else if (result >= 0 && packetCount == 0) {
      setStatus("Recording saved as raw stream; MP4 contained no video packets.");
    }
  }

  if (success) {
    DeleteFileA(rawPath.c_str());
    setStatus("Recording saved: " + mp4Path);
  } else if (result < 0 && result != AVERROR_EOF) {
    setStatus("MP4 conversion failed; raw recording kept: " + ffmpegError(result));
  }

cleanup:
  if (packet) av_packet_free(&packet);
  if (outputOpened && output) avio_closep(&output->pb);
  if (output) avformat_free_context(output);
  if (input) avformat_close_input(&input);
  if (!success) DeleteFileA(mp4Path.c_str());
  return success;
}

// ---------------- decoder ----------------
static enum AVPixelFormat getHwFormat(AVCodecContext*, const enum AVPixelFormat* f) {
  for (; *f != AV_PIX_FMT_NONE; f++) if (*f == AV_PIX_FMT_D3D11) return *f;
  return AV_PIX_FMT_NONE;  // forces error -> software fallback
}

struct Decoder {
  AVCodecContext* ctx = nullptr; AVBufferRef* hw = nullptr; SwsContext* sws = nullptr;
  AVFrame *fr = nullptr, *swf = nullptr; AVPacket* pkt = nullptr;
  bool hwOn = false; int errs = 0; ss::Codec codec = ss::Codec::H264;

  void close() {
    if (ctx) avcodec_free_context(&ctx);
    if (hw) av_buffer_unref(&hw);
    if (sws) { sws_freeContext(sws); sws = nullptr; }
    if (fr) av_frame_free(&fr);
    if (swf) av_frame_free(&swf);
    if (pkt) av_packet_free(&pkt);
    hwOn = false;
  }
  bool open(ss::Codec c, bool tryHw) {
    close(); codec = c;
    const AVCodec* dec = avcodec_find_decoder(c == ss::Codec::H264 ? AV_CODEC_ID_H264 : AV_CODEC_ID_HEVC);
    if (!dec) return false;
    ctx = avcodec_alloc_context3(dec);
    ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
    ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (tryHw && av_hwdevice_ctx_create(&hw, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0) == 0) {
      ctx->hw_device_ctx = av_buffer_ref(hw);
      ctx->get_format = getHwFormat;
      ctx->thread_count = 1;
      hwOn = true;
    } else {
      ctx->thread_count = 2;  // low-latency software decode
      ctx->thread_type = FF_THREAD_SLICE;
    }
    if (avcodec_open2(ctx, dec, nullptr) < 0) { if (hwOn) { return open(c, false); } return false; }
    fr = av_frame_alloc(); swf = av_frame_alloc(); pkt = av_packet_alloc();
    errs = 0; sHw = hwOn ? 1 : 0;
    return true;
  }
  // returns true if a frame was produced into out
  bool decode(const Item& it, Nv12& out) {
    if (av_new_packet(pkt, int(it.data.size())) < 0) return false;
    memcpy(pkt->data, it.data.data(), it.data.size());
    int r = avcodec_send_packet(ctx, pkt);
    av_packet_unref(pkt);
    if (r < 0) { if (++errs > 20 && hwOn) { open(codec, false); gNeedKey = true; gRequestKey = true; } return false; }
    bool got = false;
    while (avcodec_receive_frame(ctx, fr) == 0) {
      AVFrame* src = fr;
      if (fr->format == AV_PIX_FMT_D3D11) {
        av_frame_unref(swf);
        if (av_hwframe_transfer_data(swf, fr, 0) < 0) { av_frame_unref(fr); if (++errs > 20) { open(codec, false); gNeedKey = true; gRequestKey = true; return false; } continue; }
        src = swf;
      }
      errs = 0;
      out.w = src->width; out.h = src->height;
      out.y.resize(size_t(out.w) * out.h); out.uv.resize(size_t(out.w) * out.h / 2);
      if (src->format == AV_PIX_FMT_NV12) {
        for (int y = 0; y < out.h; y++) memcpy(&out.y[size_t(y) * out.w], src->data[0] + size_t(y) * src->linesize[0], out.w);
        for (int y = 0; y < out.h / 2; y++) memcpy(&out.uv[size_t(y) * out.w], src->data[1] + size_t(y) * src->linesize[1], out.w);
      } else {
        sws = sws_getCachedContext(sws, src->width, src->height, AVPixelFormat(src->format), out.w, out.h, AV_PIX_FMT_NV12, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        uint8_t* dst[2] = {out.y.data(), out.uv.data()}; int ds[2] = {out.w, out.w};
        sws_scale(sws, src->data, src->linesize, 0, src->height, dst, ds);
      }
      av_frame_unref(fr);
      got = true;
    }
    return got;
  }
};


static enum AVSampleFormat getWasapiSampleFormat(const WAVEFORMATEX* format) {
  if (!format) return AV_SAMPLE_FMT_NONE;
  if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && format->wBitsPerSample == 32) return AV_SAMPLE_FMT_FLT;
  if (format->wFormatTag == WAVE_FORMAT_PCM && format->wBitsPerSample == 16) return AV_SAMPLE_FMT_S16;
  if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
    const auto* extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
    if (IsEqualGUID(extensible->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) && format->wBitsPerSample == 32) return AV_SAMPLE_FMT_FLT;
    if (IsEqualGUID(extensible->SubFormat, KSDATAFORMAT_SUBTYPE_PCM) && format->wBitsPerSample == 16) return AV_SAMPLE_FMT_S16;
  }
  return AV_SAMPLE_FMT_NONE;
}

static void audioThread() {
  HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
    setStatus("Audio output could not initialize COM.");
    return;
  }

  ComPtr<IMMDeviceEnumerator> enumerator;
  HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
  if (FAILED(hr)) {
    setStatus("Audio output device enumeration failed.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  ComPtr<IMMDevice> device;
  hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
  if (FAILED(hr)) {
    setStatus("No default Windows audio output device is available.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  ComPtr<IAudioClient> client;
  hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()));
  if (FAILED(hr)) {
    setStatus("Could not open the Windows audio output device.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  WAVEFORMATEX* mixFormat = nullptr;
  hr = client->GetMixFormat(&mixFormat);
  if (FAILED(hr) || !mixFormat) {
    setStatus("Could not read the Windows audio mix format.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  const AVSampleFormat outputFormat = getWasapiSampleFormat(mixFormat);
  if (outputFormat == AV_SAMPLE_FMT_NONE || mixFormat->nChannels == 0 || mixFormat->nChannels > 8 ||
      mixFormat->nSamplesPerSec < 8000 || mixFormat->nSamplesPerSec > 192000) {
    CoTaskMemFree(mixFormat);
    setStatus("Windows audio format is unsupported; phone audio is disabled.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST,
                          10000000, 0, mixFormat, nullptr);
  if (FAILED(hr)) {
    CoTaskMemFree(mixFormat);
    setStatus("Could not start shared-mode Windows audio output.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  UINT32 bufferFrames = 0;
  hr = client->GetBufferSize(&bufferFrames);
  ComPtr<IAudioRenderClient> renderer;
  if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&renderer));
  if (FAILED(hr) || bufferFrames == 0 || !renderer) {
    CoTaskMemFree(mixFormat);
    setStatus("Could not initialize the Windows audio render buffer.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  hr = client->Start();
  if (FAILED(hr)) {
    CoTaskMemFree(mixFormat);
    setStatus("Windows audio output could not start.");
    if (SUCCEEDED(comResult)) CoUninitialize();
    return;
  }

  const int outputRate = int(mixFormat->nSamplesPerSec);
  const int outputChannels = int(mixFormat->nChannels);
  const int outputBlockAlign = int(mixFormat->nBlockAlign);
  AVChannelLayout outputLayout{};
  av_channel_layout_default(&outputLayout, outputChannels);
  SwrContext* resampler = nullptr;
  int currentInputRate = 0;
  int currentInputChannels = 0;
  std::vector<uint8_t> pendingOutput;
  size_t pendingOffset = 0;

  while (!gQuit) {
    UINT32 padding = 0;
    if (FAILED(client->GetCurrentPadding(&padding))) {
      Sleep(10);
      continue;
    }
    const UINT32 available = bufferFrames > padding ? bufferFrames - padding : 0;
    if (available == 0) {
      Sleep(4);
      continue;
    }

    BYTE* destination = nullptr;
    hr = renderer->GetBuffer(available, &destination);
    if (FAILED(hr) || !destination) {
      Sleep(4);
      continue;
    }
    const size_t availableBytes = size_t(available) * size_t(outputBlockAlign);
    memset(destination, 0, availableBytes);
    size_t writtenBytes = 0;

    while (!gAudioMuted.load() && writtenBytes < availableBytes) {
      if (pendingOffset >= pendingOutput.size()) {
        pendingOutput.clear();
        pendingOffset = 0;

        std::vector<uint8_t> pcm;
        int inputRate = 0, inputChannels = 0;
        {
          std::lock_guard<std::mutex> guard(gAudioM);
          if (!gAudioQueue.empty()) {
            pcm = std::move(gAudioQueue.front());
            gAudioQueue.pop_front();
          }
          inputRate = gAudioSampleRate.load();
          inputChannels = gAudioChannels.load();
        }
        if (pcm.empty() || inputRate <= 0 || inputChannels <= 0) break;

        if (!resampler || currentInputRate != inputRate || currentInputChannels != inputChannels) {
          if (resampler) swr_free(&resampler);
          AVChannelLayout inputLayout{};
          av_channel_layout_default(&inputLayout, inputChannels);
          const int allocationStatus = swr_alloc_set_opts2(&resampler, &outputLayout, outputFormat, outputRate,
                                                           &inputLayout, AV_SAMPLE_FMT_S16, inputRate, 0, nullptr);
          av_channel_layout_uninit(&inputLayout);
          if (allocationStatus < 0 || !resampler || swr_init(resampler) < 0) {
            if (resampler) swr_free(&resampler);
            currentInputRate = 0;
            currentInputChannels = 0;
            break;
          }
          currentInputRate = inputRate;
          currentInputChannels = inputChannels;
        }

        const int inputFrames = int(pcm.size() / size_t(inputChannels * 2));
        const int maxOutputFrames = int(av_rescale_rnd(swr_get_delay(resampler, inputRate) + inputFrames,
                                                       outputRate, inputRate, AV_ROUND_UP));
        if (maxOutputFrames <= 0) break;
        pendingOutput.resize(size_t(maxOutputFrames) * size_t(outputBlockAlign));
        uint8_t* outputPlanes[1] = { pendingOutput.data() };
        const uint8_t* inputPlanes[1] = { pcm.data() };
        const int converted = swr_convert(resampler, outputPlanes, maxOutputFrames, inputPlanes, inputFrames);
        if (converted <= 0) {
          pendingOutput.clear();
          break;
        }
        pendingOutput.resize(size_t(converted) * size_t(outputBlockAlign));
      }

      const size_t bytesToCopy = std::min(availableBytes - writtenBytes, pendingOutput.size() - pendingOffset);
      if (bytesToCopy == 0) break;
      memcpy(destination + writtenBytes, pendingOutput.data() + pendingOffset, bytesToCopy);
      writtenBytes += bytesToCopy;
      pendingOffset += bytesToCopy;
    }

    renderer->ReleaseBuffer(available, writtenBytes == 0 ? AUDCLNT_BUFFERFLAGS_SILENT : 0);
    if (writtenBytes == 0) Sleep(3);
  }

  client->Stop();
  if (resampler) swr_free(&resampler);
  av_channel_layout_uninit(&outputLayout);
  CoTaskMemFree(mixFormat);
  if (SUCCEEDED(comResult)) CoUninitialize();
}

static void decoderThread() {
  Decoder dec; Nv12 out; bool open = false;
  while (!gQuit) {
    Item it;
    {
      std::unique_lock<std::mutex> l(gQm);
      gQcv.wait_for(l, std::chrono::milliseconds(100), [] { return !gQ.empty() || gQuit; });
      if (gQ.empty()) continue;
      it = std::move(gQ.front()); gQ.pop_front();
    }
    if (it.isConfig) {
      sW = it.cfg.width; sH = it.cfg.height; sCodec = int(it.cfg.codec); sStreamRot = it.cfg.rotation; sFps = it.cfg.fps;
      if (!open || dec.codec != it.cfg.codec) { open = dec.open(it.cfg.codec, true); if (!open) setStatus("decoder open failed"); gNeedKey = true; }
      continue;
    }
    if (!open) continue;
    if (gNeedKey) { if (!it.key) { sDropped++; continue; } gNeedKey = false; }
    uint64_t t0 = nowNs();
    if (dec.decode(it, out)) {
      sDecodeNsSum += nowNs() - t0; sDecodeCount++; sFrames++;
      { std::lock_guard<std::mutex> g(gFm); std::swap(gPending, out); gHavePending = true; }
      publishVirtualCameraFrame(out);
      PostMessage(gWnd, WM_APP, 0, 0);
    }
  }
  dec.close();
}

// ---------------- network ----------------
static std::string localIps() {
  char host[256]; gethostname(host, sizeof host);
  addrinfo hints{}, *res = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
  std::string s;
  if (getaddrinfo(host, nullptr, &hints, &res) == 0) {
    for (auto p = res; p; p = p->ai_next) { char b[64]; inet_ntop(AF_INET, &((sockaddr_in*)p->ai_addr)->sin_addr, b, sizeof b); if (!s.empty()) s += ", "; s += b; }
    freeaddrinfo(res);
  }
  return s;
}

static VOID WINAPI dnsCb(DWORD, PVOID, PDNS_SERVICE_INSTANCE) {}
static void advertiseBonjour() {
  char host[256]; gethostname(host, sizeof host);
  std::wstring wh(host, host + strlen(host));
  std::wstring inst = L"ScreenShare-" + wh + L"._screenshare._tcp.local";
  std::wstring hn = wh + L".local";
  PDNS_SERVICE_INSTANCE si = DnsServiceConstructInstance(inst.c_str(), hn.c_str(), nullptr, nullptr, kPort, 0, 0, 0, nullptr, nullptr);
  if (!si) return;
  static DNS_SERVICE_REGISTER_REQUEST rq{}; static DNS_SERVICE_CANCEL cancel{};
  rq.Version = DNS_QUERY_REQUEST_VERSION1; rq.InterfaceIndex = 0; rq.pServiceInstance = si;
  rq.pRegisterCompletionCallback = dnsCb; rq.pQueryContext = nullptr; rq.hCredentials = nullptr; rq.unicastEnabled = FALSE;
  DnsServiceRegister(&rq, &cancel);  // best effort; manual IP still works
}

static bool sendMsg(SOCKET s, ss::Type t, const std::vector<uint8_t>& p) {
  static uint32_t seqs[256] = {};
  auto b = ss::encodeFrame(t, seqs[uint8_t(t)]++, 0, p.data(), p.size());
  size_t o = 0;
  while (o < b.size()) { int w = send(s, (const char*)b.data() + o, int(b.size() - o), 0); if (w <= 0) return false; o += size_t(w); }
  return true;
}

static void handleConnection(SOCKET s, const char* transport) {
  ss::StreamParser parser; std::vector<uint8_t> buf(1 << 16);
  bool haveCfg = false; ss::Codec codec = ss::Codec::H264;
  int64_t bestRtt = INT64_MAX, offset = 0; uint64_t nextPing = 0; double ema = -1;
  std::ofstream rec; bool recWaitKey = false;
  std::string recRawPath, recMp4Path;
  sConnected = 1; sFrames = 0; sDropped = 0; sBytes = 0; sDecodeCount = 0; sDecodeNsSum = 0; sOneWayMs = -1;
  gAudioConfigured = false;
  { std::lock_guard<std::mutex> guard(gAudioM); gAudioQueue.clear(); }
  uint64_t lastRx = nowNs();
  setStatus(std::string("connected over ") + transport);
  while (!gQuit) {
    fd_set f; FD_ZERO(&f); FD_SET(s, &f); timeval tv{0, 20000};
    int r = select(0, &f, nullptr, nullptr, &tv);
    if (r < 0) break;
    uint64_t t = nowNs();
    if (r > 0) {
      int n = recv(s, (char*)buf.data(), int(buf.size()), 0);
      if (n <= 0) break;
      parser.feed(buf.data(), size_t(n)); lastRx = t;
    } else if (t - lastRx > 5000000000ull) { setStatus("connection timed out"); break; }
    ss::Frame fr;
    bool stop = false;
    for (;;) {
      auto st = parser.next(fr);
      if (st == ss::StreamParser::Status::NeedMore) break;
      if (st == ss::StreamParser::Status::Error) { setStatus(std::string("protocol error: ") + parser.error()); stop = true; break; }
      uint64_t rt = nowNs();
      switch (fr.type) {
        case ss::Type::Hello: {
          auto h = ss::decodeHello(fr.payload);
          if (!h || h->role != 0 || !(h->codecMask & 3) || h->protoMin > 1 || h->protoMax < 1) { sendMsg(s, ss::Type::Bye, ss::encode(ss::Bye{1, "incompatible"})); stop = true; break; }
          ss::HelloAck a;
          bool hevcAvailable = (h->codecMask & 2) != 0;
          a.codec = (gPreferHevc.load() && hevcAvailable) ? ss::Codec::HEVC : ss::Codec::H264;
          a.width = gMaxWidth.load(); a.height = gMaxHeight.load();  // zero means native; otherwise maximum bounds
          a.fps = gTargetFps.load();
          a.bitrateKbps = gTargetBitrateKbps.load();
          codec = a.codec; sendMsg(s, ss::Type::HelloAck, ss::encode(a));
          setStatus(std::string("sender: ") + h->name + " over " + transport);
          break;
        }
        case ss::Type::AudioConfig: {
          if (fr.payload.size() != 9 || fr.payload[0] != 1) { stop = true; break; } // PCM S16LE only
          const uint32_t rate = (uint32_t(fr.payload[1]) << 24) | (uint32_t(fr.payload[2]) << 16) |
                                (uint32_t(fr.payload[3]) << 8) | uint32_t(fr.payload[4]);
          const uint8_t channels = fr.payload[5];
          const uint8_t bits = fr.payload[6];
          const uint16_t align = uint16_t((uint16_t(fr.payload[7]) << 8) | fr.payload[8]);
          if (rate < 8000 || rate > 96000 || (channels != 1 && channels != 2) ||
              bits != 16 || align != channels * 2) { stop = true; break; }
          gAudioSampleRate = int(rate);
          gAudioChannels = int(channels);
          gAudioConfigured = true;
          setStatus("Phone app audio connected.");
          break;
        }
        case ss::Type::AudioFrame: {
          if (!gAudioConfigured || fr.payload.size() < 12) { stop = true; break; }
          const uint32_t frames = (uint32_t(fr.payload[8]) << 24) | (uint32_t(fr.payload[9]) << 16) |
                                  (uint32_t(fr.payload[10]) << 8) | uint32_t(fr.payload[11]);
          const int channels = gAudioChannels.load();
          const size_t expected = size_t(frames) * size_t(channels) * 2;
          const size_t bytes = fr.payload.size() - 12;
          if (frames == 0 || frames > 8192 || expected != bytes || bytes > 128 * 1024) { stop = true; break; }
          std::vector<uint8_t> pcm(fr.payload.begin() + 12, fr.payload.end());
          {
            std::lock_guard<std::mutex> guard(gAudioM);
            if (gAudioQueue.size() >= 32) {
              gAudioQueue.pop_front();
              gAudioDropped++;
            }
            gAudioQueue.push_back(std::move(pcm));
          }
          break;
        }
        case ss::Type::VideoConfig: {
          auto c = ss::decodeVideoConfig(fr.payload);
          if (!c) { stop = true; break; }
          haveCfg = true; codec = c->codec;
          Item it; it.isConfig = true; it.cfg = *c;
          { std::lock_guard<std::mutex> g(gQm); gQ.push_back(std::move(it)); } gQcv.notify_one();
          break;
        }
        case ss::Type::VideoFrame: {
          auto v = ss::decodeVideoFrame(fr.payload);
          if (!v || !haveCfg) { stop = true; break; }
          sBytes += v->data.size();
          double ow = double(int64_t(rt) + offset - int64_t(v->sendTimeNs)) / 1e6;
          if (bestRtt != INT64_MAX) { ema = ema < 0 ? ow : ema * 0.9 + ow * 0.1; sOneWayMs = ema; }
          bool wantRec = gRecord.load();
          if (wantRec && !rec.is_open()) {
            char* up = nullptr; size_t len = 0; _dupenv_s(&up, &len, "USERPROFILE");
            std::string dir = std::string(up ? up : ".") + "\\Videos\\ScreenShare"; free(up);
            CreateDirectoryA((std::string(dir.substr(0, dir.rfind('\\')))).c_str(), nullptr); CreateDirectoryA(dir.c_str(), nullptr);
            SYSTEMTIME st; GetLocalTime(&st); char fn[64];
            snprintf(fn, sizeof fn, "\\%04d%02d%02d-%02d%02d%02d-pid%lu.%s", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, GetCurrentProcessId(), codec == ss::Codec::H264 ? "h264" : "hevc");
            recRawPath = dir + fn;
            recMp4Path = recRawPath.substr(0, recRawPath.find_last_of('.')) + ".mp4";
            rec.open(recRawPath, std::ios::binary); recWaitKey = true;
          }
          if (!wantRec && rec.is_open()) {
            rec.close();
            if (!recRawPath.empty()) remuxRecordingToMp4(recRawPath, recMp4Path);
            recRawPath.clear(); recMp4Path.clear();
          }
          if (rec.is_open()) { if (v->keyframe) recWaitKey = false; if (!recWaitKey) rec.write((const char*)v->data.data(), std::streamsize(v->data.size())); }
          Item it; it.data = std::move(v->data); it.sendNs = v->sendTimeNs; it.recvNs = rt; it.key = v->keyframe;
          {
            std::lock_guard<std::mutex> g(gQm);
            if (gQ.size() > gMaxQueueDepth.load()) { sDropped += gQ.size(); gQ.clear(); gNeedKey = true; gRequestKey = true; }  // drop backlog and request keyframe
            gQ.push_back(std::move(it));
          }
          gQcv.notify_one();
          break;
        }
        case ss::Type::Pong: {
          auto p = ss::decodePong(fr.payload);
          if (!p) break;
          int64_t rtt = int64_t(rt - p->t1) - int64_t(p->t3 - p->t2);
          if (rtt >= 0 && rtt < bestRtt) { bestRtt = rtt; offset = ((int64_t(p->t2) - int64_t(p->t1)) + (int64_t(p->t3) - int64_t(rt))) / 2; sRttMs = double(rtt) / 1e6; }
          break;
        }
        case ss::Type::Bye: stop = true; break;
        default: break;
      }
      if (stop) break;
    }
    if (stop) break;
    if (haveCfg && t >= nextPing) { sendMsg(s, ss::Type::Ping, ss::encode(ss::Ping{nowNs()})); nextPing = t + 500000000ull; if (bestRtt != INT64_MAX && (nextPing / 500000000ull) % 20 == 0) bestRtt = INT64_MAX; }
    if (gRequestKey.exchange(false)) sendMsg(s, ss::Type::RequestKeyframe, {});
  }
  if (rec.is_open()) {
    rec.close();
    if (!recRawPath.empty()) remuxRecordingToMp4(recRawPath, recMp4Path);
  }
  gRecord = false;
  gAudioConfigured = false;
  { std::lock_guard<std::mutex> guard(gAudioM); gAudioQueue.clear(); }
  sConnected = 0; closesocket(s);
}

static void bluetoothCapabilityThread() {
  try {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    const auto adapter = winrt::Windows::Devices::Bluetooth::BluetoothAdapter::GetDefaultAsync().get();
    const bool supported = adapter && adapter.IsPeripheralRoleSupported();
    gBlePeripheralSupported = supported ? 1 : 0;
    setStatus(supported
      ? "Bluetooth: BLE peripheral mode supported. iPhone HID control is not enabled yet."
      : "Bluetooth: peripheral mode unavailable on this adapter. Wi-Fi/USB mirroring remains available.");
    winrt::uninit_apartment();
  } catch (const winrt::hresult_error&) {
    gBlePeripheralSupported = 0;
    setStatus("Bluetooth capability check failed; iPhone HID control is unavailable.");
    try { winrt::uninit_apartment(); } catch (...) {}
  } catch (...) {
    gBlePeripheralSupported = 0;
    setStatus("Bluetooth capability check failed; iPhone HID control is unavailable.");
    try { winrt::uninit_apartment(); } catch (...) {}
  }
}


namespace gatt = winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;
namespace streams = winrt::Windows::Storage::Streams;

static winrt::guid bleUuid(uint32_t shortId) {
  return winrt::guid{shortId, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};
}

static streams::IBuffer makeGattBuffer(const std::vector<uint8_t>& bytes) {
  streams::DataWriter writer;
  for (uint8_t byte : bytes) writer.WriteByte(byte);
  return writer.DetachBuffer();
}

class BluetoothHidDevice {
 public:
  bool start(std::string& error) {
    if (active_.load()) return true;
    if (worker_.joinable()) worker_.join();

    stopRequested_ = false;
    std::promise<std::string> ready;
    auto result = ready.get_future();
    worker_ = std::thread([this, signal = std::move(ready)]() mutable {
      bool apartmentInitialized = false;
      bool startupSignalled = false;
      try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        apartmentInitialized = true;

        const auto adapter = winrt::Windows::Devices::Bluetooth::BluetoothAdapter::GetDefaultAsync().get();
        if (!adapter || !adapter.IsPeripheralRoleSupported()) {
          throw std::runtime_error("This Bluetooth adapter cannot operate as a BLE peripheral. Use a compatible adapter.");
        }
        gBlePeripheralSupported = 1;

        createGattDatabase();
        hidProvider_.StartAdvertising();
        batteryProvider_.StartAdvertising();
        deviceInfoProvider_.StartAdvertising();
        active_ = true;
        signal.set_value("");
        startupSignalled = true;
        setStatus("Bluetooth HID is advertising. Pair the PC from iPhone Settings → Bluetooth.");

        for (;;) {
          QueuedReport report;
          {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueChanged_.wait(lock, [this] { return stopRequested_.load() || !queue_.empty(); });
            if (stopRequested_.load() && queue_.empty()) break;
            report = std::move(queue_.front());
            queue_.pop_front();
          }

          try {
            const auto& characteristic = report.mouse ? mouseReport_ : keyboardReport_;
            // NotifyValueAsync safely returns a GATT status when no phone is subscribed.
            characteristic.NotifyValueAsync(makeGattBuffer(report.bytes)).get();
          } catch (const winrt::hresult_error& e) {
            setStatus("Bluetooth HID report failed: " + winrt::to_string(e.message()));
          } catch (...) {
            setStatus("Bluetooth HID report could not be delivered.");
          }
        }

        stopProviders();
        active_ = false;
        if (apartmentInitialized) winrt::uninit_apartment();
      } catch (const winrt::hresult_error& e) {
        active_ = false;
        stopProviders();
        if (!startupSignalled) signal.set_value("Bluetooth HID setup failed: " + winrt::to_string(e.message()));
        if (apartmentInitialized) {
          try { winrt::uninit_apartment(); } catch (...) {}
        }
      } catch (const std::exception& e) {
        active_ = false;
        stopProviders();
        if (!startupSignalled) signal.set_value(e.what());
        if (apartmentInitialized) {
          try { winrt::uninit_apartment(); } catch (...) {}
        }
      } catch (...) {
        active_ = false;
        stopProviders();
        if (!startupSignalled) signal.set_value("Unknown Bluetooth HID setup error.");
        if (apartmentInitialized) {
          try { winrt::uninit_apartment(); } catch (...) {}
        }
      }
    });

    error = result.get();
    if (!error.empty()) {
      stopRequested_ = true;
      queueChanged_.notify_all();
      if (worker_.joinable()) worker_.join();
      return false;
    }
    return true;
  }

  void stop() {
    stopRequested_ = true;
    queueChanged_.notify_all();
    if (worker_.joinable()) worker_.join();
    active_ = false;
    {
      std::lock_guard<std::mutex> lock(queueMutex_);
      queue_.clear();
    }
  }

  bool active() const { return active_.load(); }

  void sendKeyboard(const std::array<uint8_t, 8>& report) {
    enqueue(false, std::vector<uint8_t>(report.begin(), report.end()));
  }

  void sendMouse(const std::array<uint8_t, 4>& report) {
    enqueue(true, std::vector<uint8_t>(report.begin(), report.end()));
  }

 private:
  struct QueuedReport {
    bool mouse = false;
    std::vector<uint8_t> bytes;
  };

  std::atomic<bool> active_{false};
  std::atomic<bool> stopRequested_{false};
  std::thread worker_;
  std::mutex queueMutex_;
  std::condition_variable queueChanged_;
  std::deque<QueuedReport> queue_;
  gatt::GattServiceProvider hidProvider_{nullptr};
  gatt::GattServiceProvider batteryProvider_{nullptr};
  gatt::GattServiceProvider deviceInfoProvider_{nullptr};
  gatt::GattLocalCharacteristic keyboardReport_{nullptr};
  gatt::GattLocalCharacteristic mouseReport_{nullptr};
  gatt::GattLocalCharacteristic protocolMode_{nullptr};

  static gatt::GattServiceProvider createProvider(uint32_t serviceUuid) {
    const auto result = gatt::GattServiceProvider::CreateAsync(bleUuid(serviceUuid)).get();
    if (result.Error() != winrt::Windows::Devices::Bluetooth::BluetoothError::Success) {
      throw std::runtime_error("Windows could not create a Bluetooth HID service.");
    }
    return result.ServiceProvider();
  }

  static gatt::GattLocalCharacteristic createCharacteristic(
      const gatt::GattLocalService& service,
      uint32_t characteristicUuid,
      gatt::GattCharacteristicProperties properties,
      const std::vector<uint8_t>& initialValue,
      bool protectRead,
      bool protectWrite) {
    gatt::GattLocalCharacteristicParameters parameters;
    parameters.CharacteristicProperties(properties);
    if (!initialValue.empty()) parameters.StaticValue(makeGattBuffer(initialValue));
    if (protectRead) parameters.ReadProtectionLevel(gatt::GattProtectionLevel::EncryptionRequired);
    if (protectWrite) parameters.WriteProtectionLevel(gatt::GattProtectionLevel::EncryptionRequired);

    const auto result = service.CreateCharacteristicAsync(bleUuid(characteristicUuid), parameters).get();
    if (result.Error() != winrt::Windows::Devices::Bluetooth::BluetoothError::Success) {
      throw std::runtime_error("Windows could not create a required Bluetooth HID characteristic.");
    }
    return result.Characteristic();
  }

  static void addReportReference(const gatt::GattLocalCharacteristic& characteristic, uint8_t reportId) {
    gatt::GattLocalDescriptorParameters parameters;
    parameters.ReadProtectionLevel(gatt::GattProtectionLevel::EncryptionRequired);
    parameters.StaticValue(makeGattBuffer({reportId, 0x01})); // Input Report
    const auto result = characteristic.CreateDescriptorAsync(bleUuid(0x2908), parameters).get();
    if (result.Error() != winrt::Windows::Devices::Bluetooth::BluetoothError::Success) {
      throw std::runtime_error("Windows could not create the HID Report Reference descriptor.");
    }
  }

  void createGattDatabase() {
    // HID over GATT requires the HID service and companion Battery and Device Information services.
    hidProvider_ = createProvider(0x1812);
    batteryProvider_ = createProvider(0x180F);
    deviceInfoProvider_ = createProvider(0x180A);

    auto hid = hidProvider_.Service();
    createCharacteristic(hid, 0x2A4A, gatt::GattCharacteristicProperties::Read,
                         {0x11, 0x01, 0x00, 0x02}, true, false); // HID Information v1.11
    createCharacteristic(hid, 0x2A4B, gatt::GattCharacteristicProperties::Read,
                         {
                           0x05,0x01,0x09,0x06,0xA1,0x01,0x85,0x01,
                           0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,
                           0x75,0x01,0x95,0x08,0x81,0x02,0x75,0x08,0x95,0x01,0x81,0x01,
                           0x05,0x08,0x19,0x01,0x29,0x05,0x75,0x01,0x95,0x05,0x91,0x02,
                           0x75,0x03,0x95,0x01,0x91,0x01,
                           0x05,0x07,0x19,0x00,0x29,0x65,0x15,0x00,0x25,0x65,
                           0x75,0x08,0x95,0x06,0x81,0x00,0xC0,
                           0x05,0x01,0x09,0x02,0xA1,0x01,0x85,0x02,
                           0x09,0x01,0xA1,0x00,
                           0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
                           0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x01,
                           0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7F,
                           0x75,0x08,0x95,0x02,0x81,0x06,
                           0x09,0x38,0x15,0x81,0x25,0x7F,0x75,0x08,0x95,0x01,0x81,0x06,
                           0xC0,0xC0
                         }, true, false); // Keyboard + relative mouse report map
    protocolMode_ = createCharacteristic(hid, 0x2A4E,
        gatt::GattCharacteristicProperties::Read |
        gatt::GattCharacteristicProperties::Write |
        gatt::GattCharacteristicProperties::WriteWithoutResponse,
        {0x01}, true, true);
    protocolMode_.WriteRequested([this](gatt::GattLocalCharacteristic const&,
                                        gatt::GattWriteRequestedEventArgs const& args) {
      auto deferral = args.GetDeferral();
      try {
        const auto request = args.GetRequestAsync().get();
        streams::DataReader reader = streams::DataReader::FromBuffer(request.Value());
        if (reader.UnconsumedBufferLength() > 0) protocolModeValue_ = reader.ReadByte();
        if (request.Option() == gatt::GattWriteOption::WriteWithResponse) request.Respond();
      } catch (...) {}
      deferral.Complete();
    });

    auto controlPoint = createCharacteristic(hid, 0x2A4C,
        gatt::GattCharacteristicProperties::WriteWithoutResponse, {}, false, true);
    controlPoint.WriteRequested([](gatt::GattLocalCharacteristic const&,
                                   gatt::GattWriteRequestedEventArgs const& args) {
      auto deferral = args.GetDeferral();
      try {
        const auto request = args.GetRequestAsync().get();
        if (request.Option() == gatt::GattWriteOption::WriteWithResponse) request.Respond();
      } catch (...) {}
      deferral.Complete();
    });

    keyboardReport_ = createCharacteristic(hid, 0x2A4D,
        gatt::GattCharacteristicProperties::Read | gatt::GattCharacteristicProperties::Notify,
        std::vector<uint8_t>(8, 0), true, false);
    mouseReport_ = createCharacteristic(hid, 0x2A4D,
        gatt::GattCharacteristicProperties::Read | gatt::GattCharacteristicProperties::Notify,
        std::vector<uint8_t>(4, 0), true, false);
    addReportReference(keyboardReport_, 0x01);
    addReportReference(mouseReport_, 0x02);
    keyboardReport_.SubscribedClientsChanged([this](auto const&, auto const&) {
      const auto clients = keyboardReport_.SubscribedClients();
      setStatus(clients.First().HasCurrent()
        ? "iPhone subscribed to Bluetooth HID. Click the receiver window and use its mouse/keyboard."
        : "Bluetooth HID is advertising. Pair the PC from iPhone Settings → Bluetooth.");
    });

    auto battery = batteryProvider_.Service();
    createCharacteristic(battery, 0x2A19, gatt::GattCharacteristicProperties::Read,
                         {100}, true, false);

    auto deviceInfo = deviceInfoProvider_.Service();
    createCharacteristic(deviceInfo, 0x2A29, gatt::GattCharacteristicProperties::Read,
                         {'G','e','m',' ','M','i','r','r','o','r','i','n','g'}, true, false);
    createCharacteristic(deviceInfo, 0x2A24, gatt::GattCharacteristicProperties::Read,
                         {'S','c','r','e','e','n',' ','M','i','r','r','o','r','i','n','g'}, true, false);
    createCharacteristic(deviceInfo, 0x2A50, gatt::GattCharacteristicProperties::Read,
                         {0x02,0x00,0x00,0x01,0x00,0x01,0x00}, true, false);
  }

  void enqueue(bool mouse, std::vector<uint8_t> bytes) {
    if (!active_.load()) return;
    {
      std::lock_guard<std::mutex> lock(queueMutex_);
      if (queue_.size() >= 128) {
        // Coalesce old pointer reports, but keep keyboard transitions in order.
        if (mouse) {
          auto it = std::find_if(queue_.begin(), queue_.end(), [](const QueuedReport& r) { return r.mouse; });
          if (it != queue_.end()) queue_.erase(it);
          else return;
        } else {
          return;
        }
      }
      queue_.push_back(QueuedReport{mouse, std::move(bytes)});
    }
    queueChanged_.notify_one();
  }

  void stopProviders() noexcept {
    try { if (hidProvider_) hidProvider_.StopAdvertising(); } catch (...) {}
    try { if (batteryProvider_) batteryProvider_.StopAdvertising(); } catch (...) {}
    try { if (deviceInfoProvider_) deviceInfoProvider_.StopAdvertising(); } catch (...) {}
    keyboardReport_ = nullptr;
    mouseReport_ = nullptr;
    protocolMode_ = nullptr;
    hidProvider_ = nullptr;
    batteryProvider_ = nullptr;
    deviceInfoProvider_ = nullptr;
  }

  std::atomic<uint8_t> protocolModeValue_{1};
};

static BluetoothHidDevice gBluetoothHid;
static std::atomic<bool> gBleInputMode{false};
static std::array<bool, 256> gBlePressedKeys{};
static uint8_t gBleModifiers = 0;
static uint8_t gBleMouseButtons = 0;
static POINT gBleLastMouse{};
static bool gBleHasMousePosition = false;

static uint8_t mapVirtualKeyToHid(WPARAM key, LPARAM flags) {
  if (key >= 'A' && key <= 'Z') return uint8_t(0x04 + key - 'A');
  if (key >= '1' && key <= '9') return uint8_t(0x1E + key - '1');
  if (key == '0') return 0x27;
  if (key >= VK_F1 && key <= VK_F12) return uint8_t(0x3A + key - VK_F1);
  switch (key) {
    case VK_RETURN: return 0x28;
    case VK_ESCAPE: return 0x29;
    case VK_BACK: return 0x2A;
    case VK_TAB: return 0x2B;
    case VK_SPACE: return 0x2C;
    case VK_OEM_MINUS: return 0x2D;
    case VK_OEM_PLUS: return 0x2E;
    case VK_OEM_4: return 0x2F;
    case VK_OEM_6: return 0x30;
    case VK_OEM_5: return 0x31;
    case VK_OEM_3: return 0x32;
    case VK_OEM_1: return 0x33;
    case VK_OEM_7: return 0x34;
    case VK_OEM_COMMA: return 0x36;
    case VK_OEM_PERIOD: return 0x37;
    case VK_OEM_2: return 0x38;
    case VK_CAPITAL: return 0x39;
    case VK_SNAPSHOT: return 0x46;
    case VK_SCROLL: return 0x47;
    case VK_PAUSE: return 0x48;
    case VK_INSERT: return 0x49;
    case VK_HOME: return 0x4A;
    case VK_PRIOR: return 0x4B;
    case VK_DELETE: return 0x4C;
    case VK_END: return 0x4D;
    case VK_NEXT: return 0x4E;
    case VK_RIGHT: return 0x4F;
    case VK_LEFT: return 0x50;
    case VK_DOWN: return 0x51;
    case VK_UP: return 0x52;
    case VK_NUMLOCK: return 0x53;
    case VK_DIVIDE: return 0x54;
    case VK_MULTIPLY: return 0x55;
    case VK_SUBTRACT: return 0x56;
    case VK_ADD: return 0x57;
    case VK_DECIMAL: return 0x63;
    case VK_NUMPAD0: return 0x62;
    case VK_NUMPAD1: return 0x59;
    case VK_NUMPAD2: return 0x5A;
    case VK_NUMPAD3: return 0x5B;
    case VK_NUMPAD4: return 0x5C;
    case VK_NUMPAD5: return 0x5D;
    case VK_NUMPAD6: return 0x5E;
    case VK_NUMPAD7: return 0x5F;
    case VK_NUMPAD8: return 0x60;
    case VK_NUMPAD9: return 0x61;
    case VK_SHIFT: {
      const UINT scan = (UINT(flags) >> 16) & 0xFF;
      return MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX) == VK_RSHIFT ? 0xE5 : 0xE1;
    }
    case VK_CONTROL: return (flags & (1LL << 24)) ? 0xE4 : 0xE0;
    case VK_MENU: return (flags & (1LL << 24)) ? 0xE6 : 0xE2;
    case VK_LWIN: return 0xE3;
    case VK_RWIN: return 0xE7;
    default: return 0;
  }
}

static void sendBleKeyboardKey(WPARAM key, LPARAM flags, bool down) {
  const uint8_t usage = mapVirtualKeyToHid(key, flags);
  if (usage == 0) return;
  if (usage >= 0xE0 && usage <= 0xE7) {
    const uint8_t mask = uint8_t(1u << (usage - 0xE0));
    if (down) gBleModifiers |= mask; else gBleModifiers &= uint8_t(~mask);
  } else {
    gBlePressedKeys[usage] = down;
  }

  std::array<uint8_t, 8> report{};
  report[0] = gBleModifiers;
  size_t output = 2;
  for (size_t code = 1; code < gBlePressedKeys.size(); ++code) {
    if (!gBlePressedKeys[code]) continue;
    if (output < report.size()) report[output++] = uint8_t(code);
    else {
      std::fill(report.begin() + 2, report.end(), uint8_t(0x01)); // HID ErrorRollOver
      break;
    }
  }
  gBluetoothHid.sendKeyboard(report);
}

static int8_t clampHidDelta(int value) {
  return int8_t(std::clamp(value, -127, 127));
}

static void sendBleMouseReport(int dx, int dy, int wheel) {
  std::array<uint8_t, 4> report{
    gBleMouseButtons,
    uint8_t(clampHidDelta(dx)),
    uint8_t(clampHidDelta(dy)),
    uint8_t(clampHidDelta(wheel))
  };
  gBluetoothHid.sendMouse(report);
}


static void pruneSessionWorkersLocked() {
  for (auto it = gSessionWorkers.begin(); it != gSessionWorkers.end();) {
    HANDLE process = *it;
    if (process == gUsbWorkerProcess) {
      ++it;
      continue;
    }
    if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0) {
      CloseHandle(process);
      it = gSessionWorkers.erase(it);
    } else {
      ++it;
    }
  }
}

static size_t activeSessionCountLocked() {
  pruneSessionWorkersLocked();
  return gSessionWorkers.size();
}

static void rejectAtSessionLimit(SOCKET client) {
  // Drain the phone's initial HELLO before sending BYE. Closing a TCP socket with
  // unread inbound bytes can produce an RST and discard the rejection packet.
  char discard[4096];
  const ULONGLONG deadline = GetTickCount64() + 1000;
  bool receivedAny = false;
  while (GetTickCount64() < deadline) {
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(client, &readable);
    timeval wait{0, 50000};
    const int ready = select(0, &readable, nullptr, nullptr, &wait);
    if (ready <= 0) {
      if (receivedAny) break;
      continue;
    }
    const int got = recv(client, discard, sizeof(discard), 0);
    if (got <= 0) break;
    receivedAny = true;
  }
  const bool sent = sendMsg(client, ss::Type::Bye,
                            ss::encode(ss::Bye{2, "The current build supports two simultaneous phone sessions."}));
  if (sent) {
    shutdown(client, SD_SEND);
    Sleep(25);
  }
  closesocket(client);
}

static bool spawnSessionWorker(SOCKET client, const char* transport) {
  std::lock_guard<std::mutex> guard(gWorkerM);
  const size_t active = activeSessionCountLocked();
  if (active >= 2) {
    rejectAtSessionLimit(client);
    setStatus("Two phone sessions are already active; rejected another connection.");
    return false;
  }

  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;
  HANDLE readPipe = nullptr, writePipe = nullptr;
  if (!CreatePipe(&readPipe, &writePipe, &security, 0)) {
    closesocket(client);
    setStatus("Could not create the multi-device session handoff pipe.");
    return false;
  }
  SetHandleInformation(writePipe, HANDLE_FLAG_INHERIT, 0);

  char module[MAX_PATH] = {};
  DWORD moduleLength = GetModuleFileNameA(nullptr, module, MAX_PATH);
  if (moduleLength == 0 || moduleLength >= MAX_PATH) {
    CloseHandle(readPipe); CloseHandle(writePipe); closesocket(client);
    setStatus("Could not locate the receiver executable for another phone session.");
    return false;
  }

  const int transportId = (transport && strcmp(transport, "USB") == 0) ? 1 : 0;
  std::string command = "\"" + std::string(module) + "\" --session-worker " +
                        std::to_string(reinterpret_cast<uintptr_t>(readPipe)) + " " +
                        std::to_string(transportId);
  std::vector<char> mutableCommand(command.begin(), command.end());
  mutableCommand.push_back('\0');

  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessA(module, mutableCommand.data(), nullptr, nullptr, TRUE, 0,
                      nullptr, receiverDirectory().c_str(), &startup, &process)) {
    CloseHandle(readPipe); CloseHandle(writePipe); closesocket(client);
    setStatus("Could not launch a separate window for this phone.");
    return false;
  }

  WSAPROTOCOL_INFO protocolInfo{};
  int duplicateResult = WSADuplicateSocketA(client, process.dwProcessId, &protocolInfo);
  DWORD written = 0;
  bool pipeOk = duplicateResult == 0 &&
                WriteFile(writePipe, &protocolInfo, DWORD(sizeof(protocolInfo)), &written, nullptr) &&
                written == sizeof(protocolInfo);
  CloseHandle(writePipe);
  CloseHandle(readPipe);
  CloseHandle(process.hThread);
  // Give the child time to consume WSAPROTOCOL_INFO and materialize its socket handle.
  Sleep(250);
  closesocket(client);

  if (!pipeOk) {
    TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hProcess);
    setStatus("Could not hand the phone connection to its own receiver window.");
    return false;
  }

  gSessionWorkers.push_back(process.hProcess);
  if (transportId == 1) {
    gUsbWorkerProcess = process.hProcess;
    gUsbSessionActive = true;
  }
  setStatus("Active phone windows: " + std::to_string(gSessionWorkers.size()) + " / 2");
  return true;
}

static bool isSessionWorker(LPSTR commandLine) {
  return commandLine && strstr(commandLine, "--session-worker") != nullptr;
}

static bool readWorkerSocket(LPSTR commandLine, SOCKET& socketOut, std::string& transportOut) {
  std::istringstream arguments(commandLine ? commandLine : "");
  std::string flag;
  unsigned long long pipeValue = 0;
  int transportId = 0;
  if (!(arguments >> flag >> pipeValue >> transportId) || flag != "--session-worker") return false;

  HANDLE pipe = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(pipeValue));
  WSAPROTOCOL_INFO protocolInfo{};
  DWORD received = 0;
  const BOOL readOk = ReadFile(pipe, &protocolInfo, DWORD(sizeof(protocolInfo)), &received, nullptr);
  CloseHandle(pipe);
  if (!readOk || received != sizeof(protocolInfo)) return false;

  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
  socketOut = WSASocket(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO,
                        &protocolInfo, 0, WSA_FLAG_OVERLAPPED);
  if (socketOut == INVALID_SOCKET) {
    WSACleanup();
    return false;
  }
  transportOut = transportId == 1 ? "USB" : "Wi-Fi";
  int one = 1;
  setsockopt(socketOut, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
  return true;
}

static void netThread() {
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    setStatus("Winsock startup failed.");
    return;
  }
  SOCKET l = socket(AF_INET, SOCK_STREAM, 0);
  if (l == INVALID_SOCKET) {
    setStatus("Could not create Wi-Fi listener socket.");
    WSACleanup();
    return;
  }
  int one = 1; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
  sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons(kPort);
  if (bind(l, (sockaddr*)&a, sizeof a) != 0 || listen(l, 8) != 0) { setStatus("cannot listen on port 5005 (in use?)"); closesocket(l); WSACleanup(); return; }
  advertiseBonjour();
  while (!gQuit) {
    setStatus("waiting for iPhone on " + localIps() + " port " + std::to_string(kPort));
    fd_set f; FD_ZERO(&f); FD_SET(l, &f); timeval tv{0, 200000};
    if (select(0, &f, nullptr, nullptr, &tv) <= 0) continue;
    SOCKET c = accept(l, nullptr, nullptr);
    if (c == INVALID_SOCKET) continue;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
    spawnSessionWorker(c, "Wi-Fi");
  }
  closesocket(l);
  WSACleanup();
}

static std::string receiverDirectory() {
  char module[MAX_PATH] = {};
  DWORD length = GetModuleFileNameA(nullptr, module, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) return ".";
  std::string path(module, length);
  size_t slash = path.find_last_of("\\/");
  return slash == std::string::npos ? "." : path.substr(0, slash);
}

static bool startIproxyBridge() {
  const std::string directory = receiverDirectory();
  const std::string executable = directory + "\\iproxy.exe";
  DWORD attributes = GetFileAttributesA(executable.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
    setStatus("Wi-Fi ready. For USB, install Apple Devices/iTunes and place iproxy.exe beside this program.");
    return false;
  }

  std::string command = "\"" + executable + "\" 5505:5005";
  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  std::vector<char> mutableCommand(command.begin(), command.end());
  mutableCommand.push_back('\0');
  if (!CreateProcessA(executable.c_str(), mutableCommand.data(), nullptr, nullptr, FALSE,
                      CREATE_NO_WINDOW, nullptr, directory.c_str(), &startup, &process)) {
    setStatus("Wi-Fi ready. Could not start iproxy.exe for USB transport.");
    return false;
  }
  CloseHandle(process.hThread);
  gIproxyProcess = process.hProcess;
  gUsbBridgeAvailable = true;
  setStatus("USB bridge running. Connect the iPhone with a data-capable cable.");
  return true;
}

static SOCKET connectIproxyLoopback() {
  SOCKET client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (client == INVALID_SOCKET) return INVALID_SOCKET;
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(5505);
  inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
  if (connect(client, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
    closesocket(client);
    return INVALID_SOCKET;
  }
  int one = 1;
  setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof(one));
  return client;
}

static void usbThread() {
  WSADATA data{};
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return;
  if (!startIproxyBridge()) {
    WSACleanup();
    return;
  }

  while (!gQuit) {
    if (gUsbSessionActive.load()) {
      HANDLE usbProcess = nullptr;
      {
        std::lock_guard<std::mutex> guard(gWorkerM);
        usbProcess = gUsbWorkerProcess;
      }
      if (usbProcess && WaitForSingleObject(usbProcess, 300) == WAIT_OBJECT_0) {
        std::lock_guard<std::mutex> guard(gWorkerM);
        if (gUsbWorkerProcess == usbProcess) {
          CloseHandle(gUsbWorkerProcess);
          gSessionWorkers.erase(std::remove(gSessionWorkers.begin(), gSessionWorkers.end(), usbProcess), gSessionWorkers.end());
          gUsbWorkerProcess = nullptr;
          gUsbSessionActive = false;
        }
      }
      continue;
    }

    SOCKET client = connectIproxyLoopback();
    if (client == INVALID_SOCKET) {
      Sleep(1000);
      continue;
    }

    // iproxy may accept a localhost socket even when the iPhone side is unavailable.
    // Wait briefly for the ReplayKit extension's HELLO frame before switching transports.
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(client, &readable);
    timeval waitForHello{1, 0};
    int ready = select(0, &readable, nullptr, nullptr, &waitForHello);
    char magic[2] = {};
    int peeked = ready > 0 ? recv(client, magic, sizeof(magic), MSG_PEEK) : 0;
    if (peeked != 2 || uint8_t(magic[0]) != 0x53 || uint8_t(magic[1]) != 0x53) {
      closesocket(client);
      Sleep(500);
      continue;
    }

    if (gQuit) {
      closesocket(client);
      break;
    }
    spawnSessionWorker(client, "USB");
  }

  WSACleanup();
}

// ---------------- renderer ----------------
static const char* kHlsl = R"(
cbuffer CB : register(b0) { int rot; int3 pad; };
Texture2D ty : register(t0); Texture2D tuv : register(t1); SamplerState ss : register(s0);
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };
VO vs(uint id : SV_VertexID) { VO o; float2 t = float2((id << 1) & 2, id & 2); o.uv = t; o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }
float4 ps(VO i) : SV_Target {
  float2 u = i.uv; float2 s = u;
  if (rot == 1) s = float2(u.y, 1 - u.x); else if (rot == 2) s = 1 - u; else if (rot == 3) s = float2(1 - u.y, u.x);
  float y = ty.Sample(ss, s).r; float2 c = tuv.Sample(ss, s).rg;
  y = (y - 16.0 / 255.0) * (255.0 / 219.0); c = (c - 128.0 / 255.0) * (255.0 / 224.0);
  float3 rgb = float3(y + 1.5748 * c.y, y - 0.1873 * c.x - 0.4681 * c.y, y + 1.8556 * c.x);
  return float4(saturate(rgb), 1);
})";

struct Renderer {
  ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx; ComPtr<IDXGISwapChain1> sc; ComPtr<ID3D11RenderTargetView> rtv;
  ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11SamplerState> smp; ComPtr<ID3D11Buffer> cb;
  ComPtr<ID3D11Texture2D> ty, tuv; ComPtr<ID3D11ShaderResourceView> sy, suv;
  int tw = 0, th = 0, bw = 0, bh = 0; bool haveFrame = false;
  int mode = 0, userRot = 0; float zoom = 1.f;  // mode: 0 fit 1 stretch 2 crop 3 original

  bool init(HWND h) {
    UINT fl = 0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, fl, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) return false;
    ComPtr<IDXGIDevice> dd; dev.As(&dd); ComPtr<IDXGIAdapter> ad; dd->GetAdapter(&ad); ComPtr<IDXGIFactory2> fac; ad->GetParent(IID_PPV_ARGS(&fac));
    DXGI_SWAP_CHAIN_DESC1 d{}; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Scaling = DXGI_SCALING_NONE;
    RECT rc; GetClientRect(h, &rc); d.Width = std::max<LONG>(rc.right, 1); d.Height = std::max<LONG>(rc.bottom, 1);
    if (FAILED(fac->CreateSwapChainForHwnd(dev.Get(), h, &d, nullptr, nullptr, &sc))) return false;
    fac->MakeWindowAssociation(h, DXGI_MWA_NO_ALT_ENTER);
    ComPtr<ID3DBlob> vb, pb, err;
    if (FAILED(D3DCompile(kHlsl, strlen(kHlsl), nullptr, nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vb, &err))) return false;
    if (FAILED(D3DCompile(kHlsl, strlen(kHlsl), nullptr, nullptr, nullptr, "ps", "ps_5_0", 0, 0, &pb, &err))) return false;
    dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &vs);
    dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &ps);
    D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    dev->CreateSamplerState(&sd, &smp);
    D3D11_BUFFER_DESC bd{}; bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    dev->CreateBuffer(&bd, nullptr, &cb);
    return resize(d.Width, d.Height);
  }
  bool resize(int w, int h) {
    if (!sc || w <= 0 || h <= 0) return true;
    rtv.Reset(); ctx->OMSetRenderTargets(0, nullptr, nullptr);
    if (FAILED(sc->ResizeBuffers(0, UINT(w), UINT(h), DXGI_FORMAT_UNKNOWN, 0))) return false;
    ComPtr<ID3D11Texture2D> bb; sc->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (FAILED(dev->CreateRenderTargetView(bb.Get(), nullptr, &rtv))) return false;
    bw = w; bh = h; return true;
  }
  void upload(const Nv12& f) {
    if (f.w != tw || f.h != th) {
      D3D11_TEXTURE2D_DESC d{}; d.Width = UINT(f.w); d.Height = UINT(f.h); d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R8_UNORM;
      d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DYNAMIC; d.BindFlags = D3D11_BIND_SHADER_RESOURCE; d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      ty.Reset(); tuv.Reset(); sy.Reset(); suv.Reset();
      dev->CreateTexture2D(&d, nullptr, &ty);
      d.Width = UINT(f.w / 2); d.Height = UINT(f.h / 2); d.Format = DXGI_FORMAT_R8G8_UNORM;
      dev->CreateTexture2D(&d, nullptr, &tuv);
      dev->CreateShaderResourceView(ty.Get(), nullptr, &sy); dev->CreateShaderResourceView(tuv.Get(), nullptr, &suv);
      tw = f.w; th = f.h;
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(ctx->Map(ty.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { for (int y = 0; y < f.h; y++) memcpy((uint8_t*)m.pData + size_t(y) * m.RowPitch, &f.y[size_t(y) * f.w], f.w); ctx->Unmap(ty.Get(), 0); }
    if (SUCCEEDED(ctx->Map(tuv.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { for (int y = 0; y < f.h / 2; y++) memcpy((uint8_t*)m.pData + size_t(y) * m.RowPitch, &f.uv[size_t(y) * f.w], f.w); ctx->Unmap(tuv.Get(), 0); }
    haveFrame = true;
  }
  void draw() {
    if (!rtv) return;
    float clear[4] = {0.05f, 0.05f, 0.07f, 1};
    ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
    ctx->ClearRenderTargetView(rtv.Get(), clear);
    if (haveFrame) {
      int rot = (userRot + sStreamRot.load()) & 3;
      float iw = float((rot & 1) ? th : tw), ih = float((rot & 1) ? tw : th);
      float W = float(bw), H = float(bh), vw, vh;
      if (mode == 1) { vw = W; vh = H; }
      else { float s = mode == 0 ? std::min(W / iw, H / ih) : mode == 2 ? std::max(W / iw, H / ih) : 1.f; vw = iw * s; vh = ih * s; }
      vw *= zoom; vh *= zoom;
      D3D11_VIEWPORT vp{(W - vw) / 2, (H - vh) / 2, vw, vh, 0, 1};
      ctx->RSSetViewports(1, &vp);
      int cbd[4] = {rot, 0, 0, 0}; ctx->UpdateSubresource(cb.Get(), 0, nullptr, cbd, 0, 0);
      ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); ctx->IASetInputLayout(nullptr);
      ctx->VSSetShader(vs.Get(), nullptr, 0); ctx->PSSetShader(ps.Get(), nullptr, 0);
      ctx->PSSetConstantBuffers(0, 1, cb.GetAddressOf()); ctx->PSSetSamplers(0, 1, smp.GetAddressOf());
      ID3D11ShaderResourceView* v[2] = {sy.Get(), suv.Get()}; ctx->PSSetShaderResources(0, 2, v);
      ctx->Draw(3, 0);
    }
    sc->Present(0, 0);
  }
};

// ---------------- window ----------------
static Renderer gR; static bool gFull = false, gTop = false; static WINDOWPLACEMENT gPrev{sizeof(WINDOWPLACEMENT)};
static uint64_t gLastFrames = 0, gLastBytes = 0, gLastT = 0;

static void toggleFullscreen(HWND h);
static void renderNow();

enum : UINT {
  IDM_VIEW_SCALE = 41001,
  IDM_VIEW_ROTATE,
  IDM_VIEW_ZOOM_IN,
  IDM_VIEW_ZOOM_OUT,
  IDM_VIEW_RESET,
  IDM_VIEW_FULLSCREEN,
  IDM_VIEW_HIDE_CONTROLS,
  IDM_RECORD_TOGGLE,
  IDM_FPS_30,
  IDM_FPS_60,
  IDM_FPS_120,
  IDM_BITRATE_8,
  IDM_BITRATE_20,
  IDM_BITRATE_40,
  IDM_LATENCY_TOGGLE,
  IDM_CODEC_H264,
  IDM_CODEC_HEVC,
  IDM_RES_NATIVE,
  IDM_RES_1080,
  IDM_RES_1440,
  IDM_RES_2K,
  IDM_RES_4K,
  IDM_HELP_SHORTCUTS,
  IDM_HELP_OBS,
  IDM_AUDIO_MUTE,
  IDM_CONTROL_BLE_STATUS,
  IDM_CONTROL_BLE_TOGGLE,
  IDM_VCAM_TOGGLE
};

static HMENU gMainMenu = nullptr;
static bool gControlsVisible = true;

static HMENU buildMainMenu() {
  HMENU root = CreateMenu();
  HMENU view = CreatePopupMenu();
  AppendMenuW(view, MF_STRING, IDM_VIEW_SCALE, L"Scale mode (Fit / Stretch / Crop / Original)    M");
  AppendMenuW(view, MF_STRING, IDM_VIEW_ROTATE, L"Rotate 90 degrees    R");
  AppendMenuW(view, MF_STRING, IDM_VIEW_ZOOM_IN, L"Zoom in");
  AppendMenuW(view, MF_STRING, IDM_VIEW_ZOOM_OUT, L"Zoom out");
  AppendMenuW(view, MF_STRING, IDM_VIEW_RESET, L"Reset view    0");
  AppendMenuW(view, MF_STRING, IDM_VIEW_FULLSCREEN, L"Toggle fullscreen    F11");
  AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(view, MF_STRING, IDM_VIEW_HIDE_CONTROLS, L"Hide control bar    H");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)view, L"&View");

  HMENU recording = CreatePopupMenu();
  AppendMenuW(recording, MF_STRING, IDM_RECORD_TOGGLE, L"Start / Stop MP4 recording    F9");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)recording, L"&Recording");

  HMENU quality = CreatePopupMenu();
  AppendMenuW(quality, MF_STRING, IDM_FPS_30, L"Frame rate cap: 30 FPS");
  AppendMenuW(quality, MF_STRING, IDM_FPS_60, L"Frame rate cap: 60 FPS");
  AppendMenuW(quality, MF_STRING, IDM_FPS_120, L"Frame rate cap: 120 FPS (if phone supplies it)");
  AppendMenuW(quality, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(quality, MF_STRING, IDM_BITRATE_8, L"Bitrate: 8 Mbps");
  AppendMenuW(quality, MF_STRING, IDM_BITRATE_20, L"Bitrate: 20 Mbps");
  AppendMenuW(quality, MF_STRING, IDM_BITRATE_40, L"Bitrate: 40 Mbps");
  AppendMenuW(quality, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(quality, MF_STRING | MF_CHECKED, IDM_LATENCY_TOGGLE, L"Low-latency mode    L");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)quality, L"&Quality");

  HMENU resolution = CreatePopupMenu();
  AppendMenuW(resolution, MF_STRING, IDM_RES_NATIVE, L"Native source resolution");
  AppendMenuW(resolution, MF_STRING, IDM_RES_1080, L"Up to 1080p");
  AppendMenuW(resolution, MF_STRING, IDM_RES_1440, L"Up to 1440p");
  AppendMenuW(resolution, MF_STRING, IDM_RES_2K, L"Up to 2K (2048 x 1080)");
  AppendMenuW(resolution, MF_STRING, IDM_RES_4K, L"Up to 4K (3840 x 2160; source-limited)");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)resolution, L"&Resolution");

  HMENU codec = CreatePopupMenu();
  AppendMenuW(codec, MF_STRING, IDM_CODEC_H264, L"Prefer H.264");
  AppendMenuW(codec, MF_STRING, IDM_CODEC_HEVC, L"Prefer H.265 / HEVC");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)codec, L"&Codec");

  HMENU virtualCamera = CreatePopupMenu();
  AppendMenuW(virtualCamera, MF_STRING, IDM_VCAM_TOGGLE, L"Start / Stop Gem Mirroring Screen");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)virtualCamera, L"&Virtual Camera");

  HMENU audio = CreatePopupMenu();
  AppendMenuW(audio, MF_STRING, IDM_AUDIO_MUTE, L"Mute / Unmute phone app audio    A");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)audio, L"&Audio");

  HMENU help = CreatePopupMenu();
  AppendMenuW(help, MF_STRING, IDM_HELP_SHORTCUTS, L"Keyboard shortcuts");
  AppendMenuW(help, MF_STRING, IDM_CONTROL_BLE_STATUS, L"Check Bluetooth iPhone-control support");
  AppendMenuW(help, MF_STRING, IDM_CONTROL_BLE_TOGGLE, L"Start / Stop iPhone keyboard and mouse control");
  AppendMenuW(help, MF_STRING, IDM_HELP_OBS, L"Use mirrored screen in OBS / Zoom / Discord");
  AppendMenuW(root, MF_POPUP, (UINT_PTR)help, L"&Help");
  return root;
}

static void setControlsVisible(HWND h, bool visible) {
  gControlsVisible = visible;
  SetMenu(h, visible ? gMainMenu : nullptr);
  DrawMenuBar(h);
}

static void handleMenuCommand(HWND h, UINT command) {
  switch (command) {
    case IDM_VIEW_SCALE: gR.mode = (gR.mode + 1) & 3; break;
    case IDM_VIEW_ROTATE: gR.userRot = (gR.userRot + 1) & 3; break;
    case IDM_VIEW_ZOOM_IN: gR.zoom = std::clamp(gR.zoom * 1.1f, 0.2f, 8.f); break;
    case IDM_VIEW_ZOOM_OUT: gR.zoom = std::clamp(gR.zoom / 1.1f, 0.2f, 8.f); break;
    case IDM_VIEW_RESET: gR.zoom = 1.f; gR.userRot = 0; gR.mode = 0; break;
    case IDM_VIEW_FULLSCREEN: toggleFullscreen(h); break;
    case IDM_VIEW_HIDE_CONTROLS: setControlsVisible(h, false); break;
    case IDM_RECORD_TOGGLE: gRecord = !gRecord.load(); break;
    case IDM_FPS_30: gTargetFps = 30; setStatus("30 FPS cap selected; restart the iPhone broadcast to apply."); break;
    case IDM_FPS_60: gTargetFps = 60; setStatus("60 FPS cap selected; restart the iPhone broadcast to apply."); break;
    case IDM_FPS_120: gTargetFps = 120; setStatus("120 FPS requested; actual delivery depends on iOS capture. Restart the broadcast to apply."); break;
    case IDM_BITRATE_8: gTargetBitrateKbps = 8000; setStatus("8 Mbps selected; restart the iPhone broadcast to apply."); break;
    case IDM_BITRATE_20: gTargetBitrateKbps = 20000; setStatus("20 Mbps selected; restart the iPhone broadcast to apply."); break;
    case IDM_BITRATE_40: gTargetBitrateKbps = 40000; setStatus("40 Mbps selected; restart the iPhone broadcast to apply."); break;
    case IDM_LATENCY_TOGGLE:
      gLowLatency = !gLowLatency.load();
      gMaxQueueDepth = gLowLatency ? 3 : 8;
      CheckMenuItem(GetSubMenu(gMainMenu, 2), IDM_LATENCY_TOGGLE,
                    MF_BYCOMMAND | (gLowLatency ? MF_CHECKED : MF_UNCHECKED));
      setStatus(gLowLatency ? "Low-latency mode enabled (3-frame receiver queue)." : "Smoothness mode enabled (8-frame receiver queue).");
      break;
    case IDM_CODEC_H264: gPreferHevc = false; setStatus("H.264 preferred; restart the iPhone broadcast to apply."); break;
    case IDM_CODEC_HEVC: gPreferHevc = true; setStatus("HEVC preferred; H.264 fallback if unavailable. Restart the broadcast to apply."); break;
    case IDM_RES_NATIVE: gMaxWidth = 0; gMaxHeight = 0; setStatus("Native resolution selected. Restart the iPhone broadcast to apply."); break;
    case IDM_RES_1080: gMaxWidth = 1920; gMaxHeight = 1080; setStatus("Up to 1080p selected. Source aspect ratio is preserved. Restart to apply."); break;
    case IDM_RES_1440: gMaxWidth = 2560; gMaxHeight = 1440; setStatus("Up to 1440p selected. Source aspect ratio is preserved. Restart to apply."); break;
    case IDM_RES_2K: gMaxWidth = 2048; gMaxHeight = 1080; setStatus("Up to 2K selected. Smaller phone screens are not upscaled. Restart to apply."); break;
    case IDM_RES_4K: gMaxWidth = 3840; gMaxHeight = 2160; setStatus("Up to 4K selected; output will not exceed phone source resolution. Restart to apply."); break;
    case IDM_HELP_SHORTCUTS:
      MessageBoxW(h,
        L"M: cycle Fit / Stretch / Crop / Original\\n"
        L"R: rotate 90 degrees\\n"
        L"Mouse wheel: zoom\\n"
        L"0: reset view\\n"
        L"F11 or Enter: fullscreen\\n"
        L"Esc: leave fullscreen\\n"
        L"T: always on top\\n"
        L"F9: start / stop recording\\n"
        L"H: show / hide this control bar\\n"
        L"A: mute / unmute phone app audio\\n"
        L"L: toggle low-latency / smoothness queue mode\\n"
        L"Quality, resolution and codec choices apply to the next connection",
        L"Gem Mirroring controls", MB_OK | MB_ICONINFORMATION);
      break;
    case IDM_AUDIO_MUTE:
      gAudioMuted = !gAudioMuted.load();
      CheckMenuItem(GetSubMenu(gMainMenu, 3), IDM_AUDIO_MUTE, MF_BYCOMMAND | (gAudioMuted ? MF_CHECKED : MF_UNCHECKED));
      break;
    case IDM_VCAM_TOGGLE:
      if (gVirtualCamera) {
        stopVirtualCamera();
        setStatus("Gem Mirroring Screen virtual camera stopped.");
      } else {
        startVirtualCamera(h);
      }
      break;
    case IDM_CONTROL_BLE_TOGGLE: {
      if (gBluetoothHid.active()) {
        gBleInputMode = false;
        gBlePressedKeys.fill(false);
        gBleModifiers = 0;
        gBleMouseButtons = 0;
        gBluetoothHid.stop();
        setStatus("Bluetooth HID stopped. Screen mirroring remains active.");
        MessageBoxW(h, L"Bluetooth keyboard/mouse control has stopped. Screen mirroring is still available.",
                    L"Gem Mirroring", MB_OK | MB_ICONINFORMATION);
      } else {
        std::string error;
        if (!gBluetoothHid.start(error)) {
          MessageBoxA(h, error.c_str(), "Bluetooth HID could not start", MB_OK | MB_ICONWARNING);
        } else {
          gBleInputMode = true;
          gBleHasMousePosition = false;
          MessageBoxW(h,
            L"Bluetooth HID is now advertising. On the iPhone, open Settings → Bluetooth and pair with this Windows PC.\n\n"
            L"After pairing, click the ScreenShare receiver window. Its mouse and keyboard will be sent to the iPhone.\n"
            L"Press Escape in the receiver window to pause input, or use Help → Start / Stop iPhone keyboard and mouse control to stop the HID service.\n\n"
            L"iOS may require pointer/AssistiveTouch settings for mouse navigation. This feature uses standard Bluetooth keyboard/mouse input; it does not inject arbitrary touchscreen gestures.",
            L"Pair iPhone with Gem Mirroring", MB_OK | MB_ICONINFORMATION);
        }
      }
      break;
    }
    case IDM_CONTROL_BLE_STATUS: {
      const int support = gBlePeripheralSupported.load();
      const wchar_t* message = support > 0
        ? L"This PC's adapter supports BLE peripheral mode. The receiver includes an experimental HID-over-GATT keyboard/mouse service. Select Help → Start / Stop iPhone keyboard and mouse control, then pair this PC from iPhone Settings → Bluetooth. An actual iPhone test is still required."
        : support == 0
          ? L"This PC's default Bluetooth adapter does not report BLE peripheral-role support. DouWan's iPhone mouse/keyboard control requires Windows Bluetooth peripheral mode. A compatible BLE adapter may be needed."
          : L"Bluetooth capability detection is still running or could not query the adapter. Check that Bluetooth is enabled and Windows has a supported adapter.";
      MessageBoxW(h, message, L"Bluetooth iPhone control compatibility", MB_OK | MB_ICONINFORMATION);
      break;
    }
    case IDM_HELP_OBS:
      MessageBoxW(h,
        L"Use the mirrored PHONE SCREEN as a virtual camera through OBS (this is not phone-camera capture):\\n\\n"
        L"1. Open OBS Studio.\\n"
        L"2. Add a Window Capture source and select the ScreenShare receiver window.\\n"
        L"3. Fit the source to the OBS canvas.\\n"
        L"4. Click Start Virtual Camera in OBS.\\n"
        L"5. In Zoom / Discord / another app, select OBS Virtual Camera.\\n\\n"
        L"OBS must remain open. This workaround uses OBS's virtual camera driver; Gem Mirroring does not yet install its own Windows virtual-camera driver.",
        L"Mirrored screen to OBS Virtual Camera", MB_OK | MB_ICONINFORMATION);
      break;
  }
  renderNow();
}

static void toggleFullscreen(HWND h) {
  if (!gFull) {
    GetWindowPlacement(h, &gPrev); MONITORINFO mi{sizeof mi}; GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowLong(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
    gFull = true;
  } else {
    SetWindowLong(h, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE); SetWindowPlacement(h, &gPrev);
    SetWindowPos(h, gTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
    gFull = false;
  }
}

static void renderNow() {
  Nv12 f; bool have = false;
  { std::lock_guard<std::mutex> g(gFm); if (gHavePending) { std::swap(f, gPending); gHavePending = false; have = true; } }
  if (have) gR.upload(f);
  gR.draw();
}

static void updateTitle(HWND h) {
  uint64_t t = nowNs(), fr = sFrames.load(), by = sBytes.load();
  double dt = double(t - gLastT) / 1e9; if (dt <= 0) return;
  double fps = double(fr - gLastFrames) / dt, mbps = double(by - gLastBytes) * 8 / dt / 1e6;
  gLastFrames = fr; gLastBytes = by; gLastT = t;
  char b[512];
  if (sConnected) {
    uint64_t dc = sDecodeCount.load(); double dms = dc ? double(sDecodeNsSum.load()) / double(dc) / 1e6 : 0;
    double ow = sOneWayMs.load();
    snprintf(b, sizeof b, "ScreenShare | %dx%d %s %s | %.1f fps | %.1f Mbps | cap %u FPS / %u Mbps | %s | decode %.1f ms | net~%s ms | dropped %llu%s | audio %s",
             sW.load(), sH.load(), sCodec.load() == 1 ? "H.264" : "HEVC", sHw ? "HW(D3D11VA)" : "SW", fps, mbps,
             unsigned(gTargetFps.load()), unsigned(gTargetBitrateKbps.load() / 1000), gLowLatency ? "LOW-LATENCY" : "SMOOTH",
             dms, ow >= 0 ? std::to_string(ow).substr(0, 5).c_str() : "?", (unsigned long long)sDropped.load(),
             gRecord ? " | REC" : "", gAudioConfigured ? (gAudioMuted ? "MUTED" : "ON") : "OFF");
  } else { std::lock_guard<std::mutex> g(gStatusM); snprintf(b, sizeof b, "ScreenShare | %s", gStatus.c_str()); }
  SetWindowTextA(h, b);
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (gBleInputMode.load()) {
    switch (m) {
      case WM_KEYDOWN:
      case WM_SYSKEYDOWN:
        if (w == VK_ESCAPE) {
          gBleInputMode = false;
          gBlePressedKeys.fill(false);
          gBleModifiers = 0;
          gBluetoothHid.sendKeyboard({});
          setStatus("iPhone keyboard/mouse input paused. Mirroring continues.");
          return 0;
        }
        sendBleKeyboardKey(w, l, true);
        return 0;
      case WM_KEYUP:
      case WM_SYSKEYUP:
        sendBleKeyboardKey(w, l, false);
        return 0;
      case WM_MOUSEMOVE: {
        POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (gBleHasMousePosition) {
          sendBleMouseReport(point.x - gBleLastMouse.x, point.y - gBleLastMouse.y, 0);
        }
        gBleLastMouse = point;
        gBleHasMousePosition = true;
        return 0;
      }
      case WM_LBUTTONDOWN: gBleMouseButtons |= 0x01; SetCapture(h); sendBleMouseReport(0, 0, 0); return 0;
      case WM_LBUTTONUP: gBleMouseButtons &= uint8_t(~0x01); sendBleMouseReport(0, 0, 0); if (GetCapture() == h) ReleaseCapture(); return 0;
      case WM_RBUTTONDOWN: gBleMouseButtons |= 0x02; SetCapture(h); sendBleMouseReport(0, 0, 0); return 0;
      case WM_RBUTTONUP: gBleMouseButtons &= uint8_t(~0x02); sendBleMouseReport(0, 0, 0); if (GetCapture() == h) ReleaseCapture(); return 0;
      case WM_MBUTTONDOWN: gBleMouseButtons |= 0x04; SetCapture(h); sendBleMouseReport(0, 0, 0); return 0;
      case WM_MBUTTONUP: gBleMouseButtons &= uint8_t(~0x04); sendBleMouseReport(0, 0, 0); if (GetCapture() == h) ReleaseCapture(); return 0;
      case WM_MOUSEWHEEL: sendBleMouseReport(0, 0, GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA); return 0;
    }
  }
  switch (m) {
    case WM_SIZE: if (w != SIZE_MINIMIZED) { gR.resize(LOWORD(l), HIWORD(l)); renderNow(); } return 0;
    case WM_APP: case WM_PAINT: { renderNow(); ValidateRect(h, nullptr); return 0; }
    case WM_TIMER: updateTitle(h); return 0;
    case WM_COMMAND: handleMenuCommand(h, LOWORD(w)); return 0;
    case WM_MOUSEWHEEL: { short d = GET_WHEEL_DELTA_WPARAM(w); gR.zoom = std::clamp(gR.zoom * (d > 0 ? 1.1f : 1 / 1.1f), 0.2f, 8.f); renderNow(); return 0; }
    case WM_KEYDOWN:
      if (w == VK_F11 || w == VK_RETURN) toggleFullscreen(h);
      else if (w == VK_ESCAPE && gFull) toggleFullscreen(h);
      else if (w == 'M') gR.mode = (gR.mode + 1) & 3;
      else if (w == 'R') gR.userRot = (gR.userRot + 1) & 3;
      else if (w == '0') { gR.zoom = 1; gR.userRot = 0; gR.mode = 0; }
      else if (w == 'T') { gTop = !gTop; SetWindowPos(h, gTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); }
      else if (w == 'H') setControlsVisible(h, !gControlsVisible);
      else if (w == 'A') gAudioMuted = !gAudioMuted.load();
      else if (w == 'L') { gLowLatency = !gLowLatency.load(); gMaxQueueDepth = gLowLatency ? 3 : 8; }
      else if (w == VK_F9) gRecord = !gRecord.load();
      renderNow(); return 0;
    case WM_DESTROY: gQuit = true; PostQuitMessage(0); return 0;
  }
  return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE, LPSTR commandLine, int) {
  SOCKET inheritedSocket = INVALID_SOCKET;
  std::string inheritedTransport;
  const bool workerMode = isSessionWorker(commandLine);
  gIsSessionWorker = workerMode;
  if (workerMode && !readWorkerSocket(commandLine, inheritedSocket, inheritedTransport)) {
    MessageBoxA(nullptr, "Could not receive the phone network session.", "ScreenShare", MB_ICONERROR);
    return 2;
  }

  WNDCLASSA wc{}; wc.lpfnWndProc = wndProc; wc.hInstance = hi; wc.lpszClassName = "SSRecv"; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  RegisterClassA(&wc);
  gMainMenu = buildMainMenu();
  gWnd = CreateWindowA("SSRecv", workerMode ? "ScreenShare | Phone session" : "ScreenShare | Device hub", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 1000, 700, nullptr, nullptr, hi, nullptr);
  if (gWnd) setControlsVisible(gWnd, true);
  if (!gR.init(gWnd)) { MessageBoxA(nullptr, "Direct3D 11 initialisation failed.", "ScreenShare", MB_ICONERROR); return 1; }
  SetTimer(gWnd, 1, 500, nullptr);
  gLastT = nowNs();
  MSG msg;
  if (workerMode) {
    std::thread at(audioThread), dt(decoderThread);
    std::thread session([inheritedSocket, inheritedTransport]() {
      handleConnection(inheritedSocket, inheritedTransport.c_str());
      setStatus("Phone disconnected. Returning the session slot to the hub.");
      // Release the child process when its stream ends. The hub can then accept
      // a reconnect without keeping stale windows counted against the two-device cap.
      PostMessage(gWnd, WM_CLOSE, 0, 0);
    });
    while (GetMessage(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessage(&msg); }
    gQuit = true; gQcv.notify_all();
    session.join(); at.join(); dt.join();
    WSACleanup();
  } else {
    std::thread bt(bluetoothCapabilityThread), nt(netThread), ut(usbThread);
    while (GetMessage(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessage(&msg); }
    gQuit = true; gQcv.notify_all();
    nt.join(); ut.join(); bt.join();
    if (gIproxyProcess) {
      TerminateProcess(gIproxyProcess, 0);
      CloseHandle(gIproxyProcess);
      gIproxyProcess = nullptr;
    }
  }
  return 0;
}
