#include <cerfcore/peripherals/peripheral_base.h>
#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include "../../peripherals/peripheral_dispatcher.h"
#include <cerfcore/state/state_stream.h>
#include "../irq_controller.h"
#include <cerfcore/socs/guest_cpu_reset.h>
#include "msm8255_clock_reset.h"
#include "msm8255_vidc_decoder.h"
#include "msm8255_vidc_encoder.h"
#include "msm8255_vidc_regs.h"

#include <array>
#include <cstdint>

namespace cerfcore {

namespace {

using namespace msm8255_vidc;

constexpr uint32_t kVidcBase = 0xA3B00000u;
constexpr uint32_t kVidcSize = 0x1000u;
constexpr uint32_t kVicLine  = 64u + 21u;
constexpr uint32_t kVcodecResetClock = 94u;

constexpr uint32_t kRegDmaStart       = 0x000u;
constexpr uint32_t kRegBootcodeSize   = 0x00Cu;
constexpr uint32_t kRegDmaExtAddr     = 0x014u;
constexpr uint32_t kRegDmaIntAddr     = 0x020u;
constexpr uint32_t kRegBitsEndian     = 0x044u;
constexpr uint32_t kRegStdSel         = 0x100u;
constexpr uint32_t kRegChId           = 0x104u;
constexpr uint32_t kRegCpuReset       = 0x108u;
constexpr uint32_t kRegBusMaster      = 0x110u;
constexpr uint32_t kRegSwReset        = 0x130u;
constexpr uint32_t kRegFwStart        = 0x134u;
constexpr uint32_t kRegArmEndian      = 0x138u;
constexpr uint32_t kRegVspBufAddr     = 0x230u;
constexpr uint32_t kRegDbgInfoOutput0 = 0x414u;
constexpr uint32_t kRegIntOff         = 0x500u;
constexpr uint32_t kRegIntPulseSel    = 0x504u;
constexpr uint32_t kRegIntDoneClear   = 0x508u;
constexpr uint32_t kRegIntStatus      = 0x514u;
constexpr uint32_t kRegIntEnable      = 0x518u;
constexpr uint32_t kRegFwStatus       = 0xC14u;
constexpr uint32_t kRegCommandType    = 0xD00u;
constexpr uint32_t kRegDbgInfoInput0  = 0xD0Cu;
constexpr uint32_t kRegDbgInfoInput1  = 0xD10u;
constexpr uint32_t kRegCmdStart       = 0xD1Cu;
constexpr uint32_t kRegErrorStatus    = 0xE9Cu;
constexpr uint32_t kRegExtDecodeStatus = 0xEC0u;
constexpr uint32_t kRegEncUnitSize    = 0x058u;
constexpr uint32_t kRegEncHeaderSize  = 0x060u;
constexpr uint32_t kRegMetadataStatus = 0xEB8u;
constexpr uint32_t kRegFrameType      = 0xEBCu;
constexpr uint32_t kRegExtBufStart    = 0x018u;
constexpr uint32_t kRegExtBufEnd      = 0x01Cu;
constexpr uint32_t kRegStartByteNum   = 0x05Cu;
constexpr uint32_t kRegImgSizeX       = 0x118u;
constexpr uint32_t kRegImgSizeY       = 0x11Cu;
constexpr uint32_t kRegProfile        = 0x300u;
constexpr uint32_t kRegIPeriod        = 0x308u;
constexpr uint32_t kRegEntropyControl = 0x310u;
constexpr uint32_t kRegDeblocking     = 0x314u;
constexpr uint32_t kRegEncRcConfig    = 0xA00u;
constexpr uint32_t kRegPFrameQp       = 0xA04u;
constexpr uint32_t kRegMsliceEnable   = 0x31Cu;
constexpr uint32_t kRegMsliceSel      = 0x320u;
constexpr uint32_t kRegMsliceMb       = 0x324u;
constexpr uint32_t kRegMsliceByte     = 0x328u;
constexpr uint32_t kRegMetadataInput  = 0xED0u;
constexpr uint32_t kRegCirMbNum       = 0x810u;
constexpr uint32_t kRegExtEncControl  = 0xEC8u;
constexpr uint32_t kRegEncParamChange = 0xE08u;
constexpr uint32_t kRegMetadataEnable = 0xEC4u;
constexpr uint32_t kRegMemStructSet   = 0x600u;
constexpr uint32_t kRegEncCurY        = 0x800u;
constexpr uint32_t kRegEncCurC        = 0x804u;
constexpr uint32_t kRegEncDpbAddr     = 0x80Cu;
constexpr uint32_t kRegAllocatedDpb   = 0xED4u;

constexpr uint32_t kIntrBufferFull = 0x002u;
constexpr uint32_t kIntrDmaDone    = 0x080u;
constexpr uint32_t kIntrFlagsMask  = 0x1E2u;
constexpr uint32_t kFwStatusRunning = 0x02u;
constexpr uint32_t kStageCounterCpuStarted = 0xE5u;

constexpr uint32_t kCmdChannelSet = 0x0u;
constexpr uint32_t kCmdChannelEnd = 0x2u;
constexpr uint32_t kCmdInitCodec  = 0x3u;
constexpr uint32_t kCmdFrameRun   = 0x4u;
constexpr uint32_t kChannelCount  = kMsm8255VidcChannels;
constexpr uint32_t kNoMetadata      = 0u;
constexpr uint32_t kMetadataWritten = 1u;

constexpr uint32_t kDecDpbBuffers    = kMsm8255VidcDpbSlots;
constexpr uint32_t kCmdInitBuffers   = 0x5u;
constexpr uint32_t kCmdFrameRunReallocate = 0x6u;

constexpr uint32_t kFirmwareParameterRegs[] = {
    0x018u, 0x01Cu, 0x024u, 0x05Cu, 0x100u, 0x118u, 0x11Cu, 0x12Cu,
    0x200u, 0x204u, 0x208u, 0x20Cu, 0x210u, 0x214u, 0x218u, 0x234u,
    0x300u, 0x308u, 0x310u, 0x314u, 0x318u, 0x31Cu, 0x320u, 0x324u,
    0x328u, 0x600u, 0x800u, 0x804u, 0x80Cu, 0x810u, 0xA00u, 0xA04u,
    0xA08u, 0xA0Cu, 0xA10u, 0xA14u, 0xD04u, 0xD14u, 0xD18u, 0xE00u,
    0xE08u, 0xEA0u, 0xEA4u, 0xEACu, 0xEB0u, 0xEC4u, 0xEC8u, 0xED0u,
    0xED4u,
    kRegDecEos, kRegDecUnitSize, kRegDecRefBuffer, kRegDecComvBuffer, kRegDecRefBufferZero, kRegDecComvBytes,
    kRegDecodeOrder, kRegDecDpbCount, kRegDecReleaseMask, kRegDecInputTag, kRegDecFlushRequest,
};

bool IsFirmwareParameter(uint32_t off) {
    for (uint32_t reg : kFirmwareParameterRegs) {
        if (reg == off) return true;
    }
    return off >= kRegDecDpbBuffer0 && off < kRegDecDpbBuffer0 + 4u * kDecDpbBuffers;
}

constexpr uint32_t kRegisterWords = kVidcSize / 4u;

class Msm8255Vidc : public Peripheral {
public:
    using Peripheral::Peripheral;

