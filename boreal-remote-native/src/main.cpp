// boreal-media-engine: native media engine for Boreal Remote.
//
// Responsibilities (Phase 4):
//   - DXGI Desktop Duplication capture of the interactive session
//   - H.264 encode via Media Foundation MFT
//   - Control protocol over \\.\pipe\<pipe-name> (JSON lines)
//   - Encoded samples are currently consumed internally (stats + optional
//     Annex-B dump file). WebRTC track transport arrives in Phase 5.
//
// Audio (WASAPI loopback) is intentionally NOT implemented yet (Phase 5).

#include "capture/DesktopDuplication.h"
#include "encode/H264Encoder.h"
#include "ipc/PipeServer.h"
#include "ipc/PipeWriter.h"
#include "protocol/Protocol.h"
#include "media/JpegEncoder.h"

#ifdef BOREAL_WEBRTC
#include "webrtc/WebRtcTransport.h"
#include "audio/WasapiLoopback.h"
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

#ifdef BOREAL_WEBRTC
// C callback bridge: WebRtcTransport uses a plain function pointer because it
// is compiled with clang+libc++ while this TU uses the MSVC STL.
void onWebRtcEvent(void* userData, const char* kind, const char* sdp,
                   const char* candidate, const char* sdpMid,
                   int sdpMLineIndex) {
    auto& evtPipe = *static_cast<boreal::ipc::PipeWriter*>(userData);
    evtPipe.send(boreal::protocol::makeWebRtcEvent(
        kind, sdp, candidate, sdpMid, sdpMLineIndex));
}
#endif

struct Engine {
    std::mutex mutex;
    std::unique_ptr<boreal::capture::DesktopDuplication> capture;
    std::unique_ptr<boreal::encode::H264Encoder> encoder;
    boreal::protocol::EngineStatus status;
    boreal::protocol::StartStreamParams config;
    std::atomic<bool> streaming{false};
    std::wstring dumpPath;
    std::mutex dumpMutex;
    std::ofstream dumpFile;

#ifdef BOREAL_WEBRTC
    std::unique_ptr<boreal::webrtc::WebRtcTransport> webrtc;
    std::unique_ptr<boreal::audio::WasapiLoopback> audioCapture;
    // Reusable scratch for float -> int16 PCM conversion.
    std::vector<std::int16_t> audioScratch;
    std::mutex audioMutex;
#endif

    // DEV-ONLY MJPEG path: sends base64 JPEG frames as "MJPEG <b64>" lines on
    // the event pipe. Violates the "no media over pipe" rule on purpose —
    // for validating the capture pipeline before WebRTC lands. Off by default.
    std::unique_ptr<boreal::media::JpegEncoder> jpegEncoder;
    std::atomic<std::int64_t> lastJpegMs{0};
    std::atomic<std::int64_t> lastVideoPushMs{0};
    boreal::ipc::PipeWriter* eventPipe = nullptr;

    void sendStatus(boreal::ipc::PipeWriter& pipe, const std::string& requestId) {
        std::lock_guard<std::mutex> lock(mutex);
        status.captureFps = capture ? capture->fps() : 0.0;
        status.encodedFps = encoder ? encoder->encodedFps() : 0.0;
        if (encoder && !encoder->healthy()) {
            status.state = "FAILED";
            status.lastError = encoder->lastError();
        }
        pipe.send(boreal::protocol::makeStatusMessage(requestId, status));
    }
};

void onEncodedSample(Engine& engine, const std::uint8_t* data, std::uint32_t size,
                     std::int64_t pts) {
    (void)pts;
    if (engine.dumpPath.empty()) return;
    std::lock_guard<std::mutex> lock(engine.dumpMutex);
    if (!engine.dumpFile.is_open()) {
        engine.dumpFile.open(engine.dumpPath, std::ios::binary | std::ios::trunc);
    }
    if (engine.dumpFile.is_open()) {
        engine.dumpFile.write(reinterpret_cast<const char*>(data), size);
        engine.dumpFile.flush();
    }
}

