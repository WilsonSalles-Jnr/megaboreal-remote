#include "media/MemoryByteStream.h"

#include <cstring>

namespace boreal::media {

MemoryByteStream::MemoryByteStream(SampleCallback onSample)
    : onSample_(std::move(onSample)) {
    buffer_.reserve(256 * 1024);
}

STDMETHODIMP MemoryByteStream::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IStream || riid == __uuidof(IMFByteStream)) {
        *ppv = static_cast<IMFByteStream*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) MemoryByteStream::AddRef() {
    return refCount_++;
}

STDMETHODIMP_(ULONG) MemoryByteStream::Release() {
    ULONG remaining = --refCount_;
    if (remaining == 0) {
        delete this;
    }
    return remaining;
}

STDMETHODIMP MemoryByteStream::GetLength(QWORD* pqwLength) {
    if (!pqwLength) return E_POINTER;
    std::lock_guard<std::mutex> lock(mutex_);
    *pqwLength = buffer_.size();
    return S_OK;
}

STDMETHODIMP MemoryByteStream::SetLength(QWORD /*qwLength*/) {
    return E_NOTIMPL;
}

STDMETHODIMP MemoryByteStream::Write(const BYTE* pb, ULONG cb, ULONG* pcbWritten) {
    if (!pb && cb > 0) return E_POINTER;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        buffer_.insert(buffer_.end(), pb, pb + cb);
    }
    if (pcbWritten) *pcbWritten = cb;
    return S_OK;
}

STDMETHODIMP MemoryByteStream::Read(BYTE* pb, ULONG cb, ULONG* pcbRead) {
    if (!pb && cb > 0) return E_POINTER;
    std::lock_guard<std::mutex> lock(mutex_);
    const ULONG available = static_cast<ULONG>(buffer_.size() - position_);
    const ULONG toRead = cb < available ? cb : available;
    if (toRead > 0) {
        std::memcpy(pb, buffer_.data() + position_, toRead);
        position_ += toRead;
    }
    if (pcbRead) *pcbRead = toRead;
    return S_OK;
}

STDMETHODIMP MemoryByteStream::Seek(LONGLONG dlibMove, DWORD dwOrigin,
                                     ULONGLONG* pqwNewPosition) {
    std::lock_guard<std::mutex> lock(mutex_);
    LONGLONG base;
    switch (dwOrigin) {
        case STREAM_SEEK_SET: base = 0; break;
        case STREAM_SEEK_CUR: base = static_cast<LONGLONG>(position_); break;
        case STREAM_SEEK_END: base = static_cast<LONGLONG>(buffer_.size()); break;
        default: return STG_E_INVALIDFUNCTION;
    }
    const LONGLONG target = base + dlibMove;
    if (target < 0) return HRESULT_FROM_WIN32(ERROR_NEGATIVE_SEEK);
    position_ = static_cast<std::uint64_t>(target);
    if (pqwNewPosition) *pqwNewPosition = position_;
    return S_OK;
}

STDMETHODIMP MemoryByteStream::Clone(IStream** /*ppstClone*/) {
    return E_NOTIMPL;
}

STDMETHODIMP MemoryByteStream::Commit(DWORD /*grfCommitFlags*/) {
    return S_OK;
}

STDMETHODIMP MemoryByteStream::Revert() {
    return E_NOTIMPL;
}

STDMETHODIMP MemoryByteStream::LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) {
    return STG_E_INVALIDFUNCTION;
}

STDMETHODIMP MemoryByteStream::UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) {
    return STG_E_INVALIDFUNCTION;
}

STDMETHODIMP MemoryByteStream::Stat(STATSTG* pstatstg, DWORD grfStatFlag) {
    if (!pstatstg) return E_POINTER;
    std::memset(pstatstg, 0, sizeof(*pstatstg));
    std::lock_guard<std::mutex> lock(mutex_);
    pstatstg->cbSize.QuadPart = buffer_.size();
    pstatstg->type = STGTY_STREAM;
    return S_OK;
}

void MemoryByteStream::flush() {
    std::vector<std::uint8_t> out;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        out.swap(buffer_);
        position_ = 0;
    }
    if (!out.empty() && onSample_) {
        onSample_(out.data(), out.size());
    }
}

} // namespace boreal::media
