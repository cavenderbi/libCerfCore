#include "../intel_sa1111/sa1111_l3_codec.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>
#include "../../core/board_parts.h"
#include "philips_uda1344_part_id.h"
#include "uda1344_capture_dsp.h"
#include "uda1344_playback_dsp.h"
#include "uda1344_serial_link.h"

#include <algorithm>
#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint8_t kDeviceAddress  = 0x05u;
constexpr uint8_t kTransferMask   = 0x03u;
constexpr uint8_t kTransferData   = 0x00u;
constexpr uint8_t kTransferStatus = 0x02u;

constexpr uint8_t kSelectMask   = 0xC0u;
constexpr uint8_t kSelectVolume = 0x00u;
constexpr uint8_t kSelectTone   = 0x40u;
constexpr uint8_t kSelectMode   = 0x80u;
constexpr uint8_t kSelectPower  = 0xC0u;

constexpr uint8_t kVolumeMask    = 0x3Fu;
constexpr uint8_t kModeReserved  = 0x20u;
constexpr uint8_t kModeMute      = 0x04u;
constexpr uint8_t kPowerReserved = 0x3Cu;
constexpr uint8_t kPowerDac      = 0x01u;
constexpr uint8_t kPowerAdc      = 0x02u;

constexpr uint8_t kStatusReserved       = 0xC0u;
constexpr uint8_t kStatusDcFilter       = 0x01u;
constexpr uint8_t kStatusSystemClock256 = 0x02u;

constexpr uint8_t kPowerOnStatus = static_cast<uint8_t>(kStatusSystemClock256 << 4);

class PhilipsUda1344 : public Sa1111L3Codec {
public:
    using Sa1111L3Codec::Sa1111L3Codec;

    bool ShouldRegister() override { return emu_.Get<BoardParts>().Has(PartId::PhilipsUda1344); }

    void OnReady() override {
        PowerOn();
        emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind kind) {
            if (kind == ResetLineKind::Rtc) PowerOn();
        });
    }

    void L3Transfer(uint8_t address, uint8_t data) override {
        if ((address >> 2) != kDeviceAddress) return;
        switch (address & kTransferMask) {
            case kTransferData:   WriteData(data);   return;
            case kTransferStatus: WriteStatus(data); return;
            default:
                emu_.Get<Fatal>().Die("PhilipsUda1344: L3 address 0x%02X selects transfer type %u, data 0x%02X",
                                      address, address & kTransferMask, data);
        }
    }

    void SystemClockChanged(bool running) override {
        if (running && (power_ & kPowerAdc) != 0u) capture_.PowerUp(DcFilterOn());
    }

    void RenderPlayback(int16_t* samples, uint32_t frames, Sa1111SerialFormat format) override {
        if ((power_ & kPowerDac) == 0u) {
            std::fill(samples, samples + frames * 2u, int16_t{0});
            return;
        }
        link_.ToCodec(samples, frames, format);
        playback_.Process(samples, frames);
    }

    bool ApplyCapture(int16_t* samples, uint32_t frames, Sa1111SerialFormat format) override {
        const bool delivered = capture_.Process(samples, frames);
        link_.FromCodec(samples, frames, format);
        return delivered;
    }

    void SaveState(StateWriter& w) const override {
        w.Write<uint8_t>("uda1344_status", status_);
        w.Write<uint8_t>("uda1344_volume", dac_.volume);
        w.Write<uint8_t>("uda1344_bass", dac_.bass);
        w.Write<uint8_t>("uda1344_treble", dac_.treble);
        w.Write<uint8_t>("uda1344_emphasis", dac_.emphasis);
        w.Write<uint8_t>("uda1344_filter_mode", dac_.mode);
        w.Write<uint8_t>("uda1344_mute", dac_.mute ? 1u : 0u);
        w.Write<uint8_t>("uda1344_power", power_);
        capture_.Save(w);
    }

    void RestoreState(StateReader& r) override {
        uint8_t mute = 0u;
        r.Read("uda1344_status", status_);
        r.Read("uda1344_volume", dac_.volume);
        r.Read("uda1344_bass", dac_.bass);
        r.Read("uda1344_treble", dac_.treble);
        r.Read("uda1344_emphasis", dac_.emphasis);
        r.Read("uda1344_filter_mode", dac_.mode);
        r.Read("uda1344_mute", mute);
        r.Read("uda1344_power", power_);
        capture_.Restore(r);
        dac_.mute = mute != 0u;
        ApplyStatus();
        playback_.Configure(dac_);
        playback_.Reset();
    }

