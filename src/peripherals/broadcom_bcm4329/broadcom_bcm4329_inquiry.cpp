#include "broadcom_bcm4329_inquiry.h"

#include "../../core/board_parts.h"
#include "broadcom_bcm4329_bluetooth_part_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/hibernation.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr uint8_t kStatusSuccess           = 0x00u;
constexpr uint8_t kStatusCommandDisallowed = 0x0Cu;
constexpr uint8_t kStatusInvalidParameters = 0x12u;

constexpr uint32_t kLapFirst        = 0x9E8B00u;
constexpr uint32_t kLapLast         = 0x9E8B3Fu;
constexpr uint8_t  kLengthFirst     = 0x01u;
constexpr uint8_t  kLengthLast      = 0x30u;
constexpr int64_t  kLengthUnitNs    = 1280000000;
constexpr size_t   kLengthParameter = 3u;

}

REGISTER_SERVICE(BroadcomBcm4329Inquiry);

bool BroadcomBcm4329Inquiry::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Bluetooth);
}

void BroadcomBcm4329Inquiry::OnReady() {
    done_ = &emu_.Get<ExternalDeviceClock>().AddTimer([this] { Complete(); });
    emu_.Get<Hibernation>().RegisterPostRestoreListener([this] { emu_.Get<ExternalDeviceClock>().ResumeTimer(*done_); });
}

void BroadcomBcm4329Inquiry::SetCompleteListener(std::function<void()> listener) {
    on_complete_ = std::move(listener);
}

uint8_t BroadcomBcm4329Inquiry::Start(const uint8_t* params) {
    if (active_) return kStatusCommandDisallowed;
    const uint32_t lap    = cerf::le::U24(params);
    const uint8_t  length = params[kLengthParameter];
    if (lap < kLapFirst || lap > kLapLast || length < kLengthFirst || length > kLengthLast) {
        return kStatusInvalidParameters;
    }
    active_ = true;
    emu_.Get<ExternalDeviceClock>().Arm(*done_, static_cast<int64_t>(length) * kLengthUnitNs);
    LOG(Periph, "broadcom bcm4329: inquiry of length %u on lap 0x%06X, %u responses\n", length, lap,
        params[kLengthParameter + 1u]);
    return kStatusSuccess;
}

uint8_t BroadcomBcm4329Inquiry::Cancel() {
    LOG(Periph, "broadcom bcm4329: inquiry cancel, %s\n", active_ ? "inquiry stopped" : "no inquiry");
    if (!active_) return kStatusCommandDisallowed;
    Stop();
    return kStatusSuccess;
}

void BroadcomBcm4329Inquiry::Stop() {
    active_ = false;
    emu_.Get<ExternalDeviceClock>().Disarm(*done_);
}

void BroadcomBcm4329Inquiry::Complete() {
    active_ = false;
    LOG(Periph, "broadcom bcm4329: inquiry complete with no responses\n");
    on_complete_();
}

void BroadcomBcm4329Inquiry::SaveState(StateWriter& w) {
    w.Write<uint8_t>("bcm4329_inquiry_active", active_ ? 1u : 0u);
    emu_.Get<ExternalDeviceClock>().SaveTimer(*done_, w, "bcm4329_inquiry_");
}

void BroadcomBcm4329Inquiry::RestoreState(StateReader& r) {
    uint8_t active = 0u;
    r.Read("bcm4329_inquiry_active", active);
    active_ = active != 0u;
    emu_.Get<ExternalDeviceClock>().RestoreTimer(*done_, r, "bcm4329_inquiry_");
}

}
