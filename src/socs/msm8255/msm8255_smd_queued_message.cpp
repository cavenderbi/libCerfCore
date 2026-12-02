#include "msm8255_smd_queued_message.h"

#include "msm8255_smd_stage.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>

#include <cstdint>

namespace cerfcore {

namespace {

constexpr int64_t kAppsWriterSlackBytes = 4;

}

bool Msm8255SmdQueuedMessage::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

bool Msm8255SmdQueuedMessage::Complete(const char* channel, uint32_t header_bytes,
                                       uint32_t payload_bytes, uint32_t in_avail,
                                       uint32_t ring_bytes) const {
    const int64_t message_bytes = int64_t{header_bytes} + payload_bytes;
    const int64_t queued_max    = int64_t{ring_bytes} - kAppsWriterSlackBytes;
    if (message_bytes > queued_max) {
        emu_.Get<Fatal>().Die(
            "msm8255 %s: a %lld-byte message exceeds the %lld bytes the apps writer "
            "keeps queued in a %u-byte fifo", channel,
            static_cast<long long>(message_bytes), static_cast<long long>(queued_max),
            ring_bytes);
    }
    if (message_bytes > int64_t{Msm8255SmdStage::ReadCapacity()}) {
        emu_.Get<Fatal>().Die(
            "msm8255 %s: a %lld-byte message exceeds the %u-byte read stage", channel,
            static_cast<long long>(message_bytes), Msm8255SmdStage::ReadCapacity());
    }
    return int64_t{in_avail} >= message_bytes;
}

REGISTER_SERVICE(Msm8255SmdQueuedMessage);

}
