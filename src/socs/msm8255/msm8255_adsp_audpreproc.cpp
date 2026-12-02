#include "msm8255_adsp.h"
#include "msm8255_adsp_image.h"
#include "msm8255_adsp_task.h"
#include "msm8255_reg_fields.h"
#include "msm8255_audrec_control.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

#include <array>
#include <cstdint>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint32_t kQueueAudRecCmd = 35u;

constexpr uint32_t kOffCmdId  = 0u;
constexpr uint32_t kOffStream = 1u;

constexpr uint32_t kCmdEncCfg      = 0x0000u;
constexpr uint32_t kCmdParamCfg    = 0x0001u;
constexpr uint32_t kCmdRecordCfg   = 0x0002u;
constexpr uint32_t kCmdRoutingMode = 0x0003u;
constexpr uint32_t kCmdEncCfg2     = 0x0004u;

constexpr uint32_t kOffEncType     = 2u;
constexpr uint32_t kOffRecActivity = 2u;
constexpr uint32_t kOffRecSources  = 3u;
constexpr uint32_t kOffRecPipe     = 4u;
constexpr uint32_t kOffRouteMode   = 2u;

constexpr uint32_t kRecordingOn   = 0xFFFFu;
constexpr uint32_t kRecordingOff  = 0x0000u;
constexpr uint32_t kRouteModeFtrt = 1u;
constexpr uint32_t kRouteModeRt   = 2u;

constexpr uint32_t kQueuePreProcCmd = 18u;

constexpr uint32_t kCmdCfgAgc  = 0x0000u;
constexpr uint32_t kCmdCfgNs   = 0x0002u;
constexpr uint32_t kCmdCfgIir  = 0x0003u;
constexpr uint32_t kCmdCfgLvnv = 0x0006u;

constexpr uint32_t kAgcHalves  = 25u;
constexpr uint32_t kNsHalves   = 9u;
constexpr uint32_t kIirHalves  = 52u;
constexpr uint32_t kLvnvHalves = 7u;

constexpr uint32_t kOffAgcEnable  = 3u;
constexpr uint32_t kOffNsEcMode   = 2u;
constexpr uint32_t kOffIirActive  = 2u;

constexpr uint32_t kPreProcTypeAgc = 0u;
constexpr uint32_t kPreProcTypeNs  = 1u;
constexpr uint32_t kPreProcTypeIir = 2u;

constexpr uint32_t kConfigEnabled  = 0xFFFFu;
constexpr uint32_t kConfigDisabled = 0x0000u;


constexpr uint32_t kMsgCmdCfgDone      = 0x0001u;
constexpr uint32_t kMsgEncCfgDone      = 0x0003u;
constexpr uint32_t kMsgEncParamCfgDone = 0x0004u;
constexpr uint32_t kMsgRecordCfgDone   = 0x0005u;
constexpr uint32_t kMsgRoutingModeDone = 0x0007u;

constexpr uint32_t kStreams          = 3u;
constexpr uint32_t kParamWordsCommon = 3u;
constexpr uint32_t kParamWordsV13k   = 4u;
constexpr uint32_t kParamWords       = kParamWordsV13k;

constexpr uint32_t kEncodeEnable  = 0x8000u;
constexpr uint32_t kEncTypeWav    = 0x00u;
constexpr uint32_t kEncTypeAac    = 0x01u;
constexpr uint32_t kEncTypeSbc    = 0x02u;
constexpr uint32_t kEncTypeAmrNb  = 0x03u;
constexpr uint32_t kEncTypeEvrc   = 0x04u;
constexpr uint32_t kEncTypeV13k   = 0x05u;
constexpr uint32_t kEncTypeG711   = 0x07u;
constexpr uint32_t kEncTypeFgv    = 0x08u;
constexpr uint32_t kEncTypeFgvWb  = 0x09u;
constexpr uint32_t kEncTypeExtWav = 0x0Fu;

constexpr uint32_t kCfgDoneUnknownField = 0u;

constexpr uint32_t kOffParamSampleRate = 0u;
constexpr uint32_t kOffParamStereoMode = 1u;
constexpr uint32_t kOffParamEncoderWord = 2u;

constexpr uint32_t kPreProcHalves = kIirHalves;

