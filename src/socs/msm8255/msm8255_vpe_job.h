#pragma once

#include "../../lcd/plane_fetch.h"
#include "../../lcd/plane_sample.h"

#include <cerfcore/core/service.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace cerfcore {

using Msm8255VpeRegisterRead = std::function<uint32_t(uint32_t offset)>;

class Msm8255VpeJob : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Run(const Msm8255VpeRegisterRead& reg);

private:
    PlaneLayout Layout(uint32_t format, uint32_t unpack, uint32_t chroma, const char* unit);
    uint32_t FieldPattern(uint32_t format, uint32_t pattern, const char* unit);
    void Fetch(const Msm8255VpeRegisterRead& reg, uint32_t op);
    void Scale(const Msm8255VpeRegisterRead& reg, uint32_t op, uint32_t dst_w, uint32_t dst_h);
    void Transform(uint32_t op, uint32_t out_w, uint32_t out_h);
    void Blend(const Msm8255VpeRegisterRead& reg, uint32_t op, uint32_t out_w, uint32_t out_h);
    void Pack(const Msm8255VpeRegisterRead& reg, uint32_t op, uint32_t out_w, uint32_t out_h);

    PlaneFetch::Scratch      scratch_;
    std::vector<PlaneSample> source_;
    std::vector<PlaneSample> columns_;
    std::vector<PlaneSample> scaled_;
    std::vector<PlaneSample> frame_;
    std::vector<PlaneSample> background_;
    uint32_t                 src_w_ = 0u;
    uint32_t                 src_h_ = 0u;
};

}
