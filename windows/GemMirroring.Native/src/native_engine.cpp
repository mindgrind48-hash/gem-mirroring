#include "mcst_packet.hpp"
#include "native_engine.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if GEMM_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_d3d11va.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}
#endif

using Microsoft::WRL::ComPtr;

namespace {

constexpr const char* kHlslShader = R"(
cbuffer TransformCB : register(b0) {
    int m00;
    int m01;
    int m10;
    int m11;
    float4 bgColor;
};

Texture2D<float> texY  : register(t0);
Texture2D<float2> texUV : register(t1);
SamplerState sampLinear : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut vs_main(uint id : SV_VertexID) {
    VSOut o;
    float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t;
    o.pos = float4(t * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float4 ps_main(VSOut input) : SV_Target {
    float2 duv = input.uv - float2(0.5, 0.5);
    float2 suv = float2(0.5, 0.5) + float2(
        m00 * duv.x + m01 * duv.y,
        m10 * duv.x + m11 * duv.y
    );

    float y = texY.Sample(sampLinear, suv);
    float2 uv = texUV.Sample(sampLinear, suv);

    // BT.709 limited-range NV12 -> RGB
    y = (y - 16.0 / 255.0) * (255.0 / 219.0);
    float cb = (uv.x - 128.0 / 255.0) * (255.0 / 224.0);
    float cr = (uv.y - 128.0 / 255.0) * (255.0 / 224.0);

    float r = y + 1.5748 * cr;
    float g = y - 0.1873 * cb - 0.4681 * cr;
    float b = y + 1.8556 * cb;
    return float4(saturate(float3(r, g, b)), 1.0);
}
)";

struct alignas(16) TransformCB {
    int32_t m00 = 1;
    int32_t m01 = 0;
    int32_t m10 = 0;
    int32_t m11 = 1;
    float bgColor[4] = {0.04f, 0.04f, 0.06f, 1.0f};
};

struct SwapChainTarget {
    HWND hwnd = nullptr;
    int32_t width = 0;
    int32_t height = 0;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID3D11RenderTargetView> rtv;
};

#if GEMM_HAS_FFMPEG
struct Mp4Recorder {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* videoCtx = nullptr;
    AVCodecContext* audioCtx = nullptr;
    AVStream* videoStream = nullptr;
    AVStream* audioStream = nullptr;
    SwsContext* sws = nullptr;
    SwrContext* swr = nullptr;
    AVFrame* videoFrame = nullptr;
    AVFrame* audioFrame = nullptr;
    AVPacket* pkt = nullptr;
    int32_t width = 0;
    int32_t height = 0;
    int32_t fps = 60;
    int64_t nextVideoPts = 0;
    int64_t nextAudioPts = 0;
    std::vector<uint8_t> audioFifo;
    int32_t inAudioRate = 48000;
    int32_t inAudioChannels = 2;
    bool active = false;

    static std::string utf8FromWide(const wchar_t* wide) {
        if (!wide) return {};
        int len = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
        if (len <= 1) return {};
        std::string out(static_cast<size_t>(len - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), len, nullptr, nullptr);
        return out;
    }

    bool start(const wchar_t* path, int32_t w, int32_t h, int32_t targetFps, int32_t aRate, int32_t aChannels) {
        stop();
        width = std::max<int32_t>(2, w & ~1);
        height = std::max<int32_t>(2, h & ~1);
        fps = std::clamp<int32_t>(targetFps, 15, 120);
        inAudioRate = aRate > 0 ? aRate : 48000;
        inAudioChannels = (aChannels == 1 || aChannels == 2) ? aChannels : 2;

        std::string utf8Path = utf8FromWide(path);
        if (utf8Path.empty()) return false;

        if (avformat_alloc_output_context2(&fmt, nullptr, "mp4", utf8Path.c_str()) < 0 || !fmt) {
            stop();
            return false;
        }

        const AVCodec* vcodec = avcodec_find_encoder_by_name("h264_nvenc");
        if (!vcodec) vcodec = avcodec_find_encoder_by_name("h264_mf");
        if (!vcodec) vcodec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
        if (!vcodec) {
            stop();
            return false;
        }

        videoStream = avformat_new_stream(fmt, nullptr);
        videoCtx = avcodec_alloc_context3(vcodec);
        if (!videoStream || !videoCtx) {
            stop();
            return false;
        }

        videoCtx->width = width;
        videoCtx->height = height;
        videoCtx->time_base = AVRational{1, fps};
        videoCtx->framerate = AVRational{fps, 1};
        videoCtx->gop_size = fps * 2;
        videoCtx->max_b_frames = 0;
        videoCtx->bit_rate = 16000000;
        videoCtx->pix_fmt = (std::strcmp(vcodec->name, "h264_nvenc") == 0 || std::strcmp(vcodec->name, "h264_mf") == 0)
            ? AV_PIX_FMT_NV12
            : AV_PIX_FMT_YUV420P;

        if (std::strcmp(vcodec->name, "h264_nvenc") == 0) {
            av_opt_set(videoCtx->priv_data, "preset", "p4", 0);
            av_opt_set(videoCtx->priv_data, "tune", "ll", 0);
        }
        if (fmt->oformat->flags & AVFMT_GLOBALHEADER) {
            videoCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }

        if (avcodec_open2(videoCtx, vcodec, nullptr) < 0) {
            stop();
            return false;
        }
        if (avcodec_parameters_from_context(videoStream->codecpar, videoCtx) < 0) {
            stop();
            return false;
        }
        videoStream->time_base = videoCtx->time_base;

        // Optional AAC audio track
        const AVCodec* acodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (acodec) {
            audioStream = avformat_new_stream(fmt, nullptr);
            audioCtx = avcodec_alloc_context3(acodec);
            if (audioStream && audioCtx) {
                av_channel_layout_default(&audioCtx->ch_layout, 2);
                audioCtx->sample_rate = 48000;
                audioCtx->bit_rate = 192000;
                audioCtx->sample_fmt = AV_SAMPLE_FMT_FLTP;
                audioCtx->time_base = AVRational{1, 48000};
                if (fmt->oformat->flags & AVFMT_GLOBALHEADER) {
                    audioCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                }
                if (avcodec_open2(audioCtx, acodec, nullptr) >= 0 &&
                    avcodec_parameters_from_context(audioStream->codecpar, audioCtx) >= 0) {
                    audioStream->time_base = audioCtx->time_base;
                    AVChannelLayout inLayout{};
                    av_channel_layout_default(&inLayout, inAudioChannels);
                    swr_alloc_set_opts2(&swr, &audioCtx->ch_layout, audioCtx->sample_fmt, audioCtx->sample_rate,
                                        &inLayout, AV_SAMPLE_FMT_S16, inAudioRate, 0, nullptr);
                    av_channel_layout_uninit(&inLayout);
                    if (swr && swr_init(swr) >= 0) {
                        audioFrame = av_frame_alloc();
                        audioFrame->format = audioCtx->sample_fmt;
                        audioFrame->ch_layout = audioCtx->ch_layout;
                        audioFrame->sample_rate = audioCtx->sample_rate;
                        audioFrame->nb_samples = audioCtx->frame_size > 0 ? audioCtx->frame_size : 1024;
                        av_frame_get_buffer(audioFrame, 0);
                    }
                }
            }
        }

        if (!(fmt->oformat->flags & AVFMT_NOFILE)) {
            if (avio_open(&fmt->pb, utf8Path.c_str(), AVIO_FLAG_WRITE) < 0) {
                stop();
                return false;
            }
        }

        if (avformat_write_header(fmt, nullptr) < 0) {
            stop();
            return false;
        }

        videoFrame = av_frame_alloc();
        videoFrame->format = videoCtx->pix_fmt;
        videoFrame->width = width;
        videoFrame->height = height;
        if (av_frame_get_buffer(videoFrame, 32) < 0) {
            stop();
            return false;
        }

        pkt = av_packet_alloc();
        nextVideoPts = 0;
        nextAudioPts = 0;
        active = true;
        return true;
    }

    void pushBgraFrame(const uint8_t* bgra, int32_t srcW, int32_t srcH, int32_t srcStride) {
        if (!active || !bgra || srcW <= 0 || srcH <= 0) return;
        sws = sws_getCachedContext(sws, srcW, srcH, AV_PIX_FMT_BGRA,
                                   width, height, videoCtx->pix_fmt,
                                   SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) return;

        av_frame_make_writable(videoFrame);
        const uint8_t* srcSlice[4] = {bgra, nullptr, nullptr, nullptr};
        int srcStrides[4] = {srcStride, 0, 0, 0};
        sws_scale(sws, srcSlice, srcStrides, 0, srcH, videoFrame->data, videoFrame->linesize);

        videoFrame->pts = nextVideoPts++;
        if (avcodec_send_frame(videoCtx, videoFrame) >= 0) {
            drainPackets(videoCtx, videoStream);
        }
    }

    void pushAudioS16Le(const uint8_t* pcm, int32_t byteLen) {
        if (!active || !audioCtx || !swr || !audioFrame || !pcm || byteLen <= 0) return;
        audioFifo.insert(audioFifo.end(), pcm, pcm + byteLen);

        const int frameBytesIn = audioFrame->nb_samples * inAudioChannels * 2;
        while (static_cast<int>(audioFifo.size()) >= frameBytesIn) {
            av_frame_make_writable(audioFrame);
            const uint8_t* inPlanes[1] = {audioFifo.data()};
            int converted = swr_convert(swr, audioFrame->data, audioFrame->nb_samples,
                                        inPlanes, audioFrame->nb_samples);
            audioFifo.erase(audioFifo.begin(), audioFifo.begin() + frameBytesIn);
            if (converted > 0) {
                audioFrame->nb_samples = converted;
                audioFrame->pts = nextAudioPts;
                nextAudioPts += converted;
                if (avcodec_send_frame(audioCtx, audioFrame) >= 0) {
                    drainPackets(audioCtx, audioStream);
                }
            }
        }
    }

    void drainPackets(AVCodecContext* ctx, AVStream* stream) {
        while (avcodec_receive_packet(ctx, pkt) == 0) {
            av_packet_rescale_ts(pkt, ctx->time_base, stream->time_base);
            pkt->stream_index = stream->index;
            av_interleaved_write_frame(fmt, pkt);
            av_packet_unref(pkt);
        }
    }

    void stop() {
        if (active && fmt) {
            if (videoCtx) {
                avcodec_send_frame(videoCtx, nullptr);
                drainPackets(videoCtx, videoStream);
            }
            if (audioCtx && audioStream) {
                avcodec_send_frame(audioCtx, nullptr);
                drainPackets(audioCtx, audioStream);
            }
            av_write_trailer(fmt);
        }
        active = false;
        audioFifo.clear();
        if (pkt) av_packet_free(&pkt);
        if (videoFrame) av_frame_free(&videoFrame);
        if (audioFrame) av_frame_free(&audioFrame);
        if (sws) { sws_freeContext(sws); sws = nullptr; }
        if (swr) { swr_free(&swr); }
        if (videoCtx) avcodec_free_context(&videoCtx);
        if (audioCtx) avcodec_free_context(&audioCtx);
        if (fmt) {
            if (!(fmt->oformat->flags & AVFMT_NOFILE) && fmt->pb) {
                avio_closep(&fmt->pb);
            }
            avformat_free_context(fmt);
            fmt = nullptr;
        }
        videoStream = nullptr;
        audioStream = nullptr;
    }

    ~Mp4Recorder() { stop(); }
};
#endif

struct GemSession {
    std::mutex mutex;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIFactory2> dxgiFactory;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> constantBuffer;

    ComPtr<ID3D11Texture2D> gpuNv12Texture;
    ComPtr<ID3D11ShaderResourceView> srvY;
    ComPtr<ID3D11ShaderResourceView> srvUV;
    int32_t texW = 0;
    int32_t texH = 0;
    bool hasFrame = false;

    // Offscreen BGRA render target + staging texture for on-demand VirtualCam / MJPEG / Screenshot / Recorder
    ComPtr<ID3D11Texture2D> offscreenRt;
    ComPtr<ID3D11RenderTargetView> offscreenRtv;
    ComPtr<ID3D11Texture2D> offscreenStaging;
    int32_t offW = 0;
    int32_t offH = 0;

    std::array<SwapChainTarget, 2> targets{};
    TransformCB transform{};
    int32_t orientedW = 0;
    int32_t orientedH = 0;
    int32_t scaleMode = 0;
    float zoom = 1.0f;

#if GEMM_HAS_FFMPEG
    AVBufferRef* hwDeviceCtx = nullptr;
    AVCodecContext* codecCtx = nullptr;
    AVFrame* decodedFrame = nullptr;
    AVPacket* packet = nullptr;
    SwsContext* swsToNv12 = nullptr;
    int32_t activeCodec = 0; // 1=H264, 2=HEVC
    bool hwActive = false;
    int32_t decodeErrors = 0;
    std::vector<uint8_t> cpuNv12Buffer;
    Mp4Recorder recorder;
#endif

    bool initD3D11() {
        if (device) return true;

#if GEMM_HAS_FFMPEG
        // Create FFmpeg D3D11VA hardware device first so decoder & renderer share the same ID3D11Device (zero CPU copy!).
        if (av_hwdevice_ctx_create(&hwDeviceCtx, AV_HWDEVICE_TYPE_D3D11VA, nullptr, nullptr, 0) == 0 && hwDeviceCtx) {
            auto* hwCtx = reinterpret_cast<AVHWDeviceContext*>(hwDeviceCtx->data);
            auto* d3dCtx = reinterpret_cast<AVD3D11VADeviceContext*>(hwCtx->hwctx);
            if (d3dCtx && d3dCtx->device && d3dCtx->device_context) {
                device = d3dCtx->device;
                context = d3dCtx->device_context;
            }
        }
#endif
        if (!device) {
            UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
            HRESULT hr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context);
            if (FAILED(hr)) return false;
        }

        ComPtr<ID3D10Multithread> multithread;
        if (SUCCEEDED(device.As(&multithread))) {
            multithread->SetMultithreadProtected(TRUE);
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(device.As(&dxgiDevice)) ||
            FAILED(dxgiDevice->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) {
            return false;
        }

        ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
        if (FAILED(D3DCompile(kHlslShader, std::strlen(kHlslShader), nullptr, nullptr, nullptr, "vs_main", "vs_5_0", 0, 0, &vsBlob, &errBlob))) {
            return false;
        }
        if (FAILED(D3DCompile(kHlslShader, std::strlen(kHlslShader), nullptr, nullptr, nullptr, "ps_main", "ps_5_0", 0, 0, &psBlob, &errBlob))) {
            return false;
        }
        if (FAILED(device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs)) ||
            FAILED(device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps))) {
            return false;
        }

        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        if (FAILED(device->CreateSamplerState(&sampDesc, &sampler))) {
            return false;
        }

        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(TransformCB);
        cbDesc.Usage = D3D11_USAGE_DEFAULT;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(device->CreateBuffer(&cbDesc, nullptr, &constantBuffer));
    }

