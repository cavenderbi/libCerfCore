#include "msm8255_adsp_streams.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

REGISTER_SERVICE(Msm8255AdspStreams);

bool Msm8255AdspStreams::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

void Msm8255AdspStreams::SetDecoder(uint32_t index, bool enabled, uint32_t type) {
    streams_[index]         = Msm8255AdspStream{};
    streams_[index].enabled = enabled;
    streams_[index].type    = enabled ? type : 0u;
    changed_.Call(index);
}

void Msm8255AdspStreams::SetRouting(uint32_t index, uint32_t routing) { streams_[index].routing = routing; }

void Msm8255AdspStreams::SetParams(uint32_t index, const uint32_t* words, uint32_t length) {
    Msm8255AdspStream& s = streams_[index];
    s.configured    = true;
    s.params_length = length;
    s.params.fill(0u);
    std::copy_n(words, length, s.params.begin());
    changed_.Call(index);
}

void Msm8255AdspStreams::SetPaused(uint32_t index, bool paused) {
    streams_[index].paused = paused;
    changed_.Call(index);
}

void Msm8255AdspStreams::Flush(uint32_t index) { flushed_.Call(index); }

void Msm8255AdspStreams::SetAvsync(uint32_t index, uint32_t interval, uint64_t samples, uint64_t bytes) {
    Msm8255AdspStream& s = streams_[index];
    s.avsync_interval = interval;
    s.samples         = samples;
    s.bytes           = bytes;
}

void Msm8255AdspStreams::AddPlayed(uint32_t index, uint64_t samples, uint64_t bytes) {
    streams_[index].samples += samples;
    streams_[index].bytes += bytes;
}

void Msm8255AdspStreams::SetGain(uint32_t index, uint32_t volume, int32_t pan) {
    gains_[index] = Msm8255AdspGain{volume, pan};
}

void Msm8255AdspStreams::SetDeviceGain(uint32_t volume, int32_t pan) { device_gain_ = Msm8255AdspGain{volume, pan}; }

void Msm8255AdspStreams::Reset() {
    gains_.fill(Msm8255AdspGain{});
    device_gain_ = Msm8255AdspGain{};
    for (uint32_t i = 0; i < kCount; ++i) {
        streams_[i] = Msm8255AdspStream{};
        changed_.Call(i);
    }
}

void Msm8255AdspStreams::SaveState(StateWriter& w) const {
    for (const Msm8255AdspStream& s : streams_) {
        w.Write<uint32_t>("audpp_dec_enabled", s.enabled ? 1u : 0u);
        w.Write<uint32_t>("audpp_dec_type", s.type);
        w.Write<uint32_t>("audpp_dec_routing", s.routing);
        w.Write<uint32_t>("audpp_dec_configured", s.configured ? 1u : 0u);
        w.Write<uint32_t>("audpp_dec_params_length", s.params_length);
        w.WriteBytes("audpp_dec_params", s.params.data(), s.params.size() * sizeof(uint32_t));
        w.Write<uint32_t>("audpp_dec_paused", s.paused ? 1u : 0u);
        w.Write<uint32_t>("audpp_dec_avsync_interval", s.avsync_interval);
        w.Write<uint64_t>("audpp_dec_samples", s.samples);
        w.Write<uint64_t>("audpp_dec_bytes", s.bytes);
    }
    for (const Msm8255AdspGain& g : gains_) {
        w.Write<uint32_t>("audpp_popp_volume", g.volume);
        w.Write<int32_t>("audpp_popp_pan", g.pan);
    }
    w.Write<uint32_t>("audpp_copp_volume", device_gain_.volume);
    w.Write<int32_t>("audpp_copp_pan", device_gain_.pan);
}

void Msm8255AdspStreams::RestoreState(StateReader& r) {
    for (Msm8255AdspStream& s : streams_) {
        uint32_t enabled    = 0;
        uint32_t configured = 0;
        uint32_t paused     = 0;
        r.Read("audpp_dec_enabled", enabled);
        r.Read("audpp_dec_type", s.type);
        r.Read("audpp_dec_routing", s.routing);
        r.Read("audpp_dec_configured", configured);
        r.Read("audpp_dec_params_length", s.params_length);
        r.ReadBytes("audpp_dec_params", s.params.data(), s.params.size() * sizeof(uint32_t));
        r.Read("audpp_dec_paused", paused);
        r.Read("audpp_dec_avsync_interval", s.avsync_interval);
        r.Read("audpp_dec_samples", s.samples);
        r.Read("audpp_dec_bytes", s.bytes);
        s.enabled    = enabled != 0u;
        s.configured = configured != 0u;
        s.paused     = paused != 0u;
    }
    for (Msm8255AdspGain& g : gains_) {
        r.Read("audpp_popp_volume", g.volume);
        r.Read("audpp_popp_pan", g.pan);
    }
    r.Read("audpp_copp_volume", device_gain_.volume);
    r.Read("audpp_copp_pan", device_gain_.pan);
}

}
