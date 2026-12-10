#include "ipc/PipeServer.h"
#include "protocol/Protocol.h"

#include <vector>

namespace boreal::ipc {

PipeServer::PipeServer(std::wstring pipeName, MessageHandler handler)
    : pipeName_(std::move(pipeName)), handler_(std::move(handler)) {
    InitializeCriticalSection(&writeLock_);
}

PipeServer::~PipeServer() {
    stop();
    DeleteCriticalSection(&writeLock_);
    if (pipe_ != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe_);
    }
}

void PipeServer::run() {
    running_ = true;
    const std::wstring fullName = L"\\\\.\\pipe\\" + pipeName_;

    while (running_) {
        pipe_ = CreateNamedPipeW(
            fullName.c_str(),
            PIPE_ACCESS_DUPLEX,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            1,               // single instance: one Java backend only
            64 * 1024,       // out buffer
            64 * 1024,       // in buffer
            0,               // default timeout
            nullptr);        // default security: current user only

        if (pipe_ == INVALID_HANDLE_VALUE) {
            Sleep(500);
            continue;
        }

        // Wait for a client with a cancellable wait so stop() is responsive.
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL connected = ConnectNamedPipe(pipe_, &ov);
        DWORD err = GetLastError();
        if (!connected && err == ERROR_IO_PENDING) {
            HANDLE waits[2] = {ov.hEvent, nullptr};
            // Poll running_ every 250 ms.
            while (running_) {
                DWORD w = WaitForSingleObject(ov.hEvent, 250);
                if (w == WAIT_OBJECT_0) {
                    connected = TRUE;
                    break;
                }
            }
            if (!connected) {
                CancelIoEx(pipe_, &ov);
                CloseHandle(ov.hEvent);
                CloseHandle(pipe_);
                pipe_ = INVALID_HANDLE_VALUE;
                break;
            }
        }
        CloseHandle(ov.hEvent);

        if (connected || GetLastError() == ERROR_PIPE_CONNECTED) {
            serveClient(pipe_);
        }

        DisconnectNamedPipe(pipe_);
        CloseHandle(pipe_);
        pipe_ = INVALID_HANDLE_VALUE;
    }
}

void PipeServer::serveClient(HANDLE pipe) {
    std::string buffer;
    buffer.reserve(4096);
    char chunk[4096];

    while (running_) {
        DWORD read = 0;
        if (!ReadFile(pipe, chunk, sizeof(chunk), &read, nullptr) || read == 0) {
            break; // client disconnected
        }
        buffer.append(chunk, read);

        size_t pos;
        while ((pos = buffer.find('\n')) != std::string::npos) {
            std::string line = buffer.substr(0, pos);
            buffer.erase(0, pos + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.size() > 64 * 1024) {
                send(protocol::makeErrorMessage("", "message too large"));
                continue;
            }
            handler_(line);
        }
        if (buffer.size() > 64 * 1024) {
            buffer.clear(); // oversized unterminated message: drop
        }
    }
}

void PipeServer::stop() {
    running_ = false;
    if (pipe_ != INVALID_HANDLE_VALUE) {
        CancelIoEx(pipe_, nullptr);
        // Unblock a pending ConnectNamedPipe by connecting a dummy client.
        HANDLE dummy = CreateFileW(
            (L"\\\\.\\pipe\\" + pipeName_).c_str(),
            GENERIC_READ | GENERIC_WRITE, 0, nullptr,
            OPEN_EXISTING, 0, nullptr);
        if (dummy != INVALID_HANDLE_VALUE) {
            CloseHandle(dummy);
        }
    }
}

void PipeServer::send(const std::string& line) {
    if (pipe_ == INVALID_HANDLE_VALUE) {
        return;
    }
    std::string framed = line;
    framed.push_back('\n');
    EnterCriticalSection(&writeLock_);
    DWORD written = 0;
    WriteFile(pipe_, framed.data(), static_cast<DWORD>(framed.size()), &written, nullptr);
    LeaveCriticalSection(&writeLock_);
}

} // namespace boreal::ipc