    bool ensureNv12Texture(int32_t w, int32_t h) {
        if (w <= 0 || h <= 0) return false;
        if (gpuNv12Texture && texW == w && texH == h) return true;

        srvY.Reset();
        srvUV.Reset();
        gpuNv12Texture.Reset();

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(w);
        desc.Height = static_cast<UINT>(h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_NV12;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(device->CreateTexture2D(&desc, nullptr, &gpuNv12Texture))) {
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC yDesc{};
        yDesc.Format = DXGI_FORMAT_R8_UNORM;
        yDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        yDesc.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateShaderResourceView(gpuNv12Texture.Get(), &yDesc, &srvY))) {
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC uvDesc{};
        uvDesc.Format = DXGI_FORMAT_R8G8_UNORM;
        uvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        uvDesc.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateShaderResourceView(gpuNv12Texture.Get(), &uvDesc, &srvUV))) {
            return false;
        }

        texW = w;
        texH = h;
        return true;
    }

    bool ensureOffscreenTargets(int32_t w, int32_t h) {
        if (w <= 0 || h <= 0) return false;
        if (offscreenRt && offW == w && offH == h) return true;

        offscreenRtv.Reset();
        offscreenRt.Reset();
        offscreenStaging.Reset();

        D3D11_TEXTURE2D_DESC rtDesc{};
        rtDesc.Width = static_cast<UINT>(w);
        rtDesc.Height = static_cast<UINT>(h);
        rtDesc.MipLevels = 1;
        rtDesc.ArraySize = 1;
        rtDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        rtDesc.SampleDesc.Count = 1;
        rtDesc.Usage = D3D11_USAGE_DEFAULT;
        rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

        if (FAILED(device->CreateTexture2D(&rtDesc, nullptr, &offscreenRt)) ||
            FAILED(device->CreateRenderTargetView(offscreenRt.Get(), nullptr, &offscreenRtv))) {
            return false;
        }

        D3D11_TEXTURE2D_DESC stDesc = rtDesc;
        stDesc.Usage = D3D11_USAGE_STAGING;
        stDesc.BindFlags = 0;
        stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device->CreateTexture2D(&stDesc, nullptr, &offscreenStaging))) {
            return false;
        }

        offW = w;
        offH = h;
        return true;
    }

    void renderToTarget(ID3D11RenderTargetView* rtv, int32_t targetW, int32_t targetH, bool applyViewportLayout) {
        if (!rtv || targetW <= 0 || targetH <= 0) return;
        context->OMSetRenderTargets(1, &rtv, nullptr);
        context->ClearRenderTargetView(rtv, transform.bgColor);

        if (!hasFrame || !srvY || !srvUV) return;

        float vw = static_cast<float>(targetW);
        float vh = static_cast<float>(targetH);
        if (applyViewportLayout) {
            float iw = static_cast<float>(orientedW > 0 ? orientedW : texW);
            float ih = static_cast<float>(orientedH > 0 ? orientedH : texH);
            if (scaleMode == 2) {
                vw = static_cast<float>(targetW);
                vh = static_cast<float>(targetH);
            } else {
                float s = (scaleMode == 0)
                    ? std::min(static_cast<float>(targetW) / iw, static_cast<float>(targetH) / ih)
                    : (scaleMode == 1)
                        ? std::max(static_cast<float>(targetW) / iw, static_cast<float>(targetH) / ih)
                        : 1.0f;
                vw = iw * s;
                vh = ih * s;
            }
            float z = std::clamp(zoom, 0.1f, 8.0f);
            vw *= z;
            vh *= z;
        }

        D3D11_VIEWPORT vp{
            (static_cast<float>(targetW) - vw) * 0.5f,
            (static_cast<float>(targetH) - vh) * 0.5f,
            vw, vh, 0.0f, 1.0f
        };
        context->RSSetViewports(1, &vp);
        context->UpdateSubresource(constantBuffer.Get(), 0, nullptr, &transform, 0, 0);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->IASetInputLayout(nullptr);
        context->VSSetShader(vs.Get(), nullptr, 0);
        context->PSSetShader(ps.Get(), nullptr, 0);
        context->PSSetConstantBuffers(0, 1, constantBuffer.GetAddressOf());
        context->PSSetSamplers(0, 1, sampler.GetAddressOf());
        ID3D11ShaderResourceView* srvs[2] = {srvY.Get(), srvUV.Get()};
        context->PSSetShaderResources(0, 2, srvs);
        context->Draw(3, 0);
    }

    void presentAllTargets() {
        for (auto& t : targets) {
            if (t.swapChain && t.rtv) {
                renderToTarget(t.rtv.Get(), t.width, t.height, true);
                t.swapChain->Present(0, 0);
            }
        }
    }

