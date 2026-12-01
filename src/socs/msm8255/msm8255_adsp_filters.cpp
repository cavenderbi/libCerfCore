#include "msm8255_adsp_filters.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include "msm8255_reg_fields.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace cerfcore {

namespace {

constexpr uint32_t kOffFlag      = 5u;
constexpr uint32_t kOffBandCount = 6u;
constexpr uint32_t kOffBands     = 7u;
constexpr uint32_t kFlagDisabled = 0x0000u;
constexpr uint32_t kFlagEnabled  = 0xFFFFu;

constexpr uint32_t kNumeratorWords   = 6u;
constexpr uint32_t kDenominatorWords = 4u;
constexpr uint32_t kBandWords        = kNumeratorWords + kDenominatorWords + 1u;
constexpr uint32_t kCoeffWords       = 2u;

constexpr int kNumeratorUnitShift = 32;
constexpr int kDenominatorQ       = 30;

int32_t Coefficient(const Msm8255AdspCommand& command, uint32_t lsw) {
    return static_cast<int32_t>(static_cast<uint32_t>(command.Field(lsw, kCoeffWords)));
}

}

REGISTER_SERVICE(Msm8255AdspFilters);

bool Msm8255AdspFilters::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

void Msm8255AdspFilters::ConfigureEqualizer(uint32_t target, const Msm8255AdspCommand& command) {
    const std::vector<uint32_t>& words = command.words;
    if (words.size() <= kOffBandCount) {
        emu_.Get<Fatal>().Die("msm8255 adsp filters: equalizer command of %zu words on target %u", words.size(),
                              target);
    }
    const uint32_t flag  = words[kOffFlag];
    const uint32_t bands = words[kOffBandCount];
    if ((flag != kFlagDisabled && flag != kFlagEnabled) || bands > kMaxBands ||
        words.size() < kOffBands + size_t{kBandWords} * bands) {
        emu_.Get<Fatal>().Die("msm8255 adsp filters: equalizer on target %u with flag 0x%04X, %u bands in %zu words",
                              target, flag, bands, words.size());
    }
    Equalizer& eq = targets_[target];
    eq            = Equalizer{};
    eq.enabled    = flag == kFlagEnabled;
    eq.bands      = bands;
    const uint32_t denominators = kOffBands + kNumeratorWords * bands;
    const uint32_t shifts       = denominators + kDenominatorWords * bands;
    for (uint32_t i = 0; i < bands; ++i) {
        Band&          b   = eq.coeffs[i];
        const uint32_t num = kOffBands + kNumeratorWords * i;
        const uint32_t den = denominators + kDenominatorWords * i;
        b.b[0]  = Coefficient(command, num);
        b.b[1]  = Coefficient(command, num + kCoeffWords);
        b.b[2]  = Coefficient(command, num + 2u * kCoeffWords);
        b.a[0]  = Coefficient(command, den);
        b.a[1]  = Coefficient(command, den + kCoeffWords);
        b.shift = msm8255_reg_fields::Low(words[shifts + i]);
        LOG(SocIis, "msm8255 adsp filters: target %u equalizer band %u b %d %d %d a %d %d shift %u\n", target, i,
            b.b[0], b.b[1], b.b[2], b.a[0], b.a[1], b.shift);
    }
    LOG(SocIis, "msm8255 adsp filters: target %u equalizer %s with %u bands\n", target,
        eq.enabled ? "enabled" : "disabled", bands);
}

void Msm8255AdspFilters::Process(uint32_t target, int32_t* frames, uint32_t count) {
    Equalizer& eq = targets_[target];
    if (!eq.enabled) return;
    std::array<std::array<double, 5>, kMaxBands> c{};
    for (uint32_t s = 0; s < eq.bands; ++s) {
        const Band&  b     = eq.coeffs[s];
        const double scale = std::ldexp(1.0, static_cast<int>(b.shift) - kNumeratorUnitShift);
        c[s] = {b.b[0] * scale, b.b[1] * scale, b.b[2] * scale, std::ldexp(b.a[0], -kDenominatorQ),
                std::ldexp(b.a[1], -kDenominatorQ)};
    }
    for (uint32_t i = 0; i < count; ++i) {
        for (uint32_t ch = 0; ch < kChannels; ++ch) {
            double x = frames[i * kChannels + ch];
            for (uint32_t s = 0; s < eq.bands; ++s) {
                Taps&        tp = eq.taps[s][ch];
                const double y  = c[s][0] * x + c[s][1] * tp.x1 + c[s][2] * tp.x2 - c[s][3] * tp.y1 - c[s][4] * tp.y2;
                tp.x2 = tp.x1;
                tp.x1 = x;
                tp.y2 = tp.y1;
                tp.y1 = y;
                x     = y;
            }
            frames[i * kChannels + ch] = static_cast<int32_t>(std::llround(
                std::clamp(x, double{std::numeric_limits<int32_t>::min()}, double{std::numeric_limits<int32_t>::max()})));
        }
    }
}

void Msm8255AdspFilters::ClearHistory(uint32_t target) {
    for (auto& band : targets_[target].taps) band.fill(Taps{});
}

void Msm8255AdspFilters::Reset() { targets_.fill(Equalizer{}); }

void Msm8255AdspFilters::SaveState(StateWriter& w) const {
    for (const Equalizer& eq : targets_) {
        w.Write<uint32_t>("audpp_eq_enabled", eq.enabled ? 1u : 0u);
        w.Write<uint32_t>("audpp_eq_bands", eq.bands);
        for (const Band& b : eq.coeffs) {
            w.WriteBytes("audpp_eq_b", b.b, sizeof(b.b));
            w.WriteBytes("audpp_eq_a", b.a, sizeof(b.a));
            w.Write<uint32_t>("audpp_eq_shift", b.shift);
        }
        for (const auto& band : eq.taps) {
            for (const Taps& tp : band) {
                const double values[] = {tp.x1, tp.x2, tp.y1, tp.y2};
                w.WriteBytes("audpp_eq_taps", values, sizeof(values));
            }
        }
    }
}

void Msm8255AdspFilters::RestoreState(StateReader& r) {
    for (Equalizer& eq : targets_) {
        uint32_t enabled = 0;
        r.Read("audpp_eq_enabled", enabled);
        r.Read("audpp_eq_bands", eq.bands);
        eq.enabled = enabled != 0u;
        for (Band& b : eq.coeffs) {
            r.ReadBytes("audpp_eq_b", b.b, sizeof(b.b));
            r.ReadBytes("audpp_eq_a", b.a, sizeof(b.a));
            r.Read("audpp_eq_shift", b.shift);
        }
        for (auto& band : eq.taps) {
            for (Taps& tp : band) {
                double values[4] = {};
                r.ReadBytes("audpp_eq_taps", values, sizeof(values));
                tp = Taps{values[0], values[1], values[2], values[3]};
            }
        }
    }
}

}
