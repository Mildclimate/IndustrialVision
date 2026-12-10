#include "domain/entities.h"

#include <stdexcept>

namespace industrial_vision::domain {

std::string toString(TaskStatus status)
{
    switch (status) {
    case TaskStatus::Pending:
        return "Pending";
    case TaskStatus::Running:
        return "Running";
    case TaskStatus::Completed:
        return "Completed";
    case TaskStatus::Failed:
        return "Failed";
    case TaskStatus::Cancelled:
        return "Cancelled";
    }
    throw std::invalid_argument("Unknown task status");
}

std::string toString(InspectionConclusion conclusion)
{
    switch (conclusion) {
    case InspectionConclusion::Pass:
        return "Pass";
    case InspectionConclusion::Fail:
        return "Fail";
    case InspectionConclusion::Unknown:
        return "Unknown";
    }
    throw std::invalid_argument("Unknown inspection conclusion");
}

TaskStatus taskStatusFromString(const std::string& value)
{
    if (value == "Pending") {
        return TaskStatus::Pending;
    }
    if (value == "Running") {
        return TaskStatus::Running;
    }
    if (value == "Completed") {
        return TaskStatus::Completed;
    }
    if (value == "Failed") {
        return TaskStatus::Failed;
    }
    if (value == "Cancelled") {
        return TaskStatus::Cancelled;
    }
    throw std::invalid_argument("Invalid task status: " + value);
}

InspectionConclusion conclusionFromString(const std::string& value)
{
    if (value == "Pass") {
        return InspectionConclusion::Pass;
    }
    if (value == "Fail") {
        return InspectionConclusion::Fail;
    }
    if (value == "Unknown") {
        return InspectionConclusion::Unknown;
    }
    throw std::invalid_argument("Invalid inspection conclusion: " + value);
}

} // namespace industrial_vision::domain
