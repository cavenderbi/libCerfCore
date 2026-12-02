#pragma once

#include <cerfcore/core/service.h>
#include "../../execution/guest_cycle_clock.h"
#include "../../host/paced_wave_out.h"
#include "sa1111_l3_codec.h"

#include <cstdint>
#include <deque>
#include <vector>

namespace cerfcore {

class Sa1111AudioSwitch;
class Sa1111SacTxStream;

class Sa1111SacHostOutput : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;
    void OnShutdown() override;

    void SetRate(uint64_t fs_num, uint64_t fs_den);
    void Begin();
    void End();
    void Queue(uint64_t now, uint64_t first_word, const uint8_t* data, uint32_t bytes);
    void CatchUp(uint64_t now);
    void Drop();
    void SetSerialFormat(Sa1111SerialFormat format);

private:
    void Render(uint64_t words);
    void ArmRender(uint64_t now);
    void SpeakerChanged();

    PacedWaveOut           out_;
    Sa1111AudioSwitch*     switch_ = nullptr;
    Sa1111L3Codec*         codec_  = nullptr;
    Sa1111SacTxStream*     stream_ = nullptr;
    GuestCycleClock*       clock_  = nullptr;
    GuestCycleClock::Event* render_ev_ = nullptr;
    std::deque<uint32_t>   pending_;
    uint64_t               pending_first_ = 0;
    std::vector<int16_t>   samples_;
    std::vector<uint8_t>   staging_;
    uint32_t               rate_       = 0;
    Sa1111SerialFormat     format_     = Sa1111SerialFormat::I2s;
    bool                   active_     = false;
    bool                   speaker_on_ = false;
};

}