#if GEMM_HAS_FFMPEG
    static enum AVPixelFormat selectHwFormat(AVCodecContext*, const enum AVPixelFormat* pixFmts) {
        for (; *pixFmts != AV_PIX_FMT_NONE; ++pixFmts) {
            if (*pixFmts == AV_PIX_FMT_D3D11) return *pixFmts;
        }
        return AV_PIX_FMT_NONE;
    }

    void closeDecoder() {
        if (codecCtx) avcodec_free_context(&codecCtx);
        if (decodedFrame) av_frame_free(&decodedFrame);
        if (packet) av_packet_free(&packet);
        if (swsToNv12) { sws_freeContext(swsToNv12); swsToNv12 = nullptr; }
        activeCodec = 0;
        hwActive = false;
    }

    bool openDecoder(int32_t codec, bool tryHw) {
        closeDecoder();
        const AVCodec* dec = avcodec_find_decoder(codec == 2 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
        if (!dec) return false;

        codecCtx = avcodec_alloc_context3(dec);
        if (!codecCtx) return false;
        codecCtx->flags |= AV_CODEC_FLAG_LOW_DELAY;
        codecCtx->flags2 |= AV_CODEC_FLAG2_FAST;

        if (tryHw && hwDeviceCtx) {
            codecCtx->hw_device_ctx = av_buffer_ref(hwDeviceCtx);
            codecCtx->get_format = selectHwFormat;
            codecCtx->thread_count = 1;
            hwActive = true;
        } else {
            codecCtx->thread_count = 2;
            codecCtx->thread_type = FF_THREAD_SLICE;
            hwActive = false;
        }

        if (avcodec_open2(codecCtx, dec, nullptr) < 0) {
            if (tryHw) return openDecoder(codec, false);
            closeDecoder();
            return false;
        }

        decodedFrame = av_frame_alloc();
        packet = av_packet_alloc();
        activeCodec = codec;
        decodeErrors = 0;
        return decodedFrame && packet;
    }
#endif

    ~GemSession() {
#if GEMM_HAS_FFMPEG
        recorder.stop();
        closeDecoder();
        if (hwDeviceCtx) av_buffer_unref(&hwDeviceCtx);
#endif
    }
};

} // namespace

