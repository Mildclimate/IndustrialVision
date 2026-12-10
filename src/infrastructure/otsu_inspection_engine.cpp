#include "infrastructure/otsu_inspection_engine.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace industrial_vision::infrastructure {
namespace {

// 安全检查点：只在行/像素块的边界轮询，避免影响内层循环效率。
void throwIfCancelled(const application::CancelToken& token)
{
    if (token.isCancelled()) {
        throw application::InspectionCancelled{};
    }
}

std::vector<std::uint8_t> toGray(const application::ImageFrame& frame,
                                 const application::CancelToken& token)
{
    std::vector<std::uint8_t> gray(
        static_cast<std::size_t>(frame.width) * static_cast<std::size_t>(frame.height));

    for (int y = 0; y < frame.height; ++y) {
        if (y % 32 == 0) {
            throwIfCancelled(token);
        }
        const std::uint8_t* row =
            frame.pixels.data() + static_cast<std::size_t>(y) * frame.stride;
        for (int x = 0; x < frame.width; ++x) {
            std::uint8_t value = 0;
            if (frame.channels == 1) {
                value = row[x];
            } else {
                const std::uint8_t* pixel =
                    row + static_cast<std::size_t>(x) * frame.channels;
                // BT.601 亮度公式的整数近似
                value = static_cast<std::uint8_t>(
                    (77U * pixel[0] + 150U * pixel[1] + 29U * pixel[2]) >> 8U);
            }
            gray[static_cast<std::size_t>(y) * frame.width + x] = value;
        }
    }
    return gray;
}

// 返回把像素分成「暗」与「亮」两类的最优阈值；图像灰度过于单一时返回 -1。
int otsuThreshold(const std::vector<std::uint8_t>& gray)
{
    int histogram[256] = {0};
    for (const std::uint8_t value : gray) {
        ++histogram[value];
    }

    const double total = static_cast<double>(gray.size());
    double sumAll = 0.0;
    for (int value = 0; value < 256; ++value) {
        sumAll += static_cast<double>(value) * histogram[value];
    }

    double weightDark = 0.0;
    double sumDark = 0.0;
    double bestVariance = 0.0;
    int bestThreshold = -1;

    for (int value = 0; value < 256; ++value) {
        weightDark += histogram[value];
        if (weightDark == 0.0) {
            continue;
        }
        const double weightBright = total - weightDark;
        if (weightBright == 0.0) {
            break;
        }

        sumDark += static_cast<double>(value) * histogram[value];
        const double meanDark = sumDark / weightDark;
        const double meanBright = (sumAll - sumDark) / weightBright;
        const double delta = meanDark - meanBright;
        const double variance = weightDark * weightBright * delta * delta;
        if (variance > bestVariance) {
            bestVariance = variance;
            bestThreshold = value;
        }
    }

    return bestVariance > 0.0 ? bestThreshold : -1;
}

struct Blob {
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
    int area = 0;
};

// 四邻域连通域标记：把暗区聚成块，并按面积过滤掉噪点。
std::vector<Blob> findDarkBlobs(const std::vector<std::uint8_t>& gray,
                                int width,
                                int height,
                                int threshold,
                                int minArea,
                                const application::CancelToken& token)
{
    const std::size_t total = gray.size();
    std::vector<bool> visited(total, false);
    std::vector<Blob> blobs;
    std::vector<std::size_t> stack;

    for (std::size_t start = 0; start < total; ++start) {
        if (visited[start] || gray[start] > threshold) {
            continue;
        }

        throwIfCancelled(token);

        Blob blob;
        blob.minX = blob.maxX = static_cast<int>(start % static_cast<std::size_t>(width));
        blob.minY = blob.maxY = static_cast<int>(start / static_cast<std::size_t>(width));

        visited[start] = true;
        stack.push_back(start);
        int popped = 0;
        while (!stack.empty()) {
            if ((++popped & 0xFFFF) == 0) {
                throwIfCancelled(token);
            }
            const std::size_t index = stack.back();
            stack.pop_back();

            const int x = static_cast<int>(index % static_cast<std::size_t>(width));
            const int y = static_cast<int>(index / static_cast<std::size_t>(width));
            ++blob.area;
            blob.minX = std::min(blob.minX, x);
            blob.maxX = std::max(blob.maxX, x);
            blob.minY = std::min(blob.minY, y);
            blob.maxY = std::max(blob.maxY, y);

            const int neighbours[4][2] = {
                {x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}};
            for (const auto& neighbour : neighbours) {
                if (neighbour[0] < 0 || neighbour[0] >= width
                    || neighbour[1] < 0 || neighbour[1] >= height) {
                    continue;
                }
                const std::size_t next =
                    static_cast<std::size_t>(neighbour[1]) * static_cast<std::size_t>(width)
                    + static_cast<std::size_t>(neighbour[0]);
                if (visited[next] || gray[next] > threshold) {
                    continue;
                }
                visited[next] = true;
                stack.push_back(next);
            }
        }

        if (blob.area >= minArea) {
            blobs.push_back(blob);
        }
    }

    return blobs;
}

} // namespace