    bool ShouldRegister() override { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

    void OnReady() override {
        clock_reset_ = &emu_.Get<Msm8255ClockReset>();
        clock_reset_->RegisterListener(kVcodecResetClock, [this] {
            ResetState();
            PublishLine();
        });
        emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
            ResetState();
            PublishLine();
        });
        emu_.Get<PeripheralDispatcher>().Register(this);
    }

    uint32_t MmioBase() const override { return kVidcBase; }
    uint32_t MmioSize() const override { return kVidcSize; }

    uint32_t ReadWord(uint32_t addr) override {
        clock_reset_->RequireReleased(kVcodecResetClock, addr);
        const uint32_t off = addr - kVidcBase;
        switch (off) {
        case kRegFwStart:
        case kRegIntStatus:
        case kRegFwStatus:
        case kRegErrorStatus:
        case kRegExtDecodeStatus:
        case kRegDbgInfoOutput0:
        case kRegEncUnitSize:
        case kRegEncHeaderSize:
        case kRegMetadataStatus:
        case kRegFrameType:
        case kRegImgSizeX:
        case kRegImgSizeY:
        case kRegDecYAddress:
        case kRegDecCAddress:
        case kRegDecDisplayStatus:
        case kRegDecInputFrameNum:
        case kRegDecCropHorizontal:
        case kRegDecCropVertical:
        case kRegDecConsumed:
        case kRegDecProfile:
        case kRegDecDpbBytes:
        case kRegDecMinDpb:
        case kRegDecTagTop:
        case kRegDecTagBottom:
        case kRegDecDisplayFrameType:
            return regs_[off / 4u];
        default: break;
        }
        HaltUnsupportedAccess("ReadWord", addr, 0);
    }