private:
    bool DcFilterOn() const { return (status_ & kStatusDcFilter) != 0u; }

    void PowerOn() {
        status_ = kPowerOnStatus;
        dac_    = Uda1344DacSettings{};
        power_  = 0u;
        capture_.PowerDown();
        ApplyStatus();
        playback_.Configure(dac_);
        playback_.Reset();
    }

    void WriteData(uint8_t data) {
        switch (data & kSelectMask) {
            case kSelectVolume:
                dac_.volume = data & kVolumeMask;
                LOG(Periph, "[UDA1344] volume code %u\n", dac_.volume);
                break;
            case kSelectTone:
                dac_.bass   = static_cast<uint8_t>((data >> 2) & 0x0Fu);
                dac_.treble = static_cast<uint8_t>(data & 0x03u);
                LOG(Periph, "[UDA1344] bass boost %u treble %u\n", dac_.bass, dac_.treble);
                break;
            case kSelectMode:
                if ((data & kModeReserved) != 0u) emu_.Get<Fatal>().Die("PhilipsUda1344: mode byte 0x%02X", data);
                dac_.emphasis = static_cast<uint8_t>((data >> 3) & 0x03u);
                dac_.mute     = (data & kModeMute) != 0u;
                dac_.mode     = static_cast<uint8_t>(data & 0x03u);
                LOG(Periph, "[UDA1344] de-emphasis %u, mute %u, filter mode %u\n", dac_.emphasis, dac_.mute ? 1u : 0u,
                    dac_.mode);
                break;
            case kSelectPower:
                WritePower(data);
                return;
        }
        playback_.Configure(dac_);
    }

    void WritePower(uint8_t data) {
        if ((data & kPowerReserved) != 0u) emu_.Get<Fatal>().Die("PhilipsUda1344: power control byte 0x%02X", data);
        const uint8_t old = power_;
        power_ = static_cast<uint8_t>(data & (kPowerDac | kPowerAdc));
        if ((power_ & ~old & kPowerDac) != 0u) playback_.Reset();
        if ((power_ & ~old & kPowerAdc) != 0u) capture_.PowerUp(DcFilterOn());
        if ((old & ~power_ & kPowerAdc) != 0u) capture_.PowerDown();
        LOG(Periph, "[UDA1344] ADC %s, DAC %s\n", (power_ & kPowerAdc) != 0u ? "on" : "off",
            (power_ & kPowerDac) != 0u ? "on" : "off");
    }

    void WriteStatus(uint8_t data) {
        const uint8_t clock = static_cast<uint8_t>((data >> 4) & 0x03u);
        if ((data & kStatusReserved) != 0u || clock != kStatusSystemClock256)
            emu_.Get<Fatal>().Die("PhilipsUda1344: status byte 0x%02X (system clock setting %u on a 256fs SYS_CLK)",
                                  data, clock);
        status_ = data;
        ApplyStatus();
        LOG(Periph, "[UDA1344] status 0x%02X\n", status_);
    }

    void ApplyStatus() {
        capture_.SetDcFilter(DcFilterOn());
        link_.SetCodecFormat(static_cast<uint8_t>((status_ >> 1) & 0x07u));
    }

    uint8_t            status_ = kPowerOnStatus;
    Uda1344DacSettings dac_;
    uint8_t            power_ = 0u;
    Uda1344PlaybackDsp playback_;
    Uda1344CaptureDsp  capture_;
    Uda1344SerialLink  link_;
};

}

REGISTER_SERVICE_AS(PhilipsUda1344, Sa1111L3Codec);

}
