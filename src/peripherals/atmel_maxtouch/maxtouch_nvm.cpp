#include "maxtouch_nvm.h"

#include "maxtouch_factory_nvm.h"
#include "maxtouch_wiring.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/cerf_paths.h>
#include <cerfcore/core/device_config.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/host_file_bytes.h>
#include <cerfcore/core/log.h>
#include <cerfcore/platform/host_file.h>

#include <algorithm>
#include <string_view>

namespace cerfcore {

namespace {

constexpr uint32_t kCrcPoly  = 0x80001Bu;
constexpr uint32_t kCrcCarry = 0x1000000u;
constexpr uint32_t kCrcMask  = 0xFFFFFFu;

uint32_t Crc24Step(uint32_t crc, uint16_t pair) {
    uint32_t result = (crc << 1u) ^ pair;
    if ((result & kCrcCarry) != 0u) result ^= kCrcPoly;
    return result;
}

}

bool MaxTouchNvm::ShouldRegister() { return emu_.TryGet<MaxTouchWiring>() != nullptr; }

void MaxTouchNvm::Open(uint16_t bytes, uint16_t crc_offset) {
    crc_offset_             = crc_offset;
    const DeviceConfig& cfg = emu_.Get<DeviceConfig>();
    path_                   = ResolveDeviceFile(cfg.device_name, cfg.storage_touch_controller);
    bytes_.assign(bytes, 0u);
    if (!HostFileNonEmpty(path_)) {
        const std::span<const uint8_t> image = emu_.Get<MaxTouchFactoryNvm>().Bytes();
        std::copy_n(image.begin(), bytes_.size(), bytes_.begin());
        LOG(Boot, "touch controller: storage.touch_controller %s is absent, the NVM holds the factory configuration\n",
            path_.c_str());
    } else {
        std::vector<uint8_t> file;
        if (!TryReadHostFileBytes(path_, file)) {
            emu_.Get<Fatal>().UserError("storage.touch_controller %s cannot be read", path_.c_str());
        }
        if (file.size() != bytes) {
            emu_.Get<Fatal>().UserError("storage.touch_controller %s is %zu bytes, not %u",
                                        path_.c_str(), file.size(), bytes);
        }
        std::copy(file.begin(), file.end(), bytes_.begin());
        LOG(Boot, "touch controller: using storage.touch_controller %s\n", path_.c_str());
    }
    checksum_ = Crc24(std::span<const uint8_t>(bytes_).subspan(crc_offset_));
}

void MaxTouchNvm::Backup(std::span<const uint8_t> config) {
    std::copy(config.begin(), config.end(), bytes_.begin());
    checksum_ = Crc24(std::span<const uint8_t>(bytes_).subspan(crc_offset_));
    Persist();
}

uint32_t MaxTouchNvm::Crc24(std::span<const uint8_t> data) {
    uint32_t crc = 0u;
    size_t   i   = 0u;
    for (; i + 1u < data.size(); i += 2u) crc = Crc24Step(crc, cerf::le::U16(data.data() + i));
    if (i < data.size()) crc = Crc24Step(crc, data[i]);
    return crc & kCrcMask;
}

void MaxTouchNvm::Persist() const {
    uint32_t               error = 0;
    const std::string_view view(reinterpret_cast<const char*>(bytes_.data()), bytes_.size());
    if (!host_platform::ReplaceHostFileContents(path_, view, true, error)) {
        emu_.Get<Fatal>().UserError("storage.touch_controller %s cannot be written (error %u)",
                                    path_.c_str(), error);
    }
}

REGISTER_SERVICE(MaxTouchNvm);

}
