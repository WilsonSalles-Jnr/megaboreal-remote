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
#ifdef BOREAL_WEBRTC
    if (engine.webrtc) {
        engine.webrtc->pushVideo(data, size, pts);
    }
#endif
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

        engine.encoder->configure(w, h, params.fps,
                                  params.videoBitrate > 0 ? params.videoBitrate : 6'000'000);
        engine.status.state = "STARTING";
        engine.status.video = true;
        engine.status.audio = false; // WASAPI loopback: Phase 5
        engine.status.lastError.clear();

        engine.streaming = true;
        engine.capture->start([&engine](int width, int height, int stride,
                                        const std::uint8_t* pixels) {
            if (engine.streaming.load() && engine.encoder) {
                engine.encoder->submitFrame(pixels, stride, width, height);
            }
        });

        engine.status.state = "RUNNING";
        pipe.send(boreal::protocol::makeStatusMessage(requestId, engine.status));

#ifdef BOREAL_WEBRTC
        if (params.audioEnabled && !engine.audioCapture) {
            engine.audioCapture = std::make_unique<boreal::audio::WasapiLoopback>();
            // libwebrtc encodes Opus internally; the engine only feeds PCM.
            // WASAPI delivers float32 — convert to s16 for the audio track.
            engine.audioCapture->start(
                [&engine](const float* pcm, std::uint32_t frames,
                          std::uint32_t channels, std::uint32_t rate) {
                    if (!engine.webrtc || !engine.webrtc->active()) return;
                    const std::size_t n =
                        static_cast<std::size_t>(frames) * channels;
                    std::lock_guard<std::mutex> lock(engine.audioMutex);
                    if (engine.audioScratch.size() < n) {
                        engine.audioScratch.resize(n);
                    }
                    for (std::size_t i = 0; i < n; ++i) {
                        float s = pcm[i];
                        s = s < -1.0f ? -1.0f : (s > 1.0f ? 1.0f : s);
                        engine.audioScratch[i] =
                            static_cast<std::int16_t>(s * 32767.0f);
                    }
                    engine.webrtc->pushAudio(engine.audioScratch.data(),
                                             static_cast<std::uint32_t>(n));
                    (void)rate;
                });
        }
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
    if (engine.audioCapture) {
        engine.audioCapture->stop();
        engine.audioCapture.reset();
    }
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
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg.rfind(L"--pipe=", 0) == 0) {
            int len = WideCharToMultiByte(CP_UTF8, 0, arg.c_str() + 7, -1, nullptr, 0, nullptr, nullptr);
            std::string s(static_cast<size_t>(len - 1), '\0');
            WideCharToMultiByte(CP_UTF8, 0, arg.c_str() + 7, -1, s.data(), len, nullptr, nullptr);
            pipeName = s;
        } else if (arg.rfind(L"--dump=", 0) == 0) {
            dumpPath = arg.substr(7);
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
                case boreal::protocol::MessageType::kSetResolution:
                case boreal::protocol::MessageType::kSetAudioEnabled:
                    // Applied on next START_STREAM/RESTART_STREAM.
                    engine.sendStatus(evtPipe, requestId);
                    break;
                case boreal::protocol::MessageType::kSignal:
#ifdef BOREAL_WEBRTC
                    if (!engine.webrtc) {
                        engine.webrtc =
                            std::make_unique<boreal::webrtc::WebRtcTransport>();
                        engine.webrtc->setEventCallback(
                            [&evtPipe](const std::string& kind,
                                       const std::string& sdp,
                                       const std::string& candidate,
                                       const std::string& sdpMid,
                                       int sdpMLineIndex) {
                                evtPipe.send(boreal::protocol::makeWebRtcEvent(
                                    kind, sdp, candidate, sdpMid, sdpMLineIndex));
                            });
                    }
                    engine.webrtc->onSignal(params.signalJson);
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
