#pragma once

#include <atomic>
#include <string>
#include <windows.h>

namespace boreal::ipc {

// Write-only named-pipe endpoint for engine -> Java events/replies.
// The Java side connects with a read-only handle; this class only writes.
// A background reader detects client disconnect so senders can drop safely.
class PipeWriter {
public:
    PipeWriter(std::wstring pipeName);
    ~PipeWriter();

    PipeWriter(const PipeWriter&) = delete;
    PipeWriter& operator=(const PipeWriter&) = delete;

    // Runs the accept loop on the calling thread until stop() is called.
    void run();
    void stop();

    // Sends a JSON line to the connected client. Thread-safe; drops the
    // message if no client is connected.
    void send(const std::string& line);

    bool connected() const { return connected_.load(); }

private:
    void watchClient(HANDLE pipe);

    std::wstring pipeName_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    // Set when a WriteFile fails so watchClient stops blocking the pipe
    // handle (a synchronous ReadFile would serialize against WriteFile).
    std::atomic<bool> dead_{false};
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    CRITICAL_SECTION writeLock_;
};

} // namespace boreal::ipc
