#include "msm8255_diag_control_peer.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/cpu/emulated_memory.h>

#include <cstdint>

namespace cerfcore {

namespace {

constexpr uint32_t kCtrlHeaderBytes  = 8u;
constexpr uint32_t kCtrlVersionBytes = 4u;
constexpr uint32_t kCtrlMsgDtr       = 2u;
constexpr uint32_t kCtrlMsgDiagMode  = 3u;
constexpr uint32_t kCtrlDataBytes    = 36u;
constexpr uint32_t kCtrlVersion      = 1u;

}

bool Msm8255DiagControlPeer::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

uint32_t Msm8255DiagControlPeer::AnswerPacket(uint32_t in_pa, uint32_t len, uint32_t,
                                              uint32_t) {
    if (len < kCtrlHeaderBytes + kCtrlVersionBytes) {
        emu_.Get<Fatal>().Die(
            "msm8255 diag control peer: a %u-byte control packet is short of its "
            "%u-byte header and version", len, kCtrlHeaderBytes + kCtrlVersionBytes);
    }
    uint8_t head[kCtrlHeaderBytes + kCtrlVersionBytes] = {};
    emu_.Get<EmulatedMemory>().CopyOut(in_pa, head, sizeof(head));
    const uint32_t type     = cerf::le::U32(head, 0u);
    const uint32_t data_len = cerf::le::U32(head, 4u);
    const uint32_t version  = cerf::le::U32(head, kCtrlHeaderBytes);
    if (data_len != len - kCtrlHeaderBytes) {
        emu_.Get<Fatal>().Die(
            "msm8255 diag control peer: control message type %u declares %u data bytes "
            "in a %u-byte packet", type, data_len, len);
    }
    if ((type != kCtrlMsgDtr && type != kCtrlMsgDiagMode) || data_len != kCtrlDataBytes ||
        version != kCtrlVersion) {
        emu_.Get<Fatal>().Die(
            "msm8255 diag control peer: control message type %u version %u with %u data "
            "bytes is not modeled", type, version, data_len);
    }
    LOG(SocModem, "msm8255 diag control peer: control message type %u\n", type);
    return 0u;
}

REGISTER_SERVICE(Msm8255DiagControlPeer);

}
