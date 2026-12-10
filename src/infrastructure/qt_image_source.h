#pragma once

#include "application/ports.h"

#include <QString>

namespace industrial_vision::infrastructure {

// 用 Qt 的图像解码能力把托管目录里的文件还原成中立像素数据。
// 解码、格式转换都留在这里，上层只会看到 ImageFrame。
class QtImageSource final : public application::IImageSource {
public:
    QtImageSource(application::IImageRepository& imageRepository,
                  QString dataDirectory);

    std::optional<application::ImageFrame> load(
        const std::string& imageId) override;

private:
    application::IImageRepository& imageRepository_;
    QString dataDirectory_;
};

} // namespace industrial_vision::infrastructure