#include "ipc/PipeWriter.h"

namespace boreal::ipc {

PipeWriter::PipeWriter(std::wstring pipeName)
    : pipeName_(std::move(pipeName)) {
    InitializeCriticalSection(&writeLock_);
}

PipeWriter::~PipeWriter() {
    stop();
    DeleteCriticalSection(&writeLock_);
    if (pipe_ != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe_);
    }
}

void PipeWriter::run() {
    running_ = true;
    const std::wstring fullName = L"\\\\.\\pipe\\" + pipeName_;

    while (running_) {
        pipe_ = CreateNamedPipeW(
            fullName.c_str(),
            // Duplex + overlapped: watchClient reads with OVERLAPPED so the
            // synchronous ReadFile doesn't serialize against WriteFile on
            // this same handle. The Java client only ever reads.
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            1,
            64 * 1024,
            0,
            0,
            nullptr);

        if (pipe_ == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }

        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL ok = ConnectNamedPipe(pipe_, &ov);
        DWORD err = GetLastError();
        if (!ok && err == ERROR_IO_PENDING) {
            while (running_) {
                DWORD w = WaitForSingleObject(ov.hEvent, 250);
                if (w == WAIT_OBJECT_0) {
                    ok = TRUE;
                    break;
                }
            }
            if (!ok) {
                CancelIoEx(pipe_, &ov);
                CloseHandle(ov.hEvent);
                CloseHandle(pipe_);
                pipe_ = INVALID_HANDLE_VALUE;
                break;
            }
        }
        CloseHandle(ov.hEvent);

        if (ok || GetLastError() == ERROR_PIPE_CONNECTED) {
            dead_ = false;
            connected_ = true;
            watchClient(pipe_); // returns when the client disconnects
            connected_ = false;
        }

        DisconnectNamedPipe(pipe_);
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
    }
}

// Overlapped ReadFile used only to detect disconnect. The Java client never
// writes, so completion means the connection dropped. The read must be
// overlapped: a synchronous ReadFile would serialize against WriteFile on
// the same handle and block all outgoing messages.
void PipeWriter::watchClient(HANDLE pipe) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    char chunk[64];
    DWORD read = 0;
    BOOL pending = ReadFile(pipe, chunk, sizeof(chunk), &read, &ov);
    if (!pending && GetLastError() != ERROR_IO_PENDING) {
        CloseHandle(ov.hEvent);
        return;
    }
    while (running_ && !dead_) {
        DWORD w = WaitForSingleObject(ov.hEvent, 250);
        if (w == WAIT_OBJECT_0) break;   // completed: disconnect or stray data
        if (w != WAIT_TIMEOUT) break;
    }
    if (pending) CancelIoEx(pipe_, &ov);
    CloseHandle(ov.hEvent);
}

void PipeWriter::stop() {
    running_ = false;
    if (pipe_ != INVALID_HANDLE_VALUE) {
        CancelIoEx(pipe_, nullptr);
        HANDLE dummy = CreateFileW(
            (L"\\\\.\\pipe\\" + pipeName_).c_str(),
            GENERIC_READ, 0, nullptr,
            OPEN_EXISTING, 0, nullptr);
        if (dummy != INVALID_HANDLE_VALUE) {
            CloseHandle(dummy);
        }
    }
}

void PipeWriter::send(const std::string& line) {
    if (pipe_ == INVALID_HANDLE_VALUE || !connected_.load()) {
        return;
    }
    std::string framed = line;
    framed.push_back('\n');
    EnterCriticalSection(&writeLock_);
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD written = 0;
    BOOL ok = WriteFile(pipe_, framed.data(), static_cast<DWORD>(framed.size()),
                        &written, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        ok = WaitForSingleObject(ov.hEvent, INFINITE) == WAIT_OBJECT_0 &&
             GetOverlappedResult(pipe_, &ov, &written, FALSE);
    }
    CloseHandle(ov.hEvent);
    LeaveCriticalSection(&writeLock_);
    if (!ok) {
        connected_ = false;
        dead_ = true;
    }
}

} // namespace boreal::ipc
