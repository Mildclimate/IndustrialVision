#pragma once

#include <cstdint>
#include <vector>

namespace industrial_vision::application {

// 中立的像素表示：不依赖 Qt、OpenCV 或任何厂商 SDK 的类型。
// 算法只依赖这份数据，测试可以直接在内存里构造，不需要文件或数据库。
struct ImageFrame {
    int width = 0;
    int height = 0;
    int channels = 0; // 当前实现固定为 3（RGB888）
    // 每行字节数。可能大于 width * channels，例如 Qt 的 RGB888 会按 4 字节对齐。
    int stride = 0;
    std::vector<std::uint8_t> pixels;

    bool empty() const
    {
        return pixels.empty() || width <= 0 || height <= 0 || channels <= 0;
    }
};

} // namespace industrial_vision::application