#pragma once

#include "msm8255_adsp_image.h"

#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <functional>
#include <utility>

namespace cerfcore {

class StateReader;
class StateWriter;

inline constexpr uint32_t kMsm8255AdspUnityVolume = 0x2000u;
inline constexpr uint32_t kMsm8255AdspRouteFtrt   = 1u;
inline constexpr uint32_t kMsm8255AdspRouteRt     = 2u;

struct Msm8255AdspStream {
    bool     enabled         = false;
    uint32_t type            = 0;
    uint32_t routing         = 0;
    bool     configured      = false;
    uint32_t params_length   = 0;
    std::array<uint32_t, kMsm8255AdspMaxCommandWords> params{};
    bool     paused          = false;
    uint32_t avsync_interval = 0;
    uint64_t samples         = 0;
    uint64_t bytes           = 0;
};

struct Msm8255AdspGain {
    uint32_t volume = kMsm8255AdspUnityVolume;
    int32_t  pan    = 0;
};

class Msm8255AdspStreams : public Service {
public:
    using Service::Service;

    static constexpr uint32_t kCount = static_cast<uint32_t>(kMsm8255AdspAudPlayModules.size());

    bool ShouldRegister() override;

    const Msm8255AdspStream& Stream(uint32_t index) const { return streams_[index]; }

    void SetDecoder(uint32_t index, bool enabled, uint32_t type);
    void SetRouting(uint32_t index, uint32_t routing);
    void SetParams(uint32_t index, const uint32_t* words, uint32_t length);
    void SetPaused(uint32_t index, bool paused);
    void Flush(uint32_t index);
    void SetAvsync(uint32_t index, uint32_t interval, uint64_t samples, uint64_t bytes);
    void AddPlayed(uint32_t index, uint64_t samples, uint64_t bytes);
    void SetGain(uint32_t index, uint32_t volume, int32_t pan);
    void SetDeviceGain(uint32_t volume, int32_t pan);
    const Msm8255AdspGain& Gain(uint32_t index) const { return gains_[index]; }
    const Msm8255AdspGain& DeviceGain() const { return device_gain_; }
    void Reset();

    void RegisterChangeListener(std::function<void(uint32_t)> fn) { changed_.Add(std::move(fn)); }
    void RegisterFlushListener(std::function<void(uint32_t)> fn) { flushed_.Add(std::move(fn)); }

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    std::array<Msm8255AdspStream, kCount> streams_{};
    std::array<Msm8255AdspGain, kCount>   gains_{};
    Msm8255AdspGain                       device_gain_{};
    CallbackList<uint32_t>                changed_;
    CallbackList<uint32_t>                flushed_;
};

}