struct Stream {
    std::array<uint32_t, kPreProcHalves> agc  = {};
    std::array<uint32_t, kPreProcHalves> ns   = {};
    std::array<uint32_t, kPreProcHalves> iir  = {};
    std::array<uint32_t, kPreProcHalves> lvnv = {};
    uint32_t                          enc_type    = 0u;
    std::array<uint32_t, kParamWords> params      = {};
    uint32_t                          param_words = 0u;
    uint32_t                          route_mode  = 0u;
    uint32_t                          sources     = 0u;
    uint32_t                          pipe        = 0u;
    uint32_t                          recording   = 0u;
};

class Msm8255AdspAudpreproc : public Service, public Msm8255AdspTask {
public:
    using Service::Service;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetSocId() == SocId::Msm8255;
    }

    void OnReady() override { emu_.Get<Msm8255Adsp>().RegisterTask(this); }

    uint32_t Module() const override { return kMsm8255AdspModuleAudPreProc; }

    void Reset() override { streams_.fill(Stream{}); }

    void Command(const Msm8255AdspCommand& command) override {
        if (command.queue == kQueuePreProcCmd) {
            PreProcCommand(command);
            return;
        }
        const uint32_t cmd_id = command.words[kOffCmdId];
        if (command.queue == kQueueAudRecCmd && command.words[kOffStream] < kStreams) {
            Stream& s = streams_[command.words[kOffStream]];
            switch (cmd_id) {
            case kCmdEncCfg:
            case kCmdEncCfg2:     EncCfg(command, s); return;
            case kCmdParamCfg:    ParamCfg(command, s); return;
            case kCmdRecordCfg:   RecordCfg(command, s); return;
            case kCmdRoutingMode: RoutingMode(command, s); return;
            default: break;
            }
        }
        emu_.Get<Fatal>().Die("msm8255 adsp audpreproc: command 0x%04X on queue %u is not modeled",
                              cmd_id, command.queue);
    }

    void SaveState(StateWriter& w) override {
        for (const Stream& s : streams_) {
            w.Write("audpreproc_agc", s.agc);
            w.Write("audpreproc_ns", s.ns);
            w.Write("audpreproc_iir", s.iir);
            w.Write("audpreproc_lvnv", s.lvnv);
            w.Write("audpreproc_enc_type", s.enc_type);
            w.Write("audpreproc_params", s.params);
            w.Write("audpreproc_param_words", s.param_words);
            w.Write("audpreproc_route_mode", s.route_mode);
            w.Write("audpreproc_sources", s.sources);
            w.Write("audpreproc_pipe", s.pipe);
            w.Write("audpreproc_recording", s.recording);
        }
    }

    void RestoreState(StateReader& r) override {
        for (Stream& s : streams_) {
            r.Read("audpreproc_agc", s.agc);
            r.Read("audpreproc_ns", s.ns);
            r.Read("audpreproc_iir", s.iir);
            r.Read("audpreproc_lvnv", s.lvnv);
            r.Read("audpreproc_enc_type", s.enc_type);
            r.Read("audpreproc_params", s.params);
            r.Read("audpreproc_param_words", s.param_words);
            r.Read("audpreproc_route_mode", s.route_mode);
            r.Read("audpreproc_sources", s.sources);
            r.Read("audpreproc_pipe", s.pipe);
            r.Read("audpreproc_recording", s.recording);
        }
    }

