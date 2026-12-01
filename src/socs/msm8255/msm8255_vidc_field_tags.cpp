#include "msm8255_vidc_field_tags.h"

#include "msm8255_id.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/state/state_stream.h>

namespace cerfcore {

namespace {

constexpr uint32_t kNoSecondInput = 0u;

}

bool Msm8255VidcFieldTags::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

void Msm8255VidcFieldTags::Input(uint32_t channel, uint32_t tag, Msm8255VidcFieldCoding fields) {
    Channel& c = channels_[channel];
    if (fields == Msm8255VidcFieldCoding::kFrame) {
        c.first.reset();
        return;
    }
    const bool bottom = fields == Msm8255VidcFieldCoding::kBottomField;
    if (c.first && c.first->bottom != bottom) {
        c.second[c.first->tag] = Field{tag, bottom};
        c.first.reset();
        return;
    }
    c.first = Field{tag, bottom};
}

Msm8255VidcFieldTagPair Msm8255VidcFieldTags::Output(uint32_t channel, uint32_t picture_tag) {
    Channel&   c     = channels_[channel];
    const auto found = c.second.find(picture_tag);
    if (found == c.second.end()) return Msm8255VidcFieldTagPair{picture_tag, kNoSecondInput};
    const Field second = found->second;
    c.second.erase(found);
    if (second.bottom) return Msm8255VidcFieldTagPair{picture_tag, second.tag};
    return Msm8255VidcFieldTagPair{second.tag, picture_tag};
}

bool Msm8255VidcFieldTags::AwaitsSecondField(uint32_t channel) const { return channels_[channel].first.has_value(); }

void Msm8255VidcFieldTags::Clear(uint32_t channel) { channels_[channel] = Channel{}; }

void Msm8255VidcFieldTags::Reset() {
    for (Channel& c : channels_) c = Channel{};
}

void Msm8255VidcFieldTags::SaveState(StateWriter& w) const {
    for (const Channel& c : channels_) {
        w.Write<uint8_t>("vidc_field_first", c.first ? 1u : 0u);
        w.Write("vidc_field_first_tag", c.first ? c.first->tag : 0u);
        w.Write<uint8_t>("vidc_field_first_bottom", c.first && c.first->bottom ? 1u : 0u);
        w.Write<uint64_t>("vidc_field_pairs", c.second.size());
        for (const auto& [first_tag, second] : c.second) {
            w.Write("vidc_field_pair_first", first_tag);
            w.Write("vidc_field_pair_second", second.tag);
            w.Write<uint8_t>("vidc_field_pair_second_bottom", second.bottom ? 1u : 0u);
        }
    }
}

void Msm8255VidcFieldTags::RestoreState(StateReader& r) {
    for (Channel& c : channels_) {
        c = Channel{};
        uint8_t  has_first = 0u, first_bottom = 0u;
        uint32_t first_tag = 0u;
        uint64_t pairs     = 0u;
        r.Read("vidc_field_first", has_first);
        r.Read("vidc_field_first_tag", first_tag);
        r.Read("vidc_field_first_bottom", first_bottom);
        if (has_first != 0u) c.first = Field{first_tag, first_bottom != 0u};
        r.Read("vidc_field_pairs", pairs);
        for (uint64_t i = 0; i < pairs; ++i) {
            uint32_t pair_first = 0u, pair_second = 0u;
            uint8_t  bottom     = 0u;
            r.Read("vidc_field_pair_first", pair_first);
            r.Read("vidc_field_pair_second", pair_second);
            r.Read("vidc_field_pair_second_bottom", bottom);
            c.second[pair_first] = Field{pair_second, bottom != 0u};
        }
    }
}

REGISTER_SERVICE(Msm8255VidcFieldTags);

}