#ifdef BOREAL_WEBRTC
bool startAudioCapture(Engine& engine) {
    if (engine.audioCapture) return true;
    auto capture = std::make_unique<boreal::audio::WasapiLoopback>();
    // libwebrtc encodes Opus internally; the engine only feeds PCM.
    // WASAPI delivers float32 — convert to s16 for the audio track.
    const bool ok = capture->start(
        [&engine](const float* pcm, std::uint32_t frames,
                  std::uint32_t channels, std::uint32_t rate) {
            if (!engine.webrtc || !engine.webrtc->active()) return;
            const std::size_t n =
                static_cast<std::size_t>(frames) * channels;
            std::lock_guard<std::mutex> lock(engine.audioMutex);
            if (engine.audioScratch.size() < n) {
                engine.audioScratch.resize(n);
            }
            // Software gain: WASAPI loopback arrives at full scale
            // and sounds too loud on clients; scale before s16.
            constexpr float kAudioGain = 0.5f;
            for (std::size_t i = 0; i < n; ++i) {
                float s = pcm[i] * kAudioGain;
                s = s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s);
                engine.audioScratch[i] =
                    static_cast<std::int16_t>(s * 32767.0f);
            }
            engine.webrtc->pushAudio(engine.audioScratch.data(),
                                     frames, channels, rate);
        });
    if (!ok) {
        capture->stop();
        return false;
    }
    engine.audioCapture = std::move(capture);
    return true;
}

void stopAudioCapture(Engine& engine) {
    if (engine.audioCapture) {
        engine.audioCapture->stop();
        engine.audioCapture.reset();
    }
}
#endif

void startStream(Engine& engine, boreal::ipc::PipeWriter& pipe,
                 const boreal::protocol::StartStreamParams& params,
                 const std::string& requestId) {
    std::lock_guard<std::mutex> lock(engine.mutex);

    if (params.videoCodec != "H264") {
        pipe.send(boreal::protocol::makeErrorMessage(requestId, "unsupported video codec"));
        return;
    }

    try {
        if (!engine.capture) {
            engine.capture = std::make_unique<boreal::capture::DesktopDuplication>();
            engine.capture->initialize(0);
        }
        if (!engine.encoder) {
            engine.encoder = std::make_unique<boreal::encode::H264Encoder>();
            engine.encoder->setEncodedSampleCallback(
                [&engine](const std::uint8_t* d, std::uint32_t s, std::int64_t pts) {
                    onEncodedSample(engine, d, s, pts);
                });
        }

        engine.config = params;
        const int w = params.width > 0 ? params.width : engine.capture->width();
        const int h = params.height > 0 ? params.height : engine.capture->height();
#ifdef BOREAL_WEBRTC
        if (engine.webrtc) {
            engine.webrtc->setTargetResolution(w, h);
        }
#endif

        engine.encoder->configure(w, h, params.fps,
                                  params.videoBitrate > 0 ? params.videoBitrate : 6'000'000);
        // DXGI acquires at display refresh; only read back targetFps frames.
        engine.capture->setTargetFps(params.fps > 0 ? params.fps : 30);
        engine.status.state = "STARTING";
        engine.status.video = true;
        engine.status.audio = false; // WASAPI loopback: Phase 5
        engine.status.lastError.clear();

        engine.streaming = true;
        engine.capture->start([&engine](int width, int height, int stride,
                                        const std::uint8_t* pixels) {
            if (!engine.streaming.load()) return;
#ifdef BOREAL_WEBRTC
            // Once the peer connection is up, libwebrtc encures the raw
            // frames itself; the OpenH264 path stays as fallback/dump.
            // DXGI delivers frames at the display refresh rate, so pace the
            // WebRTC path to the configured fps — the BGRA->I420 conversion
            // and libwebrtc encode are too expensive to run uncapped.
            if (engine.webrtc && engine.webrtc->connected()) {
                const int targetFps = engine.config.fps > 0 ? engine.config.fps : 30;
                const auto nowMs = std::chrono::duration_cast<
                    std::chrono::milliseconds>(std::chrono::steady_clock::now()
                        .time_since_epoch()).count();
                if (nowMs - engine.lastVideoPushMs.load() >= 1000 / targetFps) {
                    engine.lastVideoPushMs.store(nowMs);
                    engine.webrtc->pushVideoFrame(pixels, stride, width, height);
                }
            } else if (engine.encoder) {
                engine.encoder->submitFrame(pixels, stride, width, height);
            }
#else
            if (engine.encoder) {
                engine.encoder->submitFrame(pixels, stride, width, height);
            }
#endif
            // DEV-ONLY: ~8 fps MJPEG over the event pipe.
            if (engine.jpegEncoder && engine.eventPipe) {
                const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                if (now - engine.lastJpegMs.load() >= 120) {
                    engine.lastJpegMs.store(now);
                    auto jpg = engine.jpegEncoder->encode(pixels, width, height,
                                                          stride, 65);
                    if (!jpg.empty()) {
                        engine.eventPipe->send("MJPEG " +
                            boreal::media::base64Encode(jpg.data(), jpg.size()));
                    }
                }
            }
        });

        engine.status.state = "RUNNING";
        pipe.send(boreal::protocol::makeStatusMessage(requestId, engine.status));

#ifdef BOREAL_WEBRTC
        if (params.audioEnabled) {
            startAudioCapture(engine);
        }
        engine.status.audio = engine.audioCapture != nullptr;
#endif
    } catch (const std::exception& e) {
        engine.status.state = "FAILED";
        engine.status.lastError = e.what();
        engine.status.video = false;
        pipe.send(boreal::protocol::makeStatusMessage(requestId, engine.status));
    }
}

