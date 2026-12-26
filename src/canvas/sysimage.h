// Pictures Qt has no reader for (EMF and WMF drawings, TIFF, WebP, JPEG XR, HEIC), read by Windows itself.
#pragma once
#include <QImage>

namespace sn {
/// A null image when it cannot be read, and always on other systems.
QImage systemImage(const QByteArray &bytes);
}
