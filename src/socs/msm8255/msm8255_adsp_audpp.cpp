#include "msm8255_adsp.h"
#include "msm8255_adsp_filters.h"
#include "msm8255_adsp_host_pcm.h"
#include "msm8255_adsp_image.h"
#include "msm8255_adsp_streams.h"
#include "msm8255_adsp_task.h"
#include "msm8255_audio_mixer.h"
#include "msm8255_reg_fields.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint32_t kQueueCmd1 = 10u;
constexpr uint32_t kQueueCmd2 = 11u;
constexpr uint32_t kQueueCmd3 = 12u;

constexpr uint32_t kOffCmdId  = 0u;
constexpr uint32_t kOffStream = 1u;

constexpr uint32_t kCmdCfg    = 0x0004u;
constexpr uint32_t kOffCfg    = 1u;
constexpr uint32_t kCfgSleep  = 0x0000u;
constexpr uint32_t kCfgEnable = 0xFFFFu;

constexpr uint32_t kCmdCfgDecType = 0x0001u;
constexpr uint32_t kOffDecCfg     = 2u;
constexpr uint32_t kOffDecDmMode  = 3u;
constexpr uint32_t kDecCfgUpdate  = 0x8000u;
constexpr uint32_t kDecCfgEnable  = 0x4000u;
constexpr uint32_t kDecDmModeNone = 0x0000u;
constexpr std::array<uint32_t, 19> kGuestDecTypes = {
    0u, 1u, 2u, 3u, 4u, 5u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u, 17u, 18u, 19u,
};

constexpr uint32_t kCmdDecCtrl = 0x0002u;
constexpr uint32_t kOffDecCtrl = 2u;
constexpr uint32_t kCtrlUpdate = 0x8000u;
constexpr uint32_t kCtrlPause  = 0x4000u;
constexpr uint32_t kCtrlFlush  = 0x2000u;

constexpr uint32_t kCmdAvsync         = 0x0003u;
constexpr uint32_t kOffAvsyncInterval = 2u;
constexpr uint32_t kOffAvsyncSamples  = 3u;
constexpr uint32_t kOffAvsyncBytes    = 6u;
constexpr uint32_t kCmdQueryAvsync    = 0x0006u;

constexpr uint32_t kCmdRoutingMode = 0x0007u;
constexpr uint32_t kOffRouteMode   = 2u;

constexpr uint32_t kCmdMixerGapless = 0x0009u;

constexpr uint32_t kCmdCfgAdecParams = 0x0000u;
constexpr uint32_t kOffAdecLength    = 2u;
constexpr uint32_t kOffAdecReserved  = 3u;
constexpr uint32_t kOffAdecRate      = 4u;
constexpr uint32_t kAdecReserved     = 0x0000u;

constexpr uint32_t kCmdSoftStep        = 0x0003u;
constexpr uint32_t kOffSoftStepTarget  = 1u;
constexpr uint32_t kOffSoftStepId      = 2u;
constexpr uint32_t kOffSoftStepControl = 3u;
constexpr uint32_t kSoftStepControlMax = 3u;

constexpr uint32_t kCmdCfgObjectParams = 0x0000u;
constexpr uint32_t kOffObjTarget       = 1u;
constexpr uint32_t kOffObjStreamId     = 2u;
constexpr uint32_t kOffObjCfg          = 3u;
constexpr uint32_t kOffObjType         = 4u;
constexpr uint32_t kOffObjVolume       = 5u;
constexpr uint32_t kOffObjPan          = 6u;
constexpr uint32_t kObjCfgUpdate       = 0x8000u;
constexpr uint32_t kObjTypeVolumePan   = 0u;
constexpr uint32_t kObjTypeEqualizer   = 2u;
constexpr std::array<uint32_t, 11> kObjTypesWithoutModel = {1u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 15u, 16u};

constexpr uint32_t kTargetCopp = 0x0000u;
constexpr uint32_t kTargetPopp = 0xFFFFu;