std::string OtsuInspectionEngine::id() const
{
    return "otsu-dark-region-v1";
}

domain::InspectionResult OtsuInspectionEngine::inspect(
    const domain::Image& image,
    const application::ImageFrame& frame,
    const application::CancelToken& token)
{
    (void)image; // 身份信息由 Application 层补齐，这里只处理像素。
    if (frame.empty()) {
        throw std::runtime_error("The inspection frame is empty.");
    }

    domain::InspectionResult result;
    result.engineId = id();
    result.isSimulated = false;

    const auto gray = toGray(frame, token);
    const int threshold = otsuThreshold(gray); // 临界点
    // 整张图灰度几乎均匀
    if (threshold < 0) {
        // 可能是全黑的图 镜头问题 光源坏了等 也会走这个分支 之后处理
        result.conclusion = domain::InspectionConclusion::Pass;
        result.summary = "图像灰度分布单一，未形成可判定区域。";
        return result;
    }
    // 小于总面积千分之零点五的区域，认为是噪点，不处理
    // 2000 24 单纯是经验值 调参调出来的
    // !: width * height 为Int乘法 有溢出风险 2 ** 31
    const int minArea = std::max(24, (frame.width * frame.height) / 2000);
    // 一维存储 + 宽高 = 二维语义
    // 四邻域连通域标记：把暗区聚成块，并按面积过滤掉噪点。area < minArea 不处理
    auto blobs = findDarkBlobs(
        gray, frame.width, frame.height, threshold, minArea, token);
    
    // 按照面积降序 由大到小
    std::sort(blobs.begin(), blobs.end(), [](const Blob& left, const Blob& right) {
        return left.area > right.area;
    });
    // 截断top6
    if (blobs.size() > 6) {
        blobs.resize(6);
    }

    for (const Blob& blob : blobs) {
        domain::Defect defect;
        defect.type = "DarkRegion";
        defect.x = blob.minX;
        defect.y = blob.minY;
        defect.width = blob.maxX - blob.minX + 1;
        defect.height = blob.maxY - blob.minY + 1;
        defect.description = "暗区连通域，面积 " + std::to_string(blob.area)
            + " 像素（Otsu 阈值 " + std::to_string(threshold) + "）";
        result.defects.push_back(std::move(defect));
    }

    if (result.defects.empty()) {
        result.conclusion = domain::InspectionConclusion::Pass;
        result.summary =
            "未检出超过最小面积的暗区（Otsu 阈值 " + std::to_string(threshold) + "）。";
    } else {
        result.conclusion = domain::InspectionConclusion::Fail;
        result.summary = "基于灰度阈值检出 " + std::to_string(result.defects.size())
            + " 个暗区，未使用模型推理。";
    }

    return result;
}

} // namespace industrial_vision::infrastructure