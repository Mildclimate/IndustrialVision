#include "infrastructure/simulated_inspection_engine.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace industrial_vision::infrastructure {
namespace {

std::uint64_t stableHash(const std::string& value)
{
    std::uint64_t hash = 14695981039346656037ULL; // 初始种子
    for (const unsigned char character : value) {
        hash ^= character;
        hash *= 1099511628211ULL; // 质数
    }
    return hash;
}

} // namespace

std::string SimulatedInspectionEngine::id() const
{
    return "simulated-v1";
}

domain::InspectionResult SimulatedInspectionEngine::inspect(
    const domain::Image& image,
    const application::ImageFrame& frame,
    const application::CancelToken& token)
{
    (void)frame; // 模拟实现不读取像素，只用文件名的稳定性制造可复现结果。
    (void)token; // 计算量极小，没有可取消的检查点。
    domain::InspectionResult result;
    result.engineId = id();
    result.isSimulated = true;

    const std::uint64_t hash = stableHash(image.originalFileName);
    switch (hash % 3U) {
    case 0:
        result.conclusion = domain::InspectionConclusion::Pass;
        result.summary = "模拟结果：未生成缺陷示例。该结果不代表真实检测。";
        break;
    case 1: {
        result.conclusion = domain::InspectionConclusion::Fail;
        result.summary = "模拟结果：生成 1 个缺陷示例。该结果不代表真实检测。";

        const int width = std::max(1, std::min(image.width / 8, 48));
        const int height = std::max(1, std::min(image.height / 12, 24));
        const int maxX = std::max(0, image.width - width);
        const int maxY = std::max(0, image.height - height);

        domain::Defect defect;
        defect.id = "sim-defect-1";
        defect.type = "Scratch"; // 划痕
        defect.x = maxX == 0 ? 0 : static_cast<int>(hash % (maxX + 1U));
        defect.y = maxY == 0
            ? 0
            : static_cast<int>((hash >> 12U) % (maxY + 1U));
        defect.width = width;
        defect.height = height;
        defect.description = "合成划痕示例（图像像素坐标）";
        result.defects.push_back(std::move(defect));
        break;
    }
    default:
        result.conclusion = domain::InspectionConclusion::Unknown;
        result.summary = "模拟结果：未给出明确判定。该结果不代表真实检测。";
        break;
    }

    return result;
}

} // namespace industrial_vision::infrastructure
