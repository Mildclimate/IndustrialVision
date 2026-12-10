#include "infrastructure/qt_image_source.h"

#include <QDir>
#include <QImage>
#include <QImageReader>

#include <cstddef>
#include <cstring>
#include <utility>

namespace industrial_vision::infrastructure {

QtImageSource::QtImageSource(
    application::IImageRepository& imageRepository, QString dataDirectory)
    : imageRepository_(imageRepository),
      dataDirectory_(std::move(dataDirectory))
{
}

std::optional<application::ImageFrame> QtImageSource::load(
    const std::string& imageId)
{
    const auto image = imageRepository_.findImage(imageId);
    if (!image) {
        return std::nullopt;
    }

    const QString path =
        QDir(dataDirectory_).filePath(QString::fromStdString(image->relativePath));

    QImageReader reader(path);
    reader.setAutoTransform(true);
    // decode image = bytes -> pixels
    const QImage decoded = reader.read(); // 读取图像
    if (decoded.isNull()) {
        return std::nullopt;
    }

    // 统一成 8 位 RGB，算法只需处理一种像素布局。
    // 不论输入格式如何，经过这个都转为 RGB888 格式。
    // JPEG(RGB32) -> RGB888
    // PNG(ARGB32) -> RGB888
    const QImage rgb = decoded.convertToFormat(QImage::Format_RGB888);
    if (rgb.isNull()) {
        return std::nullopt;
    }
    // BMP 不压缩 - 解码复杂度极低
    // PNG 无损压缩 - 解码复杂度中
    // JPEG 有损压缩 - 解码复杂度高
    application::ImageFrame frame;
    frame.width = rgb.width();
    frame.height = rgb.height();
    frame.channels = 3;
    // Qt 的 RGB888 每行按 4 字节对齐，步长可能大于 width * 3。
    frame.stride = static_cast<int>(rgb.bytesPerLine());
    frame.pixels.resize(
        static_cast<std::size_t>(frame.stride) * static_cast<std::size_t>(frame.height));

    for (int y = 0; y < frame.height; ++y) {
        std::memcpy(
            frame.pixels.data() + static_cast<std::size_t>(y) * frame.stride,
            rgb.constScanLine(y),
            static_cast<std::size_t>(frame.stride));
    }

    return frame;
}

} // namespace industrial_vision::infrastructure