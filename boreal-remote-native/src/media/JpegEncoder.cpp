#include "media/JpegEncoder.h"

#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <propidl.h>
#include <wrl/client.h>

#include <cstdio>
#include <cstring>

namespace boreal::media {
namespace {
using Microsoft::WRL::ComPtr;
}

struct JpegEncoder::Impl {
    ComPtr<IWICImagingFactory> factory;
    bool comOwned = false;
};

JpegEncoder::JpegEncoder() : impl_(std::make_unique<Impl>()) {
    // WIC needs COM on the calling thread; the encoder may be created on the
    // capture thread, so initialize it here and release in the destructor.
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    impl_->comOwned = SUCCEEDED(comHr);
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(impl_->factory.GetAddressOf()));
    if (FAILED(hr)) {
        impl_.reset();
    }
}

JpegEncoder::~JpegEncoder() = default;

std::vector<std::uint8_t> JpegEncoder::encode(const std::uint8_t* bgra, int width,
                                              int height, int stride, int quality) {
    std::vector<std::uint8_t> out;
    if (!impl_ || !bgra || width <= 0 || height <= 0 || stride <= 0) return out;

    // WIC is called on the capture thread; ensure COM is up on THIS thread.
    static thread_local const bool comReady = [] {
        return SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    }();
    if (!comReady) return out;

    ComPtr<IWICBitmap> bitmap;
    HRESULT hr = impl_->factory->CreateBitmapFromMemory(
        width, height, GUID_WICPixelFormat32bppBGRA,
        static_cast<UINT>(stride),
        static_cast<UINT>(stride) * static_cast<UINT>(height),
        const_cast<std::uint8_t*>(bgra), &bitmap);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }

    // Growable in-memory stream backing the JPEG encoder output.
    ComPtr<IStream> memStream(SHCreateMemStream(nullptr, 0));
    if (!memStream) return out;

    ComPtr<IWICStream> stream;
    hr = impl_->factory->CreateStream(&stream);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }
    hr = stream->InitializeFromIStream(memStream.Get());
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }

    ComPtr<IWICBitmapEncoder> encoder;
    hr = impl_->factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }
    hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    hr = encoder->CreateNewFrame(&frame, &props);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }

    PROPBAG2 bag{};
    bag.dwType = PROPBAG2_TYPE_DATA;
    bag.vt = VT_UI1;
    bag.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_UI1;
    v.bVal = static_cast<BYTE>(
        quality < 1 ? 1 : (quality > 100 ? 100 : quality));
    // Quality is best-effort; some WIC builds reject the property type.
    props->Write(1, &bag, &v);
    VariantClear(&v);

    hr = frame->Initialize(props.Get());
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }
    hr = frame->SetSize(width, height);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    hr = frame->SetPixelFormat(&fmt);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }

    hr = frame->WriteSource(bitmap.Get(), nullptr);
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }
    hr = frame->Commit();
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }
    hr = encoder->Commit();
    if (FAILED(hr)) { std::fwprintf(stderr, L"[jpeg] hr=0x%08lX\n", hr); return out; }

    // Read the encoded bytes back from the memory stream.
    LARGE_INTEGER zero{};
    memStream->Seek(zero, STREAM_SEEK_SET, nullptr);
    STATSTG stat{};
    hr = memStream->Stat(&stat, STATFLAG_NONAME);
    if (FAILED(hr) || stat.cbSize.QuadPart <= 0 ||
        stat.cbSize.QuadPart > 64LL * 1024 * 1024) {
        return out;
    }
    out.resize(static_cast<std::size_t>(stat.cbSize.QuadPart));
    ULONG read = 0;
    hr = memStream->Read(out.data(), static_cast<ULONG>(out.size()), &read);
    if (FAILED(hr) || read != out.size()) {
        out.clear();
    }
    return out;
}

std::string base64Encode(const std::uint8_t* data, std::size_t size) {
    static const char* tbl =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2) / 3) * 4);
    for (std::size_t i = 0; i < size; i += 3) {
        std::uint32_t n = static_cast<std::uint32_t>(data[i]) << 16;
        if (i + 1 < size) n |= static_cast<std::uint32_t>(data[i + 1]) << 8;
        if (i + 2 < size) n |= data[i + 2];
        out.push_back(tbl[(n >> 18) & 63]);
        out.push_back(tbl[(n >> 12) & 63]);
        out.push_back(i + 1 < size ? tbl[(n >> 6) & 63] : '=');
        out.push_back(i + 2 < size ? tbl[n & 63] : '=');
    }
    return out;
}

} // namespace boreal::media
