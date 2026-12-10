#pragma once

#include <mfapi.h>
#include <mfobjects.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

namespace boreal::media {

// Minimal IMFByteStream that appends written bytes to an in-memory queue.
// Used as the Sink Writer target until the WebRTC track transport lands
// (Phase 5); the queued samples are handed to a consumer callback.
class MemoryByteStream : public IMFByteStream {
public:
    using SampleCallback = std::function<void(const std::uint8_t* data, std::uint64_t size)>;

    MemoryByteStream(SampleCallback onSample);

    // IMFByteStream / IStream -------------------------------------------------
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP GetLength(QWORD* pqwLength) override;
    STDMETHODIMP SetLength(QWORD qwLength) override;
    STDMETHODIMP Write(const BYTE* pb, ULONG cb, ULONG* pcbWritten) override;
    STDMETHODIMP Read(BYTE* pb, ULONG cb, ULONG* pcbRead) override;
    STDMETHODIMP Seek(LONGLONG dlibMove, DWORD dwOrigin, ULONGLONG* pqwNewPosition) override;
    STDMETHODIMP Clone(IStream** ppstClone) override;
    STDMETHODIMP Commit(DWORD grfCommitFlags) override;
    STDMETHODIMP Revert() override;
    STDMETHODIMP LockRegion(ULARGE_INTEGER libOffset, ULARGE_INTEGER cb, DWORD dwLockType) override;
    STDMETHODIMP UnlockRegion(ULARGE_INTEGER libOffset, ULARGE_INTEGER cb, DWORD dwLockType) override;
    STDMETHODIMP Stat(STATSTG* pstatstg, DWORD grfStatFlag) override;

    void flush(); // delivers queued bytes to the callback

private:
    ~MemoryByteStream() = default;

    std::atomic<ULONG> refCount_{1};
    SampleCallback onSample_;
    std::mutex mutex_;
    std::vector<std::uint8_t> buffer_;
    std::uint64_t position_ = 0;
};

} // namespace boreal::media
