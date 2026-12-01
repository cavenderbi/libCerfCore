#pragma once

#include "msm8255_vidc_frame_store.h"
#include "msm8255_vidc_regs.h"
#include "msm8255_vidc_stream_syntax.h"
#include "../../host/host_video_decoder.h"

#include <cerfcore/core/service.h>

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

inline constexpr uint32_t kMsm8255VidcDpbSlots = 32u;

struct Msm8255VidcDecodeRegs {
    uint32_t std_sel           = 0u;
    uint32_t memory_model      = 0u;
    uint32_t frame_width       = 0u;
    uint32_t frame_height      = 0u;
    uint32_t decode_order      = 0u;
    uint32_t metadata_enable   = 0u;
    uint32_t ext_start         = 0u;
    uint32_t start_byte        = 0u;
    uint32_t unit_size         = 0u;
    uint32_t input_tag         = 0u;
    uint32_t eos               = 0u;
    uint32_t flush_request     = 0u;
    uint32_t extradata_request = 0u;
    uint32_t release_mask      = 0u;
    uint32_t dpb_count         = 0u;
    uint32_t dpb_bytes         = 0u;
    std::array<uint32_t, kMsm8255VidcDpbSlots> dpb{};
};

struct Msm8255VidcDecodeResult {
    uint32_t interrupt       = 0u;
    uint32_t width           = 0u;
    uint32_t height          = 0u;
    uint32_t min_dpb         = 0u;
    uint32_t dpb_bytes       = 0u;
    uint32_t consumed        = 0u;
    uint32_t profile_level   = 0u;
    uint32_t display_status  = 0u;
    uint32_t crop_horizontal = 0u;
    uint32_t crop_vertical   = 0u;
    uint32_t y_address       = 0u;
    uint32_t c_address       = 0u;
    uint32_t tag                = 0u;
    uint32_t tag_bottom         = 0u;
    uint32_t frame_type         = 0u;
    uint32_t display_frame_type = 0u;
    uint32_t resolution_change  = 0u;
    uint32_t operation_failed   = 0u;
    uint32_t error_status       = 0u;
};

class Msm8255VidcDecoder : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    Msm8255VidcDecodeResult ParseHeader(uint32_t channel, const Msm8255VidcDecodeRegs& regs);
    Msm8255VidcDecodeResult InitBuffers(uint32_t channel, const Msm8255VidcDecodeRegs& regs);
    Msm8255VidcDecodeResult RunFrame(uint32_t channel, const Msm8255VidcDecodeRegs& regs);
    Msm8255VidcDecodeResult Reallocate(uint32_t channel, const Msm8255VidcDecodeRegs& regs);
    void                    EndChannel(uint32_t channel);
    void                    Reset();

    void SaveState(StateWriter& w) const;
    void RestoreState(StateReader& r);

private:
    struct Unit {
        uint32_t             tag = 0u;
        std::vector<uint8_t> bytes;
    };

    struct Pending {
        HostVideoPicture picture;
        uint32_t         crop_horizontal = 0u;
        uint32_t         crop_vertical   = 0u;
        uint32_t         display_flags   = 0u;
        bool             field_rows      = false;
    };

    struct Session {
        bool                   open          = false;
        bool                   draining      = false;
        bool                   resize_pending = false;
        bool                   resize_in_place = false;
        bool                   decode_order  = false;
        uint32_t               memory_model  = 0u;
        uint32_t               display_flags = 0u;
        Msm8255VidcStreamHeader stream;
        Msm8255VidcFrameLayout layout{};
        uint32_t               dpb_count     = 0u;
        uint32_t               dpb_bytes     = 0u;
        std::array<uint32_t, kMsm8255VidcDpbSlots> dpb{};
        std::vector<Unit>      history;
        std::deque<Pending>    pending;
        std::unique_ptr<HostVideoDecoder> decoder;
    };

    Session&             Open(uint32_t channel);
    std::vector<uint8_t> ReadUnit(const Msm8255VidcDecodeRegs& regs) const;
    void                 ApplyStream(Session& s);
    void                 StartDecoder(uint32_t channel, Session& s);
    void                 Decode(uint32_t channel, Session& s, const Unit& unit, bool hold_field,
                                std::vector<HostVideoPicture>& out);
    void                 Queue(Session& s, std::vector<HostVideoPicture>& pictures);
    std::optional<Msm8255VidcDecodeResult> ResizeInPlace(uint32_t channel, Session& s,
                                                         const Msm8255VidcDecodeRegs& regs, const Unit& unit);
    Msm8255VidcDecodeResult HeaderFailure(uint32_t channel, const Msm8255VidcDecodeRegs& regs,
                                          const Msm8255VidcHeaderFailure& failure);
    Msm8255VidcDecodeResult Display(uint32_t channel, Session& s, const Msm8255VidcDecodeRegs& regs,
                                    uint32_t status);
    void                 RequireModeled(uint32_t channel, const Msm8255VidcDecodeRegs& regs) const;
    std::optional<uint32_t> FreeSlot(const Session& s, const Msm8255VidcDecodeRegs& regs) const;
    Msm8255VidcDecodeResult NoFreeBuffer(const Session& s) const;
    void                 FlushOutput(uint32_t channel, Session& s);
    Msm8255VidcDecodeResult Drain(uint32_t channel, Session& s, const Msm8255VidcDecodeRegs& regs);
    Msm8255VidcDecodeResult ChangeResolution(uint32_t channel, Session& s, const Msm8255VidcInBandFormat& next);

    std::array<Session, kMsm8255VidcChannels> sessions_{};
};

}