void stopStream(Engine& engine, boreal::ipc::PipeWriter& pipe,
                const std::string& requestId) {
    std::lock_guard<std::mutex> lock(engine.mutex);
    engine.streaming = false;
    if (engine.capture) engine.capture->stop();
    if (engine.encoder) engine.encoder->flush();
#ifdef BOREAL_WEBRTC
    stopAudioCapture(engine);
    if (engine.webrtc) {
        engine.webrtc->close();
    }
#endif
    engine.status.state = "STOPPED";
    engine.status.video = false;
    engine.status.audio = false;
    pipe.send(boreal::protocol::makeStatusMessage(requestId, engine.status));
}

std::wstring wideFromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), len);
    return w;
}

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    std::string pipeName = "boreal-remote-media";
    std::wstring dumpPath;
    bool mjpeg = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg.rfind(L"--pipe=", 0) == 0) {
            int len = WideCharToMultiByte(CP_UTF8, 0, arg.c_str() + 7, -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(len - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, arg.c_str() + 7, -1, s.data(), len, nullptr, nullptr);
            pipeName = s;
        } else if (arg.rfind(L"--dump=", 0) == 0) {
            dumpPath = arg.substr(7);
        } else if (arg == L"--mjpeg") {
            mjpeg = true;
        }
    }

    Engine engine;
    engine.dumpPath = dumpPath;

    // Two unidirectional pipes: <base>-cmd carries Java -> engine commands,
    // <base>-evt carries engine -> Java replies/events. Splitting directions
    // avoids read/write serialization on a single synchronous pipe handle.
    const std::wstring base = wideFromUtf8(pipeName);
    boreal::ipc::PipeWriter evtPipe(base + L"-evt");
    std::thread evtThread([&evtPipe] { evtPipe.run(); });
    evtThread.detach();

    engine.eventPipe = &evtPipe;
    if (mjpeg) {
        engine.jpegEncoder = std::make_unique<boreal::media::JpegEncoder>();
        std::fwprintf(stderr, L"[boreal-media-engine] MJPEG debug mode enabled\n");
    }

    boreal::ipc::PipeServer server(base + L"-cmd",
        [&engine, &evtPipe](const std::string& line) {
            boreal::protocol::MessageType type;
            boreal::protocol::StartStreamParams params;
            std::string requestId, error;

            if (!boreal::protocol::parseCommand(line, type, params, requestId, error)) {
                evtPipe.send(boreal::protocol::makeErrorMessage(requestId, error));
                return;
            }

            switch (type) {
                case boreal::protocol::MessageType::kStartStream:
                    startStream(engine, evtPipe, params, requestId);
                    break;
                case boreal::protocol::MessageType::kStopStream:
                    stopStream(engine, evtPipe, requestId);
                    break;
                case boreal::protocol::MessageType::kRestartStream:
                    stopStream(engine, evtPipe, requestId);
                    startStream(engine, evtPipe, params, requestId);
                    break;
                case boreal::protocol::MessageType::kSetBitrate:
                    if (engine.encoder) {
                        std::lock_guard<std::mutex> lock(engine.mutex);
                        engine.encoder->setBitrate(params.videoBitrate);
                        engine.config.videoBitrate = params.videoBitrate;
                    }
                    engine.sendStatus(evtPipe, requestId);
                    break;
                case boreal::protocol::MessageType::kSetResolution: {
                    // Applies live: WebRtcTransport reads the target size on
                    // every frame; the OpenH264 fallback is reconfigured.
                    std::lock_guard<std::mutex> lock(engine.mutex);
                    if (params.width > 0 && params.height > 0) {
                        engine.config.width = params.width;
                        engine.config.height = params.height;
#ifdef BOREAL_WEBRTC
                        if (engine.webrtc) {
                            engine.webrtc->setTargetResolution(
                                params.width, params.height);
                        }
#endif
                        if (engine.encoder) {
                            engine.encoder->configure(
                                params.width, params.height,
                                engine.config.fps > 0 ? engine.config.fps : 30,
                                engine.config.videoBitrate > 0
                                    ? engine.config.videoBitrate : 6'000'000);
                        }
                    }
                    if (params.hasVideoBitrate && params.videoBitrate > 0) {
                        engine.config.videoBitrate = params.videoBitrate;
#ifdef BOREAL_WEBRTC
                        if (engine.webrtc) {
                            engine.webrtc->setMaxBitrateBps(
                                static_cast<std::int64_t>(params.videoBitrate));
                        }
#endif
                        if (engine.encoder) {
                            engine.encoder->setBitrate(params.videoBitrate);
                        }
                    }
                    evtPipe.send(boreal::protocol::makeStatusMessage(
                        requestId, engine.status));
                    break;
                }
                case boreal::protocol::MessageType::kSetAudioEnabled: {
                    std::lock_guard<std::mutex> lock(engine.mutex);
#ifdef BOREAL_WEBRTC
                    if (params.audioEnabled) {
                        startAudioCapture(engine);
                    } else {
                        stopAudioCapture(engine);
                    }
                    engine.status.audio = engine.audioCapture != nullptr;
                    engine.config.audioEnabled = params.audioEnabled;
#endif
                    evtPipe.send(boreal::protocol::makeStatusMessage(
                        requestId, engine.status));
                    break;
                }
                case boreal::protocol::MessageType::kSignal:
#ifdef BOREAL_WEBRTC
                    if (!engine.webrtc) {
                        engine.webrtc =
                            std::make_unique<boreal::webrtc::WebRtcTransport>();
                        engine.webrtc->setEventCallback(
                            &onWebRtcEvent, &evtPipe);
                        int tw = 0, th = 0;
                        std::uint64_t tb = 0;
                        {
                            std::lock_guard<std::mutex> cfgLock(engine.mutex);
                            tw = engine.config.width;
                            th = engine.config.height;
                            tb = engine.config.videoBitrate;
                        }
                        engine.webrtc->setTargetResolution(tw, th);
                        if (tb > 0) {
                            engine.webrtc->setMaxBitrateBps(
                                static_cast<std::int64_t>(tb));
                        }
                    }
                    engine.webrtc->onSignal(params.signalJson.c_str());
#else
                    evtPipe.send(boreal::protocol::makeErrorMessage(
                        requestId, "WebRTC transport not built (BOREAL_WEBRTC=OFF)"));
#endif
                    break;
                case boreal::protocol::MessageType::kGetStatus:
                    engine.sendStatus(evtPipe, requestId);
                    break;
                case boreal::protocol::MessageType::kShutdown: {
                    engine.sendStatus(evtPipe, requestId);
                    // Exit after the reply has been flushed.
                    std::thread([] {
                        std::this_thread::sleep_for(std::chrono::milliseconds(200));
                        std::exit(0);
                    }).detach();
                    break;
                }
                case boreal::protocol::MessageType::kUnknown:
                    evtPipe.send(boreal::protocol::makeErrorMessage(requestId, "unknown type"));
                    break;
            }
        });

    server.run();
    return 0;
}
