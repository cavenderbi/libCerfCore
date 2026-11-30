#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cerfcore {

class MaxTouchNvm : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void                     Open(uint16_t bytes, uint16_t crc_offset);
    std::span<const uint8_t> Bytes() const { return bytes_; }
    void                     Backup(std::span<const uint8_t> config);
    uint32_t                 Checksum() const { return checksum_; }

    static uint32_t Crc24(std::span<const uint8_t> data);

private:
    void Persist() const;

    std::string          path_;
    std::vector<uint8_t> bytes_;
    uint16_t             crc_offset_ = 0u;
    uint32_t             checksum_   = 0u;
};

}