GEMM_API uint32_t gemm_native_protocol_version() noexcept {
    return static_cast<uint32_t>(mcst::kProtocolVersion);
}

GEMM_API uint32_t gemm_native_header_byte_size() noexcept {
    return static_cast<uint32_t>(mcst::kHeaderByteSize);
}

GEMM_API int32_t gemm_native_has_ffmpeg() noexcept {
    return GEMM_HAS_FFMPEG;
}

GEMM_API void* gemm_session_create() noexcept {
    auto* session = new (std::nothrow) GemSession();
    if (!session) return nullptr;
    if (!session->initD3D11()) {
        delete session;
        return nullptr;
    }
    return session;
}

GEMM_API void gemm_session_destroy(void* sessionPtr) noexcept {
    delete static_cast<GemSession*>(sessionPtr);
}

GEMM_API int32_t gemm_session_attach_hwnd(void* sessionPtr, void* hwndPtr, int32_t slot, int32_t width, int32_t height) noexcept {
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session || !hwndPtr || slot < 0 || slot > 1) return 0;

    std::lock_guard<std::mutex> lock(session->mutex);
    auto& target = session->targets[static_cast<size_t>(slot)];
    target.rtv.Reset();
    target.swapChain.Reset();
    target.hwnd = static_cast<HWND>(hwndPtr);
    target.width = std::max<int32_t>(1, width);
    target.height = std::max<int32_t>(1, height);

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = static_cast<UINT>(target.width);
    scDesc.Height = static_cast<UINT>(target.height);
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.Scaling = DXGI_SCALING_NONE;

    if (FAILED(session->dxgiFactory->CreateSwapChainForHwnd(
            session->device.Get(), target.hwnd, &scDesc, nullptr, nullptr, &target.swapChain))) {
        return 0;
    }
    session->dxgiFactory->MakeWindowAssociation(target.hwnd, DXGI_MWA_NO_ALT_ENTER);

    ComPtr<ID3D11Texture2D> backBuffer;
    if (FAILED(target.swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) ||
        FAILED(session->device->CreateRenderTargetView(backBuffer.Get(), nullptr, &target.rtv))) {
        target.swapChain.Reset();
        return 0;
    }
    session->presentAllTargets();
    return 1;
}

