#include "../../peripherals/intel_sa1111/sa1111_audio_switch.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/callback_list.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/hibernation.h>
#include "../../socs/sa11xx/sa11xx_ppc.h"
#include "hp_jornada_700_family_id.h"

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kMicrophonePin = 1u << 3;
constexpr uint32_t kSpeakerPin    = 1u << 4;

class HpJornada700AudioSwitch : public Sa1111AudioSwitch {
public:
    using Sa1111AudioSwitch::Sa1111AudioSwitch;

    bool ShouldRegister() override {
        return emu_.Get<BoardContext>().GetBoardFamilyId() == BoardFamilyId::HpJornada700;
    }

    void OnReady() override {
        ppc_ = &emu_.Get<Sa11xxPpc>();
        ppc_->RegisterOutputListener([this] { NoteChange(); });
        emu_.Get<Hibernation>().RegisterPostRestoreListener([this] { NoteChange(); });
    }

    bool SpeakerOn() const override { return (ppc_->LcdPinsDrivenLow() & kSpeakerPin) != 0u; }
    bool MicrophoneOn() const override { return (ppc_->LcdPinsDrivenHigh() & kMicrophonePin) != 0u; }
    void RegisterChangeListener(std::function<void()> fn) override { listeners_.Add(std::move(fn)); }

private:
    void NoteChange() {
        const bool speaker    = SpeakerOn();
        const bool microphone = MicrophoneOn();
        if (speaker == speaker_ && microphone == microphone_) return;
        speaker_    = speaker;
        microphone_ = microphone;
        LOG(Periph, "[J720AUDIO] speaker %s, microphone %s\n", speaker ? "on" : "off", microphone ? "on" : "off");
        listeners_.Call();
    }

    Sa11xxPpc*     ppc_        = nullptr;
    CallbackList<> listeners_;
    bool           speaker_    = false;
    bool           microphone_ = false;
};

}

REGISTER_SERVICE_AS(HpJornada700AudioSwitch, Sa1111AudioSwitch);

}
