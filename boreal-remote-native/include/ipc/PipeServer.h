#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <windows.h>

namespace boreal::ipc {

// Named-pipe JSON-lines server restricted to the current user (default DACL
// of the creating process applies; the pipe is not exposed to other users
// because the host runs in the interactive session).
class PipeServer {
public:
    using MessageHandler = std::function<void(const std::string& line)>;

    PipeServer(std::wstring pipeName, MessageHandler handler);
    ~PipeServer();

    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    // Runs the accept/serve loop on the calling thread until stop() is called.
    void run();
    void stop();

    // Sends a JSON line to the connected client. Thread-safe; drops the
    // message if no client is connected.
    void send(const std::string& line);

private:
    void serveClient(HANDLE pipe);

    std::wstring pipeName_;
    MessageHandler handler_;
    std::atomic<bool> running_{false};
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    CRITICAL_SECTION writeLock_;
};

} // namespace boreal::ipc