GEMM_API void gemm_session_resize_hwnd(void* sessionPtr, int32_t slot, int32_t width, int32_t height) noexcept {
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session || slot < 0 || slot > 1 || width <= 0 || height <= 0) return;

    std::lock_guard<std::mutex> lock(session->mutex);
    auto& target = session->targets[static_cast<size_t>(slot)];
    if (!target.swapChain) return;

    target.rtv.Reset();
    session->context->OMSetRenderTargets(0, nullptr, nullptr);
    if (SUCCEEDED(target.swapChain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0))) {
        ComPtr<ID3D11Texture2D> bb;
        if (SUCCEEDED(target.swapChain->GetBuffer(0, IID_PPV_ARGS(&bb))) &&
            SUCCEEDED(session->device->CreateRenderTargetView(bb.Get(), nullptr, &target.rtv))) {
            target.width = width;
            target.height = height;
            session->presentAllTargets();
        }
    }
}

GEMM_API void gemm_session_detach_hwnd(void* sessionPtr, int32_t slot) noexcept {
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session || slot < 0 || slot > 1) return;

    std::lock_guard<std::mutex> lock(session->mutex);
    auto& target = session->targets[static_cast<size_t>(slot)];
    target.rtv.Reset();
    target.swapChain.Reset();
    target.hwnd = nullptr;
}

