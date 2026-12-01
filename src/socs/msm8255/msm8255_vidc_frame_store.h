#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

struct HostVideoPicture;

struct Msm8255VidcFrameLayout {
    bool     tiled         = false;
    uint32_t stride        = 0u;
    uint32_t luma_rows     = 0u;
    uint32_t chroma_rows   = 0u;
    uint32_t chroma_offset = 0u;
    uint32_t total_bytes   = 0u;
};

class Msm8255VidcFrameStore : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    static std::optional<Msm8255VidcFrameLayout> Layout(uint32_t memory_model, uint32_t width, uint32_t height,
                                                        bool field_rows);

    void Write(const HostVideoPicture& picture, const Msm8255VidcFrameLayout& layout, uint32_t luma_address);

private:
    void Place(const std::vector<uint8_t>& rows, uint32_t width, uint32_t height, uint32_t stride, uint32_t plane_rows,
               bool tiled, std::vector<uint8_t>& plane) const;

    std::vector<uint8_t> chroma_;
    std::vector<uint8_t> plane_;
};

}
