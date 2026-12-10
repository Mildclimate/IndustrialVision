#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace industrial_vision::domain {

// 任务的状态
enum class TaskStatus {
    Pending,
    Running,
    Completed,
    Failed,
    Cancelled
};

// 检测结论
enum class InspectionConclusion {
    Pass,
    Fail,
    Unknown
};

struct Image {
    std::string id;
    std::string relativePath;
    std::string originalFileName;
    std::string format;
    int width = 0;
    int height = 0;
    std::int64_t fileSize = 0;
    std::string importedAt;
};

struct InspectionTask {
    std::string id;
    std::string imageId;
    TaskStatus status = TaskStatus::Pending;
    std::string engineId;
    std::string createdAt;
    std::string startedAt;
    std::string finishedAt;
    std::string errorMessage;
};

// 缺陷
struct Defect {
    std::string id;
    std::string type;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::string description;
};

struct InspectionResult {
    std::string id;
    std::string taskId;
    InspectionConclusion conclusion = InspectionConclusion::Unknown;
    std::string engineId;
    bool isSimulated = false;
    std::string completedAt;
    std::string summary;
    std::vector<Defect> defects;
};

struct InspectionRecord {
    InspectionTask task;
    std::optional<InspectionResult> result;
};

std::string toString(TaskStatus status);
std::string toString(InspectionConclusion conclusion);
TaskStatus taskStatusFromString(const std::string& value);
InspectionConclusion conclusionFromString(const std::string& value);

} // namespace industrial_vision::domain