    void WriteWord(uint32_t addr, uint32_t value) override {
        clock_reset_->RequireReleased(kVcodecResetClock, addr);
        const uint32_t off = addr - kVidcBase;
        if (IsFirmwareParameter(off)) {
            regs_[off / 4u] = value;
            return;
        }
        switch (off) {
        case kRegBootcodeSize:
        case kRegDmaExtAddr:
        case kRegDmaIntAddr:
        case kRegBitsEndian:
        case kRegChId:
        case kRegBusMaster:
        case kRegArmEndian:
        case kRegVspBufAddr:
        case kRegCommandType:
        case kRegDbgInfoInput0:
        case kRegDbgInfoInput1:
            regs_[off / 4u] = value;
            return;
        case kRegFwStart:
            if (value == 0u) {
                regs_[off / 4u] = 0u;
                return;
            }
            break;
        case kRegDecPostFilter:
            if (value <= kPostFilterOn) {
                regs_[off / 4u] = value;
                return;
            }
            break;
        case kRegDecErrorControl:
            if (value == kErrorControlOn) {
                regs_[off / 4u] = value;
                return;
            }
            break;
        case kRegSwReset:
            if (value == 1u) {
                sw_reset_held_ = true;
                return;
            }
            if (value == 0u) {
                if (sw_reset_held_) regs_[kRegFwStart / 4u] = 1u;
                sw_reset_held_ = false;
                return;
            }
            break;
        case kRegCpuReset:
            if (value == 0u) {
                regs_[off / 4u] = 0u;
                return;
            }
            if (value == 1u) {
                regs_[off / 4u] = 1u;
                regs_[kRegFwStatus / 4u] = kFwStatusRunning;
                regs_[kRegDbgInfoOutput0 / 4u] = kStageCounterCpuStarted;
                Raise(kIntrFrameDone);
                return;
            }
            break;
        case kRegDmaStart:
            if (value == 1u) {
                Raise(kIntrDmaDone);
                return;
            }
            break;
        case kRegIntPulseSel:
            if (value == 0u) {
                regs_[off / 4u] = value;
                return;
            }
            break;
        case kRegIntOff:
            if (value <= 1u) {
                regs_[off / 4u] = value;
                PublishLine();
                return;
            }
            break;
        case kRegIntEnable:
            regs_[off / 4u] = value;
            PublishLine();
            return;
        case kRegIntDoneClear:
            if (value == 1u) {
                regs_[kRegIntStatus / 4u] = 0u;
                PublishLine();
                return;
            }
            break;
        case kRegCmdStart:
            RunCommand(regs_[kRegChId / 4u], regs_[kRegCommandType / 4u]);
            return;
        default: break;
        }
        HaltUnsupportedAccess("WriteWord", addr, value);
    }

    void SaveState(StateWriter& w) override {
        w.Write("vidc_registers", regs_);
        w.Write<uint8_t>("vidc_sw_reset_held", sw_reset_held_ ? 1u : 0u);
        w.Write("vidc_open_channels", open_channels_);
        w.Write("vidc_channel_std_sel", channel_std_sel_);
        emu_.Get<Msm8255VidcEncoder>().SaveState(w);
        emu_.Get<Msm8255VidcDecoder>().SaveState(w);
    }

    void RestoreState(StateReader& r) override {
        uint8_t held = 0u;
        r.Read("vidc_registers", regs_);
        r.Read("vidc_sw_reset_held", held);
        sw_reset_held_ = held != 0u;
        r.Read("vidc_open_channels", open_channels_);
        r.Read("vidc_channel_std_sel", channel_std_sel_);
        emu_.Get<Msm8255VidcEncoder>().RestoreState(r);
        emu_.Get<Msm8255VidcDecoder>().RestoreState(r);
    }

