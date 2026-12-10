#pragma once

#include <atomic>
#include <stdexcept>

namespace industrial_vision::application {

// 协作式取消：工作线程在安全检查点主动查询，不做强制终止。
// 由界面线程 requestCancel，算法线程只读，因此只需一个原子标志。
class CancelToken {
public:
    void requestCancel()
    {
        cancelled_.store(true, std::memory_order_relaxed);
    }

    bool isCancelled() const
    {
        return cancelled_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> cancelled_{false};
};

// 取消不是失败：上层据此把任务记为 Cancelled，并且不生成检测结果。
class InspectionCancelled : public std::runtime_error {
public:
    InspectionCancelled()
        : std::runtime_error("Inspection was cancelled.")
    {
    }
};

} // namespace industrial_vision::application