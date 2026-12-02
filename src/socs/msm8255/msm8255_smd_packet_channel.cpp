#include "msm8255_smd_packet_channel.h"

#include "msm8255_smd_queued_message.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kSmdPacketHeaderBytes = 20u;

}

bool Msm8255SmdPacketChannel::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

uint32_t Msm8255SmdPacketChannel::Answer(Msm8255SmdPacketConsumer& consumer, uint32_t in_pa,
                                         uint32_t in_avail, uint32_t ring_bytes,
                                         uint32_t out_pa, uint32_t out_cap,
                                         uint32_t& consumed) {
    consumed = 0u;
    if (in_avail < kSmdPacketHeaderBytes) return 0u;

    auto& mem = emu_.Get<EmulatedMemory>();
    uint8_t hdr[kSmdPacketHeaderBytes] = {};
    mem.CopyOut(in_pa, hdr, kSmdPacketHeaderBytes);
    const uint32_t len = cerf::le::U32(hdr, 0u);
    if (!emu_.Get<Msm8255SmdQueuedMessage>().Complete("smd packet channel",
                                                      kSmdPacketHeaderBytes, len, in_avail,
                                                      ring_bytes)) {
        return 0u;
    }

    if (out_cap < kSmdPacketHeaderBytes) {
        emu_.Get<Fatal>().Die(
            "msm8255 smd packet channel: an smd packet reply needs its %u-byte header "
            "and the window at 0x%08X has %u", kSmdPacketHeaderBytes, out_pa,
            out_cap);
    }
    const uint32_t reply = consumer.AnswerPacket(in_pa + kSmdPacketHeaderBytes, len,
                                                 out_pa + kSmdPacketHeaderBytes,
                                                 out_cap - kSmdPacketHeaderBytes);
    consumed = kSmdPacketHeaderBytes + len;
    if (reply == 0u) return 0u;

    uint8_t out_hdr[kSmdPacketHeaderBytes] = {};
    cerf::le::Put32(out_hdr, reply);
    mem.CopyIn(out_pa, out_hdr, kSmdPacketHeaderBytes);
    return kSmdPacketHeaderBytes + reply;
}

REGISTER_SERVICE(Msm8255SmdPacketChannel);

}
