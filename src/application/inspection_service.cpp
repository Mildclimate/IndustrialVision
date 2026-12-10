#include "application/inspection_service.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace industrial_vision::application {
namespace {

std::string currentTimestamp()
{
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif

    std::ostringstream stream;
    stream << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return stream.str();
}

std::string createId()
{
    static std::mt19937_64 generator(std::random_device{}());
    static std::uniform_int_distribution<std::uint64_t> distribution;

    std::ostringstream stream;
    stream << std::hex << distribution(generator) << distribution(generator);
    return stream.str();
}

} // namespace

InspectionService::InspectionService(
    IImageRepository& imageRepository,
    IInspectionRepository& inspectionRepository,
    IImageSource& imageSource,
    IInspectionEngine& inspectionEngine)
    : imageRepository_(imageRepository),
      inspectionRepository_(inspectionRepository),
      imageSource_(imageSource),
      inspectionEngine_(inspectionEngine)
{
}

domain::Image InspectionService::importImage(const std::string& sourcePath)
{
    return imageRepository_.importImage(sourcePath);
}

domain::InspectionTask InspectionService::createTask(const std::string& imageId)
{
    const auto image = imageRepository_.findImage(imageId);
    if (!image) {
        throw std::runtime_error("The selected image is no longer available.");
    }

    domain::InspectionTask task;
    task.id = createId();
    task.imageId = imageId;
    task.status = domain::TaskStatus::Pending;
    task.engineId = inspectionEngine_.id();
    task.createdAt = currentTimestamp();
    inspectionRepository_.saveTask(task);
    return task;
}

domain::InspectionTask InspectionService::startTask(const std::string& taskId)
{
    auto record = inspectionRepository_.findRecord(taskId);
    if (!record) {
        throw std::runtime_error("Inspection task was not found.");
    }
    if (record->task.status != domain::TaskStatus::Pending) {
        throw std::runtime_error("Only a pending task can be started.");
    }

    record->task.status = domain::TaskStatus::Running;
    record->task.startedAt = currentTimestamp();
    inspectionRepository_.saveTask(record->task);
    return record->task;
}

PreparedInspection InspectionService::prepareInspection(const std::string& taskId)
{
    auto record = inspectionRepository_.findRecord(taskId);
    if (!record || record->task.status != domain::TaskStatus::Running) {
        throw std::runtime_error("Only a running task can be inspected.");
    }

    const auto failPreparation = [this](domain::InspectionTask task,
                                        const std::string& message) -> PreparedInspection {
        task.status = domain::TaskStatus::Failed;
        task.finishedAt = currentTimestamp();
        task.errorMessage = message;
        inspectionRepository_.saveTask(task);
        throw std::runtime_error(message);
    };

    const auto image = imageRepository_.findImage(record->task.imageId);
    if (!image) {
        return failPreparation(record->task, "The source image record is unavailable.");
    }

    auto frame = imageSource_.load(record->task.imageId);
    if (!frame) {
        return failPreparation(record->task, "The source image could not be decoded.");
    }

    PreparedInspection prepared;
    prepared.task = record->task;
    prepared.image = *image;
    prepared.frame = std::move(*frame);
    prepared.token = std::make_shared<CancelToken>();
    registerToken(taskId, prepared.token);
    return prepared;
}

domain::InspectionResult InspectionService::runInspection(
    const PreparedInspection& prepared)
{
    // 纯计算：不读写数据库，可以在任意线程执行。
    return inspectionEngine_.inspect(prepared.image, prepared.frame, *prepared.token);
}

InspectionRunOutcome InspectionService::completePreparedInspection(
    const PreparedInspection& prepared, domain::InspectionResult result)
{
    auto record = inspectionRepository_.findRecord(prepared.task.id);
    if (!record || record->task.status != domain::TaskStatus::Running) {
        throw std::runtime_error("Only a running task can be completed.");
    }

    result.id = createId();
    result.taskId = record->task.id;
    result.engineId = inspectionEngine_.id();
    result.completedAt = currentTimestamp();
    for (std::size_t index = 0; index < result.defects.size(); ++index) {
        result.defects[index].id =
            result.id + "-defect-" + std::to_string(index + 1);
    }
    record->task.status = domain::TaskStatus::Completed;
    record->task.finishedAt = result.completedAt;
    record->task.errorMessage.clear();

    inspectionRepository_.saveCompletedInspection(record->task, result);
    unregisterToken(record->task.id);
    return {record->task, true, {}, false};
}

InspectionRunOutcome InspectionService::abortPreparedInspection(
    const PreparedInspection& prepared,
    domain::TaskStatus status,
    const std::string& message)
{
    auto record = inspectionRepository_.findRecord(prepared.task.id);
    if (!record) {
        throw std::runtime_error("Inspection task was not found.");
    }

    const bool cancelled = status == domain::TaskStatus::Cancelled;
    record->task.status = status;
    record->task.finishedAt = currentTimestamp();
    record->task.errorMessage = cancelled ? std::string{} : message;
    inspectionRepository_.saveTask(record->task);
    unregisterToken(record->task.id);

    return {record->task, false, record->task.errorMessage, cancelled};
}

InspectionRunOutcome InspectionService::completeTask(const std::string& taskId)
{
    const auto prepared = prepareInspection(taskId);

    domain::InspectionResult result;
    try {
        result = runInspection(prepared);
    } catch (const InspectionCancelled&) {
        return abortPreparedInspection(
            prepared, domain::TaskStatus::Cancelled, {});
    } catch (const std::exception& error) {
        return abortPreparedInspection(
            prepared, domain::TaskStatus::Failed, error.what());
    }

    return completePreparedInspection(prepared, std::move(result));
}

domain::InspectionTask InspectionService::cancelTask(const std::string& taskId)
{
    auto record = inspectionRepository_.findRecord(taskId);
    if (!record) {
        throw std::runtime_error("Inspection task was not found.");
    }
    if (record->task.status != domain::TaskStatus::Pending
        && record->task.status != domain::TaskStatus::Running) {
        throw std::runtime_error("Only a pending or running task can be cancelled.");
    }

    if (record->task.status == domain::TaskStatus::Running && requestCancel(taskId)) {
        // 检测正在执行：最终状态由执行方写入，避免出现两个写者。
        return record->task;
    }

    record->task.status = domain::TaskStatus::Cancelled;
    record->task.finishedAt = currentTimestamp();
    record->task.errorMessage.clear();
    inspectionRepository_.saveTask(record->task);
    return record->task;
}

bool InspectionService::requestCancel(const std::string& taskId)
{
    std::lock_guard<std::mutex> lock(tokenMutex_);
    const auto entry = runningTokens_.find(taskId);
    if (entry == runningTokens_.end()) {
        return false;
    }
    entry->second->requestCancel();
    return true;
}

void InspectionService::registerToken(
    const std::string& taskId, const std::shared_ptr<CancelToken>& token)
{
    std::lock_guard<std::mutex> lock(tokenMutex_);
    runningTokens_[taskId] = token;
}

void InspectionService::unregisterToken(const std::string& taskId)
{
    std::lock_guard<std::mutex> lock(tokenMutex_);
    runningTokens_.erase(taskId);
}

} // namespace industrial_vision::application