    void PostRestore() override { PublishLine(); }

private:
    void RunCommand(uint32_t channel, uint32_t command) {
        regs_[kRegErrorStatus / 4u]     = 0u;
        regs_[kRegExtDecodeStatus / 4u] = 0u;
        if (channel < kChannelCount) {
            const uint32_t bit = 1u << channel;
            if (command == kCmdChannelSet && (open_channels_ & bit) == 0u) {
                open_channels_ |= bit;
                channel_std_sel_[channel] = regs_[kRegStdSel / 4u];
                Raise(kIntrFrameDone);
                return;
            }
            if (command == kCmdChannelEnd && (open_channels_ & bit) != 0u) {
                open_channels_ &= ~bit;
                emu_.Get<Msm8255VidcEncoder>().EndChannel(channel);
                emu_.Get<Msm8255VidcDecoder>().EndChannel(channel);
                Raise(kIntrFrameDone);
                return;
            }
            if ((open_channels_ & bit) != 0u && (channel_std_sel_[channel] & kStdSelEncoderOn) == 0u &&
                RunDecoderCommand(channel, command)) {
                return;
            }
            if (command == kCmdInitCodec && (open_channels_ & bit) != 0u) {
                const Msm8255VidcEncodeResult r = emu_.Get<Msm8255VidcEncoder>().InitCodec(channel, EncodeRegs(channel));
                if (r.buffer_full) {
                    RaiseBufferFull(channel, r);
                    return;
                }
                regs_[kRegEncHeaderSize / 4u] = r.bytes;
                Raise(kIntrFrameDone);
                return;
            }
            if (command == kCmdFrameRun && (open_channels_ & bit) != 0u) {
                const Msm8255VidcEncodeResult r = emu_.Get<Msm8255VidcEncoder>().EncodeFrame(channel, EncodeRegs(channel));
                if (r.buffer_full) {
                    RaiseBufferFull(channel, r);
                    return;
                }
                regs_[kRegEncUnitSize / 4u]    = r.bytes;
                regs_[kRegFrameType / 4u]      = r.frame_type;
                regs_[kRegMetadataStatus / 4u] = r.metadata_written ? kMetadataWritten : kNoMetadata;
                Raise(kIntrFrameDone);
                return;
            }
        }
        emu_.Get<Fatal>().Die("msm8255 vidc: command %u on channel %u (open 0x%X, std_sel 0x%X) is not modeled",
                              command, channel, open_channels_, regs_[kRegStdSel / 4u]);
    }

    bool RunDecoderCommand(uint32_t channel, uint32_t command) {
        auto&                 decoder = emu_.Get<Msm8255VidcDecoder>();
        Msm8255VidcDecodeRegs d;
        d.std_sel           = channel_std_sel_[channel];
        d.memory_model      = regs_[kRegMemStructSet / 4u];
        d.frame_width       = regs_[kRegImgSizeX / 4u];
        d.frame_height      = regs_[kRegImgSizeY / 4u];
        d.decode_order      = regs_[kRegDecodeOrder / 4u];
        d.metadata_enable   = regs_[kRegMetadataEnable / 4u];
        d.ext_start         = regs_[kRegExtBufStart / 4u];
        d.start_byte        = regs_[kRegStartByteNum / 4u];
        d.unit_size         = regs_[kRegDecUnitSize / 4u];
        d.input_tag         = regs_[kRegDecInputTag / 4u];
        d.eos               = regs_[kRegDecEos / 4u];
        d.flush_request     = regs_[kRegDecFlushRequest / 4u];
        d.extradata_request = regs_[kRegDecExtradataRequest / 4u];
        d.release_mask      = regs_[kRegDecReleaseMask / 4u];
        d.dpb_count         = regs_[kRegDecDpbCount / 4u];
        d.dpb_bytes         = regs_[kRegAllocatedDpb / 4u];
        for (uint32_t n = 0; n < kDecDpbBuffers; ++n) d.dpb[n] = regs_[kRegDecDpbBuffer0 / 4u + n];
        Msm8255VidcDecodeResult r;
        if (command == kCmdInitCodec) {
            r = decoder.ParseHeader(channel, d);
            regs_[kRegDecMinDpb / 4u]   = r.min_dpb;
            regs_[kRegDecDpbBytes / 4u] = r.dpb_bytes;
            regs_[kRegDecProfile / 4u]  = r.profile_level;
            regs_[kRegFrameType / 4u]   = r.frame_type;
        } else if (command == kCmdInitBuffers) {
            r = decoder.InitBuffers(channel, d);
        } else if (command == kCmdFrameRun || command == kCmdFrameRunReallocate) {
            r = command == kCmdFrameRun ? decoder.RunFrame(channel, d) : decoder.Reallocate(channel, d);
            regs_[kRegDecYAddress / 4u] = r.y_address;
            regs_[kRegDecCAddress / 4u] = r.c_address;
            regs_[kRegDecTagTop / 4u]   = r.tag;
            regs_[kRegDecTagBottom / 4u] = r.tag_bottom;
            regs_[kRegFrameType / 4u]   = r.frame_type;
            regs_[kRegDecDisplayFrameType / 4u] = r.display_frame_type;
            regs_[kRegMetadataStatus / 4u]      = kNoMetadata;
        } else {
            return false;
        }
        regs_[kRegImgSizeX / 4u]       = r.width;
        regs_[kRegImgSizeY / 4u]       = r.height;
        regs_[kRegDecConsumed / 4u]    = r.consumed;
        regs_[kRegDecDisplayStatus / 4u] = r.display_status;
        regs_[kRegExtDecodeStatus / 4u]  = r.resolution_change | (r.operation_failed << kOperationFailedShift);
        regs_[kRegErrorStatus / 4u]      = r.error_status;
        regs_[kRegDecCropHorizontal / 4u] = r.crop_horizontal;
        regs_[kRegDecCropVertical / 4u]   = r.crop_vertical;
        Raise(r.interrupt);
        return true;
    }

