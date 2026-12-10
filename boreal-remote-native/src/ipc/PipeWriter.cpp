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
            // Duplex so the watchdog ReadFile below can detect disconnects;
            // the Java client only ever reads from this pipe.
            PIPE_ACCESS_DUPLEX,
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
            connected_ = true;
            watchClient(pipe_); // returns when the client disconnects
            connected_ = false;
        }

        DisconnectNamedPipe(pipe_);
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
    }
}

// Blocks on ReadFile; the Java client never writes, so any return means the
// connection dropped (or the pipe was closed during shutdown).
void PipeWriter::watchClient(HANDLE pipe) {
    char chunk[64];
    DWORD read = 0;
    ReadFile(pipe, chunk, sizeof(chunk), &read, nullptr);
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
    DWORD written = 0;
    BOOL ok = WriteFile(pipe_, framed.data(), static_cast<DWORD>(framed.size()),
                        &written, nullptr);
    LeaveCriticalSection(&writeLock_);
    if (!ok) {
        connected_ = false;
    }
}

} // namespace boreal::ipc
