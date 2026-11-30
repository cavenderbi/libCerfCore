#include "msm8255_cm_clients.h"

#include "msm8255_id.h"
#include "msm8255_modem_callbacks.h"
#include "msm8255_oncrpc_codec.h"
#include "msm8255_rpcrouter_wire.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace cerfcore {

namespace {

constexpr uint32_t kCmCbProg       = 0x31000000u;
constexpr uint32_t kCmCbVers       = 0x002D0002u;
constexpr uint32_t kCbProcCmd      = 2u;
constexpr uint32_t kCmdNoErr       = 0u;
constexpr uint32_t kResidentClient = 0u;
constexpr uint32_t kRegTypeReg     = 0u;
constexpr uint32_t kRegTypeDereg   = 1u;
constexpr uint32_t kRegWords       = 6u;
constexpr uint32_t kEventsStored   = kMsm8255CmEventWords * 64u;

}

bool Msm8255CmClients::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

void Msm8255CmClients::OnReady() {
    Reset();
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) { Reset(); });
}

void Msm8255CmClients::Reset() {
    clients_.Clear();
    clients_.AddResident(kResidentClient);
}

Msm8255CmClient* Msm8255CmClients::Issue(uint32_t self_pid, const Msm8255RpcEndpoint& source) {
    Msm8255CmClient* c = clients_.Issue();
    if (!c) return nullptr;
    c->self_pid = self_pid;
    c->dest     = source;
    return c;
}

Msm8255CmClient* Msm8255CmClients::Find(uint32_t id) {
    return clients_.Find(id);
}

bool Msm8255CmClients::Remove(uint32_t id) {
    return clients_.Remove(id);
}

uint32_t Msm8255CmClients::LastId() const {
    return clients_.LastId();
}

Msm8255CmClient* Msm8255CmClients::Register(const Msm8255RpcServer& server,
                                            Msm8255CmEventClass cls, uint32_t proc,
                                            const std::vector<uint32_t>& w, uint32_t self_pid,
                                            const Msm8255RpcEndpoint& source) {
    emu_.Get<Msm8255OncrpcCodec>().RequireArgWords(server, proc, w, kRegWords);
    if ((w[2] != kRegTypeReg && w[2] != kRegTypeDereg) || w[3] > w[4] || w[4] >= kEventsStored) {
        emu_.Get<Fatal>().Die(
            "msm8255 cm clients: procedure %u registration type %u for events %u..%u is not "
            "modeled", proc, w[2], w[3], w[4]);
    }
    Msm8255CmClient* c = clients_.Find(w[0]);
    if (!c) return nullptr;
    const bool reg = w[2] == kRegTypeReg;
    for (uint32_t e = w[3]; e <= w[4]; ++e) {
        uint64_t&      word = c->events[cls * kMsm8255CmEventWords + e / 64u];
        const uint64_t bit  = 1ull << (e % 64u);
        word = reg ? (word | bit) : (word & ~bit);
    }
    if (!reg) return c;
    c->event_cb[cls] = w[1];
    c->error_cb[cls] = w[5];
    c->self_pid      = self_pid;
    c->dest          = source;
    return c;
}

void Msm8255CmClients::ReleaseEndpoint(const Msm8255RpcEndpoint& endpoint) {
    for (Msm8255CmClient& c : clients_.Clients()) {
        if (c.dest != endpoint) continue;
        std::fill(std::begin(c.event_cb), std::end(c.event_cb), kRpcNoCallback);
        std::fill(std::begin(c.error_cb), std::end(c.error_cb), kRpcNoCallback);
    }
}

void Msm8255CmClients::QueueCommandCallback(uint32_t cmd_cb, uint32_t data, uint32_t cmd,
                                            uint32_t self_pid, const Msm8255RpcEndpoint& source) {
    if (cmd_cb == kRpcNoCallback) return;
    emu_.Get<Msm8255ModemCallbacks>().Queue(Msm8255ModemCallback{
        kCmCbProg, kCmCbVers, kMsm8255CmCallbackClientCid, kCbProcCmd, self_pid, source,
        {cmd_cb, data, cmd, kCmdNoErr}, {}, 0u, 0});
}

void Msm8255CmClients::QueueEvent(const Msm8255CmClient& c, Msm8255CmEventClass cls,
                                  uint32_t cb_proc, uint32_t event,
                                  const std::vector<uint32_t>& info) {
    if (c.active == 0u || c.event_cb[cls] == kRpcNoCallback ||
        (c.events[cls * kMsm8255CmEventWords + event / 64u] & (1ull << (event % 64u))) == 0u) {
        return;
    }
    std::vector<uint32_t> args = {c.event_cb[cls], event, kXdrTrue};
    args.insert(args.end(), info.begin(), info.end());
    emu_.Get<Msm8255ModemCallbacks>().Queue(Msm8255ModemCallback{
        kCmCbProg, kCmCbVers, kMsm8255CmCallbackClientCid, cb_proc, c.self_pid, c.dest,
        std::move(args), {}, 0u, 0});
}

void Msm8255CmClients::QueueEventToAll(Msm8255CmEventClass cls, uint32_t cb_proc, uint32_t event,
                                       const std::vector<uint32_t>& info) {
    for (const Msm8255CmClient& c : clients_.Clients()) QueueEvent(c, cls, cb_proc, event, info);
}

void Msm8255CmClients::SaveState(StateWriter& w) {
    clients_.Save(w, "cm");
}

void Msm8255CmClients::RestoreState(StateReader& r) {
    clients_.Restore(r, "cm");
}

REGISTER_SERVICE(Msm8255CmClients);

}
