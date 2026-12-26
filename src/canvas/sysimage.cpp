#include "sysimage.h"
#include <algorithm>
#ifdef Q_OS_WIN
#define NOMINMAX
#include <windows.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#endif

namespace sn {

#ifdef Q_OS_WIN
/// EMF, and WMF with or without the header that gives its size.
static QImage metafile(const QByteArray &bytes) {
    const auto *data = reinterpret_cast<const BYTE *>(bytes.constData());
    HENHMETAFILE f = nullptr;
    if (bytes.size() > 88 && bytes.mid(40, 4) == " EMF") {
        f = SetEnhMetaFileBits(UINT(bytes.size()), data);
    } else {
        const bool placed = bytes.startsWith("\xD7\xCD\xC6\x9A") && bytes.size() > 40;
        if (!placed && !bytes.startsWith(QByteArray("\x01\x00\x09\x00", 4))) return {};
        METAFILEPICT size{MM_ANISOTROPIC, 0, 0, nullptr};
        if (placed) { // left, top, right, bottom and units to an inch, from byte 6
            auto word = [&](int at) { return int(qint16(quint16(data[at]) | quint16(data[at + 1]) << 8)); };
            const int inch = std::max(1, word(14));
            size.xExt = std::abs(word(10) - word(6)) * 2540 / inch;
            size.yExt = std::abs(word(12) - word(8)) * 2540 / inch;
        }
        const int skip = placed ? 22 : 0;
        f = SetWinMetaFileBits(UINT(bytes.size() - skip), data + skip, nullptr, size.xExt > 0 && size.yExt > 0 ? &size : nullptr);
    }
    if (!f) return {};
    ENHMETAHEADER head{};
    QImage out;
    if (GetEnhMetaFileHeader(f, sizeof head, &head)) {
        const double w = head.rclFrame.right - head.rclFrame.left, h = head.rclFrame.bottom - head.rclFrame.top; // 1/100 mm
        if (w > 0 && h > 0) {
            // twice the size of the screen's own, for drawings made of lines
            const double k = std::min({2 * 96 / 2540.0, 1600 / w, 1600 / h});
            const int pw = std::max(1, int(w * k)), ph = std::max(1, int(h * k));
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), pw, -ph, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            void *bits = nullptr;
            HDC dc = CreateCompatibleDC(nullptr);
            HBITMAP map = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (map && bits) {
                HGDIOBJ was = SelectObject(dc, map);
                RECT all{0, 0, pw, ph};
                FillRect(dc, &all, HBRUSH(GetStockObject(WHITE_BRUSH)));
                PlayEnhMetaFile(dc, f, &all);
                GdiFlush();
                out = QImage(static_cast<const uchar *>(bits), pw, ph, pw * 4, QImage::Format_RGB32).copy();
                SelectObject(dc, was);
            }
            if (map) DeleteObject(map);
            DeleteDC(dc);
        }
    }
    DeleteEnhMetaFile(f);
    return out;
}

static QImage codec(const QByteArray &bytes) {
    using Microsoft::WRL::ComPtr;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    QImage out;
    {
        ComPtr<IWICImagingFactory> make;
        ComPtr<IStream> from;
        ComPtr<IWICBitmapDecoder> file;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> to;
        from.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(bytes.constData()), UINT(bytes.size())));
        UINT w = 0, h = 0;
        if (from && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&make)))
            && SUCCEEDED(make->CreateDecoderFromStream(from.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &file)) && SUCCEEDED(file->GetFrame(0, &frame))
            && SUCCEEDED(make->CreateFormatConverter(&to))
            && SUCCEEDED(to->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))
            && SUCCEEDED(to->GetSize(&w, &h)) && w && h && quint64(w) * h <= 60'000'000) {
            QImage img(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
            if (!img.isNull() && SUCCEEDED(to->CopyPixels(nullptr, UINT(img.bytesPerLine()), UINT(img.sizeInBytes()), img.bits()))) out = img;
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return out;
}

QImage systemImage(const QByteArray &bytes) {
    if (bytes.size() < 20 || bytes.size() > 200'000'000) return {};
    const QImage drawing = metafile(bytes);
    return drawing.isNull() ? codec(bytes) : drawing;
}
#else
QImage systemImage(const QByteArray &) { return {}; }
#endif

} // namespace sn
