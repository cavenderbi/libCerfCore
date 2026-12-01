#include "msm8255_adec_framing.h"

#include "msm8255_adsp_adec_format.h"

#include <cerfcore/core/log.h>

namespace cerfcore {

bool Msm8255AdecFraming::Configure(const Msm8255AdspStream& stream, uint32_t block_align, bool reset) {
    kind_ = Kind::kNone;
    if (const std::optional<uint32_t> flags = Msm8255WmaProDecodeFlags(stream)) {
        kind_ = Kind::kWmaPro;
        return !reset || wma_pro_.Reset(block_align, *flags);
    }
    if (const std::optional<uint32_t> bits = Msm8255WmaOffsetFieldBits(stream)) {
        kind_ = Kind::kWmaV2;
        if (reset) wma_v2_.Reset(*bits);
        return true;
    }
    if (Msm8255AacPseudoRawFraming(stream)) {
        kind_ = Kind::kAacPseudoRaw;
        if (reset) aac_pseudo_raw_.Clear();
    }
    if (const std::optional<Msm8255AacRawStream> raw = Msm8255AacRawFraming(stream)) {
        kind_ = Kind::kAacRaw;
        if (!raw->low_complexity || !raw->sampling_index) return false;
        return !reset || aac_raw_.Reset(*raw->sampling_index, raw->channels);
    }
    return true;
}

void Msm8255AdecFraming::Clear() {
    wma_pro_.Clear();
    aac_pseudo_raw_.Clear();
    aac_raw_.Clear();
}

std::optional<Msm8255AdecFramingError> Msm8255AdecFraming::Push(const uint8_t* data, size_t bytes,
                                                               std::vector<std::vector<uint8_t>>& packets) {
    switch (kind_) {
    case Kind::kWmaPro: {
        const Msm8255WmaProRepacketizer::Result r = wma_pro_.Push(data, bytes, packets);
        if (r == Msm8255WmaProRepacketizer::Result::kOk) return std::nullopt;
        return Msm8255AdecFramingError{"WMA Pro", static_cast<uint32_t>(r)};
    }
    case Kind::kWmaV2: {
        const Msm8255WmaSuperframes::Result r = wma_v2_.Build(data, bytes, packets);
        if (r == Msm8255WmaSuperframes::Result::kOk) return std::nullopt;
        return Msm8255AdecFramingError{"WMA", static_cast<uint32_t>(r)};
    }
    case Kind::kAacPseudoRaw: {
        const Msm8255AacPseudoRaw::Result r = aac_pseudo_raw_.Push(data, bytes, packets);
        if (r == Msm8255AacPseudoRaw::Result::kOk) return std::nullopt;
        return Msm8255AdecFramingError{"AAC pseudo-raw", static_cast<uint32_t>(r)};
    }
    case Kind::kAacRaw:
        aac_raw_.Push(data, bytes, packets);
        return std::nullopt;
    case Kind::kNone:
        break;
    }
    packets.emplace_back(data, data + bytes);
    return std::nullopt;
}

void Msm8255AdecFraming::Finish(std::vector<std::vector<uint8_t>>& packets) {
    if (kind_ == Kind::kWmaPro) wma_pro_.Finish(packets);
    if (kind_ == Kind::kAacPseudoRaw && aac_pseudo_raw_.PendingBytes() != 0u) {
        LOG(SocIis, "msm8255 adec framing: end of stream drops %zu bytes of an incomplete AAC unit\n",
            aac_pseudo_raw_.PendingBytes());
        aac_pseudo_raw_.Clear();
    }
    if (kind_ == Kind::kAacRaw && aac_raw_.PendingBytes() != 0u) {
        LOG(SocIis, "msm8255 adec framing: end of stream drops %zu bytes of an incomplete AAC raw block\n",
            aac_raw_.PendingBytes());
        aac_raw_.Clear();
    }
}

void Msm8255AdecFraming::SaveState(StateWriter& w) const {
    wma_pro_.SaveState(w);
    wma_v2_.SaveState(w);
    aac_pseudo_raw_.SaveState(w);
    aac_raw_.SaveState(w);
}

void Msm8255AdecFraming::RestoreState(StateReader& r) {
    wma_pro_.RestoreState(r);
    wma_v2_.RestoreState(r);
    aac_pseudo_raw_.RestoreState(r);
    aac_raw_.RestoreState(r);
}

}
