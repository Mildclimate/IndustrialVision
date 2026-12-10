#pragma once

#include "application/cancel_token.h"
#include "application/image_frame.h"
#include "domain/entities.h"

#include <optional>
#include <string>
#include <vector>

namespace industrial_vision::application {

class IImageRepository {
public:
    virtual ~IImageRepository() = default;

    virtual domain::Image importImage(const std::string& sourcePath) = 0;
    virtual std::optional<domain::Image> findImage(const std::string& imageId) = 0;
    virtual std::vector<domain::Image> listImages() = 0;
};

class IInspectionRepository {
public:
    virtual ~IInspectionRepository() = default;

    virtual void saveTask(const domain::InspectionTask& task) = 0;
    virtual void saveCompletedInspection(
        const domain::InspectionTask& task,
        const domain::InspectionResult& result) = 0;
    virtual std::optional<domain::InspectionRecord> findRecord(
        const std::string& taskId) = 0;
    virtual std::vector<domain::InspectionRecord> listRecords() = 0;
};

// 按图像标识取得可用于计算的像素数据。解码属于基础设施职责，
// 上层拿到的是中立的 ImageFrame，不接触 Qt 或厂商图像类型。
class IImageSource {
public:
    virtual ~IImageSource() = default;

    virtual std::optional<ImageFrame> load(const std::string& imageId) = 0;
};

class IInspectionEngine {
public:
    virtual ~IInspectionEngine() = default;

    virtual std::string id() const = 0;
    // image 提供身份与元数据，frame 提供像素。不读像素的实现可以忽略 frame。
    // 实现必须在安全检查点轮询 token，被取消时抛出 InspectionCancelled。
    virtual domain::InspectionResult inspect(
        const domain::Image& image,
        const ImageFrame& frame,
        const CancelToken& token) = 0;
};

} // namespace industrial_vision::application