constexpr uint32_t kMsgStatus      = 0x0001u;
constexpr uint32_t kStatusSleep    = 0x0000u;
constexpr uint32_t kStatusInit     = 0x0001u;
constexpr uint32_t kStatusPlay     = 0x0003u;
constexpr uint32_t kReasonNone     = 0x0000u;
constexpr uint32_t kMsgAvsync      = 0x0005u;
constexpr uint32_t kMsgCfg         = 0x0007u;
constexpr uint32_t kMsgEnaEna      = 0xFFFFu;
constexpr uint32_t kMsgEnaDis      = 0x0000u;
constexpr uint32_t kMsgRoutingAck  = 0x0009u;
constexpr uint32_t kMsgFlushAck    = 0x000Au;
constexpr uint32_t kMsgSoftStepAck = 0x000Cu;

constexpr uint32_t kCounterWords    = 3u;
constexpr uint32_t kCounterTopShift = 32u;

constexpr uint32_t kDecoders    = Msm8255AdspStreams::kCount;
constexpr uint32_t kParamsWords = kMsm8255AdspMaxCommandWords;

class Msm8255AdspAudpp : public Service, public Msm8255AdspTask {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        streams_ = &emu_.Get<Msm8255AdspStreams>();
        filters_ = &emu_.Get<Msm8255AdspFilters>();
        mixer_   = &emu_.Get<Msm8255AudioMixer>();
        host_pcm_ = &emu_.Get<Msm8255AdspHostPcm>();
        emu_.Get<Msm8255Adsp>().RegisterTask(this);
    }

    uint32_t Module() const override { return kMsm8255AdspModuleAudPp; }

    void Reset() override {
        streams_->Reset();
        filters_->Reset();
        host_pcm_->Reset();
    }

    void Command(const Msm8255AdspCommand& command) override {
        const uint32_t cmd_id = command.words[kOffCmdId];
        LOG(SocIis, "msm8255 adsp audpp: command 0x%04X on queue %u words %04X %04X %04X %04X %04X\n", cmd_id,
            command.queue, command.words[1], command.words[2], command.words[3], command.words[4], command.words[5]);
        if (command.queue == kQueueCmd1) {
            switch (cmd_id) {
            case kCmdCfg:          Cfg(command); return;
            case kCmdCfgDecType:   CfgDecType(command); return;
            case kCmdDecCtrl:      DecCtrl(command); return;
            case kCmdAvsync:       Avsync(command); return;
            case kCmdQueryAvsync:  QueryAvsync(command); return;
            case kCmdRoutingMode:  RoutingMode(command); return;
            case kCmdMixerGapless: MixerGapless(command); return;
            default: break;
            }
        } else if (command.queue == kQueueCmd2) {
            switch (cmd_id) {
            case kCmdCfgAdecParams: CfgAdecParams(command); return;
            case kCmdSoftStep:      SoftStep(command); return;
            default: break;
            }
        } else if (command.queue == kQueueCmd3 && cmd_id == kCmdCfgObjectParams) {
            CfgObjectParams(command);
            return;
        }
        emu_.Get<Fatal>().Die("msm8255 adsp audpp: command 0x%04X on queue %u is not modeled",
                              cmd_id, command.queue);
    }

    void SaveState(StateWriter& w) override {
        streams_->SaveState(w);
        filters_->SaveState(w);
        mixer_->SaveState(w);
        host_pcm_->SaveState(w);
    }

    void RestoreState(StateReader& r) override {
        streams_->RestoreState(r);
        filters_->RestoreState(r);
        mixer_->RestoreState(r);
        host_pcm_->RestoreState(r);
    }

