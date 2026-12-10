#pragma once

#include "application/ports.h"

namespace industrial_vision::infrastructure {

// 真正读取像素的传统算法引擎：灰度化 → Otsu 全局阈值 → 暗区连通域。
// 不依赖模型文件，结果可解释，用于验证「像素进 → 结果出」的完整链路。
class OtsuInspectionEngine final : public application::IInspectionEngine {
public:
    std::string id() const override;
    domain::InspectionResult inspect(
        const domain::Image& image,
        const application::ImageFrame& frame,
        const application::CancelToken& token) override;
};

} // namespace industrial_vision::infrastructure