    Msm8255VidcEncodeRegs EncodeRegs(uint32_t channel) const {
        Msm8255VidcEncodeRegs e;
        e.std_sel    = channel_std_sel_[channel];
        e.profile    = regs_[kRegProfile / 4u];
        e.width      = regs_[kRegImgSizeX / 4u];
        e.height     = regs_[kRegImgSizeY / 4u];
        e.mem_struct = regs_[kRegMemStructSet / 4u];
        e.ext_start  = regs_[kRegExtBufStart / 4u];
        e.ext_end    = regs_[kRegExtBufEnd / 4u];
        e.start_byte = regs_[kRegStartByteNum / 4u];
        e.cur_y      = regs_[kRegEncCurY / 4u];
        e.cur_c      = regs_[kRegEncCurC / 4u];
        e.dpb_addr   = regs_[kRegEncDpbAddr / 4u];
        e.dpb_size   = regs_[kRegAllocatedDpb / 4u];
        e.i_period   = regs_[kRegIPeriod / 4u];
        e.entropy    = regs_[kRegEntropyControl / 4u];
        e.deblocking = regs_[kRegDeblocking / 4u];
        e.rc_config  = regs_[kRegEncRcConfig / 4u];
        e.p_qp       = regs_[kRegPFrameQp / 4u];
        e.mslice_enable   = regs_[kRegMsliceEnable / 4u];
        e.mslice_sel      = regs_[kRegMsliceSel / 4u];
        e.mslice_mb       = regs_[kRegMsliceMb / 4u];
        e.mslice_byte     = regs_[kRegMsliceByte / 4u];
        e.metadata_input  = regs_[kRegMetadataInput / 4u];
        e.cir             = regs_[kRegCirMbNum / 4u];
        e.ext_control     = regs_[kRegExtEncControl / 4u];
        e.param_change    = regs_[kRegEncParamChange / 4u];
        e.metadata_enable = regs_[kRegMetadataEnable / 4u];
        return e;
    }

    void RaiseBufferFull(uint32_t channel, const Msm8255VidcEncodeResult& r) {
        LOG(Periph, "[VIDC] channel %u output of %u bytes does not fit the buffer 0x%08X-0x%08X\n", channel, r.needed,
            regs_[kRegExtBufStart / 4u], regs_[kRegExtBufEnd / 4u]);
        Raise(kIntrBufferFull);
    }

    void Raise(uint32_t flag) {
        regs_[kRegIntStatus / 4u] = (regs_[kRegIntStatus / 4u] | flag) & kIntrFlagsMask;
        PublishLine();
    }

    void ResetState() {
        regs_.fill(0u);
        sw_reset_held_ = false;
        open_channels_ = 0u;
        channel_std_sel_.fill(0u);
        emu_.Get<Msm8255VidcEncoder>().Reset();
        emu_.Get<Msm8255VidcDecoder>().Reset();
    }

    void PublishLine() {
        auto&      vic     = emu_.Get<IrqController>();
        const bool enabled = regs_[kRegIntOff / 4u] == 0u;
        if (enabled && (regs_[kRegIntStatus / 4u] & regs_[kRegIntEnable / 4u]) != 0u) {
            vic.AssertIrq(kVicLine);
        } else {
            vic.DeAssertIrq(kVicLine);
        }
    }

    Msm8255ClockReset*                   clock_reset_ = nullptr;
    std::array<uint32_t, kRegisterWords> regs_{};
    bool                                 sw_reset_held_ = false;
    uint32_t                             open_channels_ = 0u;
    std::array<uint32_t, kChannelCount>  channel_std_sel_{};
};

}

REGISTER_SERVICE(Msm8255Vidc);

}