private:
    void Post(uint32_t msg_id, const std::vector<uint32_t>& payload) {
        emu_.Get<Msm8255Adsp>().PostMessage(Module(), msg_id, kMsm8255AdspWidth16, payload);
    }

    uint32_t EnabledStream(const Msm8255AdspCommand& command, const char* what) {
        const uint32_t stream = command.words[kOffStream];
        if (stream >= kDecoders || !streams_->Stream(stream).enabled) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: %s for stream %u, which has no enabled decoder, is not modeled",
                                  what, stream);
        }
        return stream;
    }

    void Cfg(const Msm8255AdspCommand& command) {
        const uint32_t cfg = command.words[kOffCfg];
        if (cfg != kCfgSleep && cfg != kCfgEnable) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: AUDPP_CMD_CFG 0x%04X is not modeled", cfg);
        }
        Post(kMsgCfg, {cfg == kCfgEnable ? kMsgEnaEna : kMsgEnaDis});
    }

    void CfgDecType(const Msm8255AdspCommand& command) {
        const uint32_t stream = command.words[kOffStream];
        const uint32_t cfg    = command.words[kOffDecCfg];
        const uint32_t type   = cfg & ~(kDecCfgUpdate | kDecCfgEnable);
        const bool enable     = (cfg & kDecCfgEnable) != 0u;
        const bool known_type = enable ? std::find(kGuestDecTypes.begin(), kGuestDecTypes.end(), type) !=
                                             kGuestDecTypes.end()
                                       : type == 0u;
        if (stream >= kDecoders || (cfg & kDecCfgUpdate) == 0u || !known_type ||
            command.words[kOffDecDmMode] != kDecDmModeNone) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audpp: AUDPP_CMD_CFG_DEC_TYPE for stream %u with cfg 0x%04X dm_mode 0x%04X is not modeled",
                stream, cfg, command.words[kOffDecDmMode]);
        }
        streams_->SetDecoder(stream, enable, type);
        if (!enable) {
            Post(kMsgStatus, {stream, kStatusSleep, kReasonNone});
            return;
        }
        Post(kMsgStatus, {stream, kStatusInit, kReasonNone});
        Post(kMsgStatus, {stream, kStatusPlay, kReasonNone});
    }

    void DecCtrl(const Msm8255AdspCommand& command) {
        const uint32_t stream = EnabledStream(command, "AUDPP_CMD_DEC_CTRL");
        const uint32_t ctrl = command.words[kOffDecCtrl];
        if ((ctrl & kCtrlUpdate) == 0u || (ctrl & ~(kCtrlUpdate | kCtrlPause | kCtrlFlush)) != 0u) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: AUDPP_CMD_DEC_CTRL 0x%04X for stream %u is not modeled",
                                  ctrl, stream);
        }
        streams_->SetPaused(stream, (ctrl & kCtrlPause) != 0u);
        if ((ctrl & kCtrlFlush) != 0u) {
            Post(kMsgFlushAck, {stream});
            streams_->Flush(stream);
        }
    }

    void Avsync(const Msm8255AdspCommand& command) {
        const uint32_t stream = EnabledStream(command, "AUDPP_CMD_AVSYNC");
        streams_->SetAvsync(stream, command.words[kOffAvsyncInterval], command.Field(kOffAvsyncSamples, kCounterWords),
                            command.Field(kOffAvsyncBytes, kCounterWords));
    }

    static uint32_t CounterTop(uint64_t counter) {
        return msm8255_reg_fields::Low(static_cast<uint32_t>(counter >> kCounterTopShift));
    }

    void QueryAvsync(const Msm8255AdspCommand& command) {
        const Msm8255AdspStream& s = streams_->Stream(EnabledStream(command, "AUDPP_CMD_QUERY_AVSYNC"));
        Post(kMsgAvsync, {command.words[kOffStream],
                          CounterTop(s.samples), msm8255_reg_fields::High(static_cast<uint32_t>(s.samples)),
                          msm8255_reg_fields::Low(static_cast<uint32_t>(s.samples)), CounterTop(s.bytes),
                          msm8255_reg_fields::High(static_cast<uint32_t>(s.bytes)),
                          msm8255_reg_fields::Low(static_cast<uint32_t>(s.bytes)),
                          s.params[kOffAdecRate]});
    }

    void RoutingMode(const Msm8255AdspCommand& command) {
        const uint32_t stream = EnabledStream(command, "AUDPP_CMD_ROUTING_MODE");
        const uint32_t mode = command.words[kOffRouteMode];
        if (mode != kMsm8255AdspRouteFtrt && mode != kMsm8255AdspRouteRt) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: AUDPP_CMD_ROUTING_MODE %u for object %u is not modeled",
                                  mode, stream);
        }
        streams_->SetRouting(stream, mode);
        Post(kMsgRoutingAck, {stream, mode});
    }

    void MixerGapless(const Msm8255AdspCommand& command) {
        const uint32_t stream = command.words[kOffStream];
        if (stream >= kDecoders) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: the mixer gapless command for stream %u is not modeled",
                                  stream);
        }
    }

    void CfgAdecParams(const Msm8255AdspCommand& command) {
        const uint32_t stream = EnabledStream(command, "AUDPP_CMD_CFG_ADEC_PARAMS");
        const uint32_t length = command.words[kOffAdecLength];
        if (streams_->Stream(stream).configured || length > kParamsWords ||
            command.words[kOffAdecReserved] != kAdecReserved) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audpp: AUDPP_CMD_CFG_ADEC_PARAMS for stream %u (%u words, reserved 0x%04X) is not modeled",
                stream, length, command.words[kOffAdecReserved]);
        }
        streams_->SetParams(stream, command.words.data(), length);
    }

    void SoftStep(const Msm8255AdspCommand& command) {
        const uint32_t target  = command.words[kOffSoftStepTarget];
        const uint32_t id      = command.words[kOffSoftStepId];
        const uint32_t control = command.words[kOffSoftStepControl];
        const bool acked = target == kTargetPopp && control != 0u;
        if ((target != kTargetPopp && target != kTargetCopp) || control > kSoftStepControlMax ||
            (target == kTargetCopp && control != 0u) || (acked && id >= kDecoders)) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audpp: the soft-step command for target 0x%04X id %u control %u is not modeled",
                target, id, control);
        }
        if (acked) Post(kMsgSoftStepAck, {target, id, control});
    }

    void CfgObjectParams(const Msm8255AdspCommand& command) {
        const uint32_t target = command.words[kOffObjTarget];
        if ((target != kTargetCopp && target != kTargetPopp) || command.words[kOffObjCfg] != kObjCfgUpdate) {
            emu_.Get<Fatal>().Die(
                "msm8255 adsp audpp: AUDPP_CMD_CFG_OBJECT_PARAMS for target 0x%04X with cfg 0x%04X is not modeled",
                target, command.words[kOffObjCfg]);
        }
        const uint32_t type = command.words[kOffObjType];
        if (std::find(kObjTypesWithoutModel.begin(), kObjTypesWithoutModel.end(), type) !=
            kObjTypesWithoutModel.end()) {
            LOG(SocIis, "msm8255 adsp audpp: object type %u on target 0x%04X stream %u has no modeled effect\n", type,
                target, command.words[kOffObjStreamId]);
            return;
        }
        if (type != kObjTypeVolumePan && type != kObjTypeEqualizer) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: object type %u on target 0x%04X is not modeled", type, target);
        }
        const uint32_t object = ObjectTarget(command);
        if (type == kObjTypeEqualizer) {
            filters_->ConfigureEqualizer(object, command);
            return;
        }
        const uint32_t volume = command.words[kOffObjVolume];
        const int32_t  pan    = static_cast<int16_t>(command.words[kOffObjPan]);
        if (object == Msm8255AdspFilters::kCoppTarget) {
            streams_->SetDeviceGain(volume, pan);
            return;
        }
        streams_->SetGain(object, volume, pan);
    }

    uint32_t ObjectTarget(const Msm8255AdspCommand& command) {
        if (command.words[kOffObjTarget] == kTargetCopp) return Msm8255AdspFilters::kCoppTarget;
        const uint32_t stream = command.words[kOffObjStreamId];
        if (stream >= kDecoders) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpp: object type %u for stream %u is not modeled",
                                  command.words[kOffObjType], stream);
        }
        return stream;
    }

    Msm8255AdspStreams* streams_ = nullptr;
    Msm8255AdspFilters* filters_ = nullptr;
    Msm8255AdspHostPcm* host_pcm_ = nullptr;
    Msm8255AudioMixer*  mixer_   = nullptr;
};

}

REGISTER_SERVICE(Msm8255AdspAudpp);

}
