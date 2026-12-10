#pragma once

#include "application/ports.h"

namespace industrial_vision::infrastructure {

class SimulatedInspectionEngine final : public application::IInspectionEngine {
public:
    std::string id() const override;
    domain::InspectionResult inspect(
        const domain::Image& image,
        const application::ImageFrame& frame,
        const application::CancelToken& token) override;
};

} // namespace industrial_vision::infrastructure
