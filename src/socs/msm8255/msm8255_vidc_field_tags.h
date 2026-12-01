#pragma once

#include "msm8255_vidc_regs.h"
#include "msm8255_vidc_stream_syntax.h"

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>

namespace cerfcore {

class StateReader;
class StateWriter;

struct Msm8255VidcFieldTagPair {
    uint32_t top    = 0u;
    uint32_t bottom = 0u;
};

class Msm8255VidcFieldTags : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void                    Input(uint32_t channel, uint32_t tag, Msm8255VidcFieldCoding fields);
    bool                    AwaitsSecondField(uint32_t channel) const;
    Msm8255VidcFieldTagPair Output(uint32_t channel, uint32_t picture_tag);
    void                    Clear(uint32_t channel);
    void                    Reset();

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    struct Field {
        uint32_t tag    = 0u;
        bool     bottom = false;
    };

    struct Channel {
        std::optional<Field>      first;
        std::map<uint32_t, Field> second;
    };

    std::array<Channel, kMsm8255VidcChannels> channels_{};
};

}