private:
    void PreProcCommand(const Msm8255AdspCommand& command) {
        for (const Stream& s : streams_) {
            if (s.route_mode == kRouteModeFtrt) {
                emu_.Get<Fatal>().Die("msm8255 adsp audpreproc: preprocessing queue word 0x%08X with a "
                                      "non-tunnel stream is not modeled",
                                      command.words[0]);
            }
        }
        const uint32_t cmd_id = msm8255_reg_fields::Low(command.words[0]);
        const uint32_t stream = msm8255_reg_fields::High(command.words[0]);
        if (stream < kStreams) {
            Stream& s = streams_[stream];
            switch (cmd_id) {
            case kCmdCfgAgc:
                Unpack(command, kAgcHalves, s.agc);
                CfgDone(stream, kPreProcTypeAgc, s.agc[kOffAgcEnable]);
                return;
            case kCmdCfgNs:
                Unpack(command, kNsHalves, s.ns);
                CfgDone(stream, kPreProcTypeNs, s.ns[kOffNsEcMode]);
                return;
            case kCmdCfgIir:
                Unpack(command, kIirHalves, s.iir);
                CfgDone(stream, kPreProcTypeIir, s.iir[kOffIirActive]);
                return;
            case kCmdCfgLvnv:
                Unpack(command, kLvnvHalves, s.lvnv);
                return;
            default: break;
            }
        }
        emu_.Get<Fatal>().Die("msm8255 adsp audpreproc: preprocessing command 0x%04X for stream %u is not modeled",
                              cmd_id, stream);
    }

    static void Unpack(const Msm8255AdspCommand& command, uint32_t halves,
                       std::array<uint32_t, kPreProcHalves>& out) {
        out.fill(0u);
        for (uint32_t i = 0; i < halves; ++i) {
            const uint32_t word = command.words[i / 2u];
            out[i] = (i % 2u) ? msm8255_reg_fields::High(word) : msm8255_reg_fields::Low(word);
        }
    }

    void CfgDone(uint32_t stream, uint32_t type, uint32_t enable) {
        Reply(kMsgCmdCfgDone,
              {stream, type, kCfgDoneUnknownField, enable != 0u ? kConfigEnabled : kConfigDisabled});
    }

    uint32_t EncoderParamWords(uint32_t enc_type) const {
        switch (enc_type & ~kEncodeEnable) {
        case kEncTypeWav:
        case kEncTypeAac:
        case kEncTypeSbc:
        case kEncTypeAmrNb:
        case kEncTypeEvrc:
        case kEncTypeG711:
        case kEncTypeFgv:
        case kEncTypeFgvWb:
        case kEncTypeExtWav: return kParamWordsCommon;
        case kEncTypeV13k:   return kParamWordsV13k;
        default: break;
        }
        emu_.Get<Fatal>().Die("msm8255 adsp audpreproc: encoder type 0x%04X has no modeled parameters", enc_type);
    }

    void Reply(uint32_t msg_id, const std::vector<uint32_t>& payload) {
        emu_.Get<Msm8255Adsp>().PostMessage(kMsm8255AdspModuleAudPreProc, msg_id, kMsm8255AdspWidth16, payload);
    }

    void EncCfg(const Msm8255AdspCommand& command, Stream& s) {
        s.enc_type = command.words[kOffEncType];
        if ((s.enc_type & kEncodeEnable) == 0u) emu_.Get<Msm8255AudrecControl>().StopRecording(command.words[kOffStream]);
        Reply(kMsgEncCfgDone, {command.words[kOffStream], s.enc_type});
    }

    void ParamCfg(const Msm8255AdspCommand& command, Stream& s) {
        const uint32_t words = EncoderParamWords(s.enc_type);
        s.params.fill(0u);
        for (uint32_t i = 0; i < words; ++i) s.params[i] = command.words[kOffStream + 1u + i];
        s.param_words = words;
        Reply(kMsgEncParamCfgDone, {command.words[kOffStream]});
    }

    void RecordCfg(const Msm8255AdspCommand& command, Stream& s) {
        const uint32_t activity = command.words[kOffRecActivity];
        if (activity != kRecordingOn && activity != kRecordingOff) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpreproc: record activity 0x%04X", activity);
        }
        const uint32_t stream = command.words[kOffStream];
        s.recording = activity;
        s.sources   = command.words[kOffRecSources];
        s.pipe      = command.words[kOffRecPipe];
        auto& recorder = emu_.Get<Msm8255AudrecControl>();
        if (activity == kRecordingOn) {
            recorder.StartRecording(stream, Msm8255AudrecEncoding{s.enc_type, s.params[kOffParamSampleRate],
                                                                  s.params[kOffParamStereoMode],
                                                                  s.params[kOffParamEncoderWord]});
        } else {
            recorder.StopRecording(stream);
        }
        Reply(kMsgRecordCfgDone, {stream});
    }

    void RoutingMode(const Msm8255AdspCommand& command, Stream& s) {
        const uint32_t mode = command.words[kOffRouteMode];
        if (mode != kRouteModeFtrt && mode != kRouteModeRt) {
            emu_.Get<Fatal>().Die("msm8255 adsp audpreproc: routing mode %u", mode);
        }
        s.route_mode = mode;
        Reply(kMsgRoutingModeDone, {command.words[kOffStream], mode});
    }

    std::array<Stream, kStreams> streams_{};
};

}

REGISTER_SERVICE(Msm8255AdspAudpreproc);

}