GEMM_API void gemm_session_set_transform(
    void* sessionPtr,
    int32_t m00, int32_t m01, int32_t m10, int32_t m11,
    int32_t oriented_w, int32_t oriented_h,
    int32_t scale_mode, float zoom, uint32_t bg_rgba) noexcept {
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session) return;

    std::lock_guard<std::mutex> lock(session->mutex);
    session->transform.m00 = m00;
    session->transform.m01 = m01;
    session->transform.m10 = m10;
    session->transform.m11 = m11;
    session->transform.bgColor[0] = ((bg_rgba >> 24) & 0xFF) / 255.0f;
    session->transform.bgColor[1] = ((bg_rgba >> 16) & 0xFF) / 255.0f;
    session->transform.bgColor[2] = ((bg_rgba >> 8) & 0xFF) / 255.0f;
    session->transform.bgColor[3] = (bg_rgba & 0xFF) / 255.0f;
    session->orientedW = oriented_w;
    session->orientedH = oriented_h;
    session->scaleMode = scale_mode;
    session->zoom = zoom;
}

GEMM_API void gemm_session_redraw(void* sessionPtr) noexcept {
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session) return;

    std::lock_guard<std::mutex> lock(session->mutex);
    session->presentAllTargets();
}

GEMM_API int32_t gemm_session_decode_and_render(
    void* sessionPtr,
    int32_t codec,
    const uint8_t* annexb_data,
    int32_t data_len,
    int32_t* out_src_w,
    int32_t* out_src_h,
    int32_t* out_hw_active,
    uint8_t* out_bgra,
    int32_t out_bgra_capacity,
    int32_t* out_bgra_w,
    int32_t* out_bgra_h) noexcept {
#if !GEMM_HAS_FFMPEG
    (void)sessionPtr; (void)codec; (void)annexb_data; (void)data_len;
    (void)out_src_w; (void)out_src_h; (void)out_hw_active;
    (void)out_bgra; (void)out_bgra_capacity; (void)out_bgra_w; (void)out_bgra_h;
    return 0;
#else
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session || !annexb_data || data_len <= 0) return 0;

    std::lock_guard<std::mutex> lock(session->mutex);
    if (!session->codecCtx || session->activeCodec != codec) {
        if (!session->openDecoder(codec, true)) return 0;
    }

    if (av_new_packet(session->packet, data_len) < 0) return 0;
    std::memcpy(session->packet->data, annexb_data, static_cast<size_t>(data_len));
    int sendRes = avcodec_send_packet(session->codecCtx, session->packet);
    av_packet_unref(session->packet);
    if (sendRes < 0) {
        if (++session->decodeErrors > 15 && session->hwActive) {
            session->openDecoder(codec, false);
        }
        return 0;
    }

    bool produced = false;
    while (avcodec_receive_frame(session->codecCtx, session->decodedFrame) == 0) {
        AVFrame* f = session->decodedFrame;
        session->decodeErrors = 0;

        if (session->ensureNv12Texture(f->width, f->height)) {
            if (f->format == AV_PIX_FMT_D3D11) {
                auto* srcTex = reinterpret_cast<ID3D11Texture2D*>(f->data[0]);
                UINT slice = static_cast<UINT>(reinterpret_cast<intptr_t>(f->data[1]));
                D3D11_BOX box{0, 0, 0, static_cast<UINT>(f->width), static_cast<UINT>(f->height), 1};
                session->context->CopySubresourceRegion(
                    session->gpuNv12Texture.Get(), 0, 0, 0, 0, srcTex, slice, &box);
                session->hasFrame = true;
            } else {
                // Software decode path -> upload packed NV12 to GPU texture once
                const int w = f->width;
                const int h = f->height;
                session->cpuNv12Buffer.resize(static_cast<size_t>(w) * h * 3 / 2);
                uint8_t* dstY = session->cpuNv12Buffer.data();
                uint8_t* dstUV = dstY + static_cast<size_t>(w) * h;

                if (f->format == AV_PIX_FMT_NV12) {
                    for (int y = 0; y < h; ++y) {
                        std::memcpy(dstY + static_cast<size_t>(y) * w, f->data[0] + static_cast<size_t>(y) * f->linesize[0], w);
                    }
                    for (int y = 0; y < h / 2; ++y) {
                        std::memcpy(dstUV + static_cast<size_t>(y) * w, f->data[1] + static_cast<size_t>(y) * f->linesize[1], w);
                    }
                } else {
                    session->swsToNv12 = sws_getCachedContext(
                        session->swsToNv12, w, h, static_cast<AVPixelFormat>(f->format),
                        w, h, AV_PIX_FMT_NV12, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
                    if (session->swsToNv12) {
                        uint8_t* dstPlanes[2] = {dstY, dstUV};
                        int dstStrides[2] = {w, w};
                        sws_scale(session->swsToNv12, f->data, f->linesize, 0, h, dstPlanes, dstStrides);
                    }
                }

                // Recreate dynamic staging upload via UpdateSubresource
                // Note: NV12 UpdateSubresource expects a single contiguous buffer of Y + UV
                session->context->UpdateSubresource(session->gpuNv12Texture.Get(), 0, nullptr, dstY, static_cast<UINT>(w), 0);
                session->hasFrame = true;
            }
        }

        if (out_src_w) *out_src_w = f->width;
        if (out_src_h) *out_src_h = f->height;
        if (out_hw_active) *out_hw_active = session->hwActive ? 1 : 0;

        av_frame_unref(f);
        produced = true;
    }

    if (!produced) return 0;

    session->presentAllTargets();

    const bool needReadback = (out_bgra != nullptr && out_bgra_capacity > 0) || session->recorder.active;
    if (needReadback && session->hasFrame) {
        int32_t rw = session->orientedW > 0 ? session->orientedW : session->texW;
        int32_t rh = session->orientedH > 0 ? session->orientedH : session->texH;
        rw = std::max<int32_t>(2, rw & ~1);
        rh = std::max<int32_t>(2, rh & ~1);
        if (session->ensureOffscreenTargets(rw, rh)) {
            session->renderToTarget(session->offscreenRtv.Get(), rw, rh, false);
            session->context->CopyResource(session->offscreenStaging.Get(), session->offscreenRt.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(session->context->Map(session->offscreenStaging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
                const int32_t rowBytes = rw * 4;
                if (session->recorder.active) {
                    session->recorder.pushBgraFrame(static_cast<const uint8_t*>(mapped.pData), rw, rh, static_cast<int32_t>(mapped.RowPitch));
                }
                if (out_bgra && out_bgra_capacity >= rowBytes * rh) {
                    for (int32_t y = 0; y < rh; ++y) {
                        std::memcpy(out_bgra + static_cast<size_t>(y) * rowBytes,
                                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                                    rowBytes);
                    }
                    if (out_bgra_w) *out_bgra_w = rw;
                    if (out_bgra_h) *out_bgra_h = rh;
                }
                session->context->Unmap(session->offscreenStaging.Get(), 0);
            }
        }
    }

    return 1;
#endif
}

GEMM_API int32_t gemm_recorder_start(
    void* sessionPtr,
    const wchar_t* mp4_path,
    int32_t canvas_w,
    int32_t canvas_h,
    int32_t fps,
    int32_t audio_sample_rate,
    int32_t audio_channels) noexcept {
#if !GEMM_HAS_FFMPEG
    (void)sessionPtr; (void)mp4_path; (void)canvas_w; (void)canvas_h;
    (void)fps; (void)audio_sample_rate; (void)audio_channels;
    return 0;
#else
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session) return 0;
    std::lock_guard<std::mutex> lock(session->mutex);
    return session->recorder.start(mp4_path, canvas_w, canvas_h, fps, audio_sample_rate, audio_channels) ? 1 : 0;
#endif
}

GEMM_API void gemm_recorder_push_audio_s16le(void* sessionPtr, const uint8_t* pcm_data, int32_t byte_len) noexcept {
#if !GEMM_HAS_FFMPEG
    (void)sessionPtr; (void)pcm_data; (void)byte_len;
#else
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session) return;
    std::lock_guard<std::mutex> lock(session->mutex);
    session->recorder.pushAudioS16Le(pcm_data, byte_len);
#endif
}

GEMM_API void gemm_recorder_stop(void* sessionPtr) noexcept {
#if GEMM_HAS_FFMPEG
    auto* session = static_cast<GemSession*>(sessionPtr);
    if (!session) return;
    std::lock_guard<std::mutex> lock(session->mutex);
    session->recorder.stop();
#else
    (void)sessionPtr;
#endif
}
