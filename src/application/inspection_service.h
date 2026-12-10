#pragma once

#include "application/ports.h"

#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace industrial_vision::application {

struct InspectionRunOutcome {
    domain::InspectionTask task;
    bool succeeded = false;
    std::string errorMessage;
    bool cancelled = false;
};

// 一次检测中与线程无关的部分：数据库读取与像素解码已在调用线程完成。
// 因此 runInspection 是纯计算，可以安全地放到后台线程执行。
struct PreparedInspection {
    domain::InspectionTask task;
    domain::Image image;
    ImageFrame frame;
    std::shared_ptr<CancelToken> token;
};

class InspectionService {
public:
    InspectionService(
        IImageRepository& imageRepository,
        IInspectionRepository& inspectionRepository,
        IImageSource& imageSource,
        IInspectionEngine& inspectionEngine);

    domain::Image importImage(const std::string& sourcePath);
    domain::InspectionTask createTask(const std::string& imageId);
    domain::InspectionTask startTask(const std::string& taskId);
    // Pending 任务直接落库为 Cancelled；Running 任务只发出取消请求，
    // 由执行方写入最终状态，保证同一任务只有一个写者。
    domain::InspectionTask cancelTask(const std::string& taskId);

    // 同步完成：准备 + 计算 + 落库，供测试和非界面调用方使用。
    InspectionRunOutcome completeTask(const std::string& taskId);

    // 分阶段接口：把纯计算交给后台线程，数据库始终留在调用线程。
    // 准备失败（状态不符、图片缺失、解码失败）会把任务置为 Failed 并抛出异常。
    PreparedInspection prepareInspection(const std::string& taskId);
    domain::InspectionResult runInspection(const PreparedInspection& prepared);
    InspectionRunOutcome completePreparedInspection(
        const PreparedInspection& prepared, domain::InspectionResult result);
    InspectionRunOutcome abortPreparedInspection(
        const PreparedInspection& prepared,
        domain::TaskStatus status,
        const std::string& message);

private:
    bool requestCancel(const std::string& taskId);
    void registerToken(const std::string& taskId,
                       const std::shared_ptr<CancelToken>& token);
    void unregisterToken(const std::string& taskId);

    IImageRepository& imageRepository_;
    IInspectionRepository& inspectionRepository_;
    IImageSource& imageSource_;
    IInspectionEngine& inspectionEngine_;

    std::mutex tokenMutex_;
    std::map<std::string, std::shared_ptr<CancelToken>> runningTokens_;
};

} // namespace industrial_vision::application