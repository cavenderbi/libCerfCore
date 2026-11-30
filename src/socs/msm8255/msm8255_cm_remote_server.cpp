#include "msm8255_cm_calls.h"
#include "msm8255_cm_clients.h"
#include "msm8255_oncrpc_codec.h"
#include "msm8255_rpc_server.h"
#include "msm8255_rpc_server_registry.h"
#include "msm8255_rpcrouter_wire.h"

#include <cerfcore/boards/board_context.h>
#include "msm8255_id.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

#include <cstdint>
#include <iterator>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint32_t kCmProg        = 0x30000000u;
constexpr uint32_t kCmVers        = 0x002D0001u;
constexpr uint32_t kCmCid         = 7u;

constexpr uint32_t kProcOprtMode     = 30u;
constexpr uint32_t kProcSysSelPref   = 31u;
constexpr uint32_t kProcPhInfoGet    = 36u;
constexpr uint32_t kProcSetDeltaFilters = 39u;
constexpr uint32_t kProcSsInfoGet    = 61u;
constexpr uint32_t kProcClientInit   = 99u;
constexpr uint32_t kProcClientRelease = 100u;
constexpr uint32_t kProcCallReg      = 101u;
constexpr uint32_t kProcPhReg        = 103u;
constexpr uint32_t kProcSsReg        = 105u;
constexpr uint32_t kProcInbandReg    = 107u;
constexpr uint32_t kProcSupsReg      = 115u;
constexpr uint32_t kProcClientAct    = 120u;
constexpr uint32_t kProcClientDeact  = 121u;
constexpr uint32_t kProcCallOrig     = 2u;
constexpr uint32_t kProcNumFill      = 142u;
constexpr uint32_t kProcStatsSetMask = 171u;
constexpr uint32_t kProcStatsReg     = 172u;

constexpr uint32_t kStatsModuleGsm   = 1u;
constexpr uint32_t kStatsModuleUmts  = 2u;

constexpr uint32_t kCbProcPhEvent = 17u;
constexpr uint32_t kCbProcSsEvent = 20u;

constexpr uint32_t kClientOk          = 0u;
constexpr uint32_t kPhEventOprtMode   = 0u;
constexpr uint32_t kPhEventSysSelPref = 2u;
constexpr uint32_t kPhEventInfo       = 12u;
constexpr uint32_t kSsEventInfo       = 2u;
constexpr uint32_t kOprtModeCmd       = 0u;
constexpr uint32_t kSysSelPrefCmd     = 0u;
constexpr uint32_t kPhInfoCmd       = 0u;
constexpr uint32_t kSsInfoCmd       = 0u;
constexpr uint32_t kStatsSetMaskCmd = 0u;
constexpr uint32_t kDeltaFiltersCmd = 0u;

constexpr uint32_t kPhInfoWords          = 189u;
constexpr uint32_t kPhInfoOprtModeWord   = 1u;
constexpr uint32_t kPhInfoModePrefWord   = 5u;
constexpr uint32_t kPhInfoNetSelWord     = 18u;
constexpr uint32_t kPhInfoPlmnWord       = 19u;
constexpr uint32_t kPhInfoModeCapWord    = 179u;
constexpr uint32_t kOprtModeOffline      = 2u;
constexpr uint32_t kOprtModeOnline       = 5u;
constexpr uint32_t kOprtModeLpm          = 6u;
constexpr uint32_t kOprtModePseudoOnline = 10u;
constexpr uint32_t kModePrefAutomatic    = 2u;
constexpr uint32_t kModePrefGsmOnly      = 13u;
constexpr uint32_t kModePrefWcdmaOnly    = 14u;
constexpr uint32_t kModePrefNoChange     = 16u;
constexpr uint32_t kModePrefGsmWcdmaOnly = 19u;
constexpr uint32_t kNetSelAutomatic      = 0u;
constexpr uint32_t kNetSelNoChange       = 3u;
constexpr uint32_t kPlmnNone             = 0u;
constexpr uint32_t kModeCapGsmWcdma      = 0x28u;

constexpr uint32_t kSsInfoWords = 233u;

constexpr uint32_t kSysSelModeWord     = 3u;
constexpr uint32_t kSysSelFirstFixed   = 4u;
constexpr uint32_t kSysSelNetSelWord   = 13u;
constexpr uint32_t kSysSelPlmnFlagWord = 14u;
constexpr uint32_t kSysSelWlanFlagWord = 15u;
constexpr uint32_t kSysSelWords        = 16u;
constexpr uint32_t kSysSelGwFixed[] = {0u, 0u, 3u, 0u, 0x40000000u, 0x4000u, 0x100u, 2u, 4u};

class Msm8255CmRemoteServer : public Msm8255RpcServer {
public:
    using Msm8255RpcServer::Msm8255RpcServer;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetSocId() == SocId::Msm8255;
    }

    void OnReady() override {
        emu_.Get<Msm8255RpcServerRegistry>().Register(this);
        ResetPhoneState();
        emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
            ResetPhoneState();
        });
    }

    uint32_t ServerProg() const override { return kCmProg; }
    uint32_t ServerVers() const override { return kCmVers; }
    uint32_t ServerCid() const override { return kCmCid; }

    void ReleaseClient(const Msm8255RpcEndpoint& client) override {
        emu_.Get<Msm8255CmClients>().ReleaseEndpoint(client);
    }

    bool CallbackClientCid(uint32_t& cid) const override {
        cid = kMsm8255CmCallbackClientCid;
        return true;
    }

    uint32_t AnswerCall(const uint8_t* payload, uint32_t size, uint32_t out_pa,
                        uint32_t out_cap, uint32_t self_pid, uint32_t peer_pid,
                        uint32_t peer_cid) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;

private:
    Msm8255CmClient& RequireClient(uint32_t proc, uint32_t id) {
        if (Msm8255CmClient* c = emu_.Get<Msm8255CmClients>().Find(id)) return *c;
        emu_.Get<Fatal>().Die(
            "msm8255 cm remote server: procedure %u names client 0x%08X, which this server never "
            "issued", proc, id);
    }

    uint32_t Register(Msm8255CmEventClass cls, uint32_t proc, const std::vector<uint32_t>& w,
                      uint32_t self_pid, const Msm8255RpcEndpoint& source);
    void SetOprtMode(uint32_t mode, uint32_t cmd_cb, uint32_t data, uint32_t self_pid,
                     const Msm8255RpcEndpoint& source);
    void SetSysSelPref(const std::vector<uint32_t>& w, uint32_t self_pid,
                       const Msm8255RpcEndpoint& source);
    void QueuePhEventToAll(uint32_t event);
    std::vector<uint32_t> PhInfo() const;
    void QueuePhInfo(const Msm8255CmClient& c, uint32_t cmd_cb, uint32_t data, uint32_t self_pid,
                     const Msm8255RpcEndpoint& source);

    void ResetPhoneState() {
        oprt_mode_   = kOprtModeLpm;
        mode_pref_   = kModePrefAutomatic;
        network_sel_ = kNetSelAutomatic;
    }

    uint32_t oprt_mode_   = kOprtModeLpm;
    uint32_t mode_pref_   = kModePrefAutomatic;
    uint32_t network_sel_ = kNetSelAutomatic;
};

uint32_t Msm8255CmRemoteServer::AnswerCall(const uint8_t* payload, uint32_t size, uint32_t out_pa,
                                           uint32_t out_cap, uint32_t self_pid,
                                           uint32_t peer_pid, uint32_t peer_cid) {
    auto& codec = emu_.Get<Msm8255OncrpcCodec>();
    const Msm8255OncrpcCall call = codec.ParseCall(*this, payload, size);
    const std::vector<uint32_t> w = codec.CallArgs(*this, call, size);
    const Msm8255OncrpcRoute reply{out_pa, out_cap, self_pid, kCmCid, peer_pid, peer_cid, call.xid};
    const Msm8255RpcEndpoint source{peer_pid, peer_cid};

    auto& clients = emu_.Get<Msm8255CmClients>();

    uint32_t status = kClientOk;
    switch (call.proc) {
    case kProcClientInit: {
        codec.RequireArgWords(*this, call.proc, w, 2u);
        codec.RequireBoolean(*this, call.proc, w[1]);
        Msm8255CmClient* c = clients.Issue(self_pid, source);
        if (!c) {
            emu_.Get<Fatal>().Die("msm8255 cm remote server: client init after %u issued ids",
                                  clients.LastId());
        }
        LOG(SocModem, "msm8255 cm remote server: client init of type %u, client 0x%08X\n", w[0],
            c->id);
        return codec.WriteOptionalReply(reply, kClientOk, w[1], c->id);
    }
    case kProcClientRelease: {
        codec.RequireArgWords(*this, call.proc, w, 1u);
        if (!clients.Remove(w[0])) status = UnissuedClient(call.proc, w[0]);
        break;
    }
    case kProcPhReg:
        status = Register(kMsm8255CmEventsPh, call.proc, w, self_pid, source);
        break;
    case kProcCallReg:
        status = Register(kMsm8255CmEventsCall, call.proc, w, self_pid, source);
        break;
    case kProcSsReg:
        status = Register(kMsm8255CmEventsSs, call.proc, w, self_pid, source);
        break;
    case kProcInbandReg:
        status = Register(kMsm8255CmEventsInband, call.proc, w, self_pid, source);
        break;
    case kProcSupsReg:
        status = Register(kMsm8255CmEventsSups, call.proc, w, self_pid, source);
        break;
    case kProcStatsReg:
        status = Register(kMsm8255CmEventsStats, call.proc, w, self_pid, source);
        break;
    case kProcStatsSetMask: {
        codec.RequireArgWords(*this, call.proc, w, 6u);
        Msm8255CmClient& c = RequireClient(call.proc, w[2]);
        if (w[3] != kStatsModuleGsm && w[3] != kStatsModuleUmts) {
            emu_.Get<Fatal>().Die(
                "msm8255 cm remote server: modem info mask 0x%08X%08X for stats module %u is not "
                "modeled", w[4], w[5], w[3]);
        }
        c.stats_masks[w[3] - kStatsModuleGsm] = (static_cast<uint64_t>(w[4]) << 32) | w[5];
        clients.QueueCommandCallback(w[0], w[1], kStatsSetMaskCmd, self_pid, source);
        const uint32_t results[1] = {kXdrTrue};
        return codec.WriteAcceptedReply(reply, results, 1u);
    }
    case kProcSetDeltaFilters: {
        codec.RequireArgWords(*this, call.proc, w, 3u + kMsm8255CmDeltaFilterCount);
        Msm8255CmClient& c = RequireClient(call.proc, w[2]);
        for (uint32_t i = 0; i < kMsm8255CmDeltaFilterCount; ++i) c.delta_filters[i] = w[3u + i];
        clients.QueueCommandCallback(w[0], w[1], kDeltaFiltersCmd, self_pid, source);
        const uint32_t results[1] = {kXdrTrue};
        return codec.WriteAcceptedReply(reply, results, 1u);
    }
    case kProcClientAct:
    case kProcClientDeact: {
        codec.RequireArgWords(*this, call.proc, w, 1u);
        if (Msm8255CmClient* c = clients.Find(w[0])) {
            c->active = call.proc == kProcClientAct ? 1u : 0u;
        } else {
            status = UnissuedClient(call.proc, w[0]);
        }
        break;
    }
    case kProcOprtMode: {
        codec.RequireArgWords(*this, call.proc, w, 4u);
        RequireClient(call.proc, w[2]);
        SetOprtMode(w[3], w[0], w[1], self_pid, source);
        const uint32_t results[1] = {kXdrTrue};
        return codec.WriteAcceptedReply(reply, results, 1u);
    }
    case kProcSysSelPref: {
        codec.RequireArgWordsAtLeast(*this, call.proc, w, kSysSelPlmnFlagWord + 1u);
        codec.RequireBoolean(*this, call.proc, w[kSysSelPlmnFlagWord]);
        if (w[kSysSelPlmnFlagWord] == kXdrTrue) {
            emu_.Get<Fatal>().Die("msm8255 cm remote server: system selection with a PLMN is not "
                                  "modeled");
        }
        codec.RequireArgWords(*this, call.proc, w, kSysSelWords);
        codec.RequireBoolean(*this, call.proc, w[kSysSelWlanFlagWord]);
        if (w[kSysSelWlanFlagWord] == kXdrTrue) {
            emu_.Get<Fatal>().Die("msm8255 cm remote server: system selection with a WLAN "
                                  "preference is not modeled");
        }
        RequireClient(call.proc, w[2]);
        SetSysSelPref(w, self_pid, source);
        const uint32_t results[1] = {kXdrTrue};
        return codec.WriteAcceptedReply(reply, results, 1u);
    }
    case kProcPhInfoGet: {
        codec.RequireArgWords(*this, call.proc, w, 3u);
        QueuePhInfo(RequireClient(call.proc, w[2]), w[0], w[1], self_pid, source);
        const uint32_t results[1] = {kXdrTrue};
        return codec.WriteAcceptedReply(reply, results, 1u);
    }
    case kProcSsInfoGet: {
        codec.RequireArgWords(*this, call.proc, w, 3u);
        const Msm8255CmClient& c = RequireClient(call.proc, w[2]);
        clients.QueueCommandCallback(w[0], w[1], kSsInfoCmd, self_pid, source);
        LOG(SocModem, "msm8255 cm remote server: serving system info for client 0x%08X: no "
                      "service\n", c.id);
        clients.QueueEvent(c, kMsm8255CmEventsSs, kCbProcSsEvent, kSsEventInfo,
                           std::vector<uint32_t>(kSsInfoWords, 0u));
        const uint32_t results[1] = {kXdrTrue};
        return codec.WriteAcceptedReply(reply, results, 1u);
    }
    case kProcCallOrig: {
        codec.RequireArgWordsAtLeast(*this, call.proc, w, 3u);
        RequireClient(call.proc, w[2]);
        const Msm8255CmOrigination orig =
            emu_.Get<Msm8255CmCalls>().Originate(*this, call.proc, w, self_pid, source);
        return codec.WriteOptionalReply(reply, kXdrTrue, orig.call_id_present, orig.call_id);
    }
    case kProcNumFill: {
        const std::vector<uint32_t> results =
            emu_.Get<Msm8255CmCalls>().FillNumber(*this, call.proc, w);
        return codec.WriteAcceptedReply(reply, results.data(),
                                        static_cast<uint32_t>(results.size()));
    }
    default:
        emu_.Get<Fatal>().Die("msm8255 cm remote server: procedure %u is not modeled", call.proc);
    }
    const uint32_t results[1] = {status};
    return codec.WriteAcceptedReply(reply, results, 1u);
}

uint32_t Msm8255CmRemoteServer::Register(Msm8255CmEventClass cls, uint32_t proc,
                                         const std::vector<uint32_t>& w, uint32_t self_pid,
                                         const Msm8255RpcEndpoint& source) {
    if (emu_.Get<Msm8255CmClients>().Register(*this, cls, proc, w, self_pid, source)) {
        return kClientOk;
    }
    return UnissuedClient(proc, w[0]);
}

void Msm8255CmRemoteServer::SetOprtMode(uint32_t mode, uint32_t cmd_cb, uint32_t data,
                                        uint32_t self_pid, const Msm8255RpcEndpoint& source) {
    if (mode != kOprtModeOffline && mode != kOprtModeOnline && mode != kOprtModeLpm &&
        mode != kOprtModePseudoOnline) {
        emu_.Get<Fatal>().Die("msm8255 cm remote server: operating mode %u is not modeled", mode);
    }
    emu_.Get<Msm8255CmClients>().QueueCommandCallback(cmd_cb, data, kOprtModeCmd, self_pid,
                                                      source);
    LOG(SocModem, "msm8255 cm remote server: operating mode %u -> %u\n", oprt_mode_, mode);
    oprt_mode_ = mode;
    QueuePhEventToAll(kPhEventOprtMode);
}

void Msm8255CmRemoteServer::SetSysSelPref(const std::vector<uint32_t>& w, uint32_t self_pid,
                                          const Msm8255RpcEndpoint& source) {
    for (uint32_t i = 0; i < std::size(kSysSelGwFixed); ++i) {
        if (w[kSysSelFirstFixed + i] != kSysSelGwFixed[i]) {
            emu_.Get<Fatal>().Die(
                "msm8255 cm remote server: system selection argument %u = 0x%08X is not modeled",
                kSysSelFirstFixed + i, w[kSysSelFirstFixed + i]);
        }
    }
    const uint32_t mode = w[kSysSelModeWord];
    if (mode != kModePrefNoChange && mode != kModePrefAutomatic && mode != kModePrefGsmOnly &&
        mode != kModePrefWcdmaOnly && mode != kModePrefGsmWcdmaOnly) {
        emu_.Get<Fatal>().Die("msm8255 cm remote server: mode preference %u is not modeled", mode);
    }
    const uint32_t net_sel = w[kSysSelNetSelWord];
    if (net_sel != kNetSelNoChange && net_sel != kNetSelAutomatic) {
        emu_.Get<Fatal>().Die("msm8255 cm remote server: network selection %u is not modeled",
                              net_sel);
    }
    emu_.Get<Msm8255CmClients>().QueueCommandCallback(w[0], w[1], kSysSelPrefCmd, self_pid,
                                                      source);
    if (mode != kModePrefNoChange) mode_pref_ = mode;
    if (net_sel != kNetSelNoChange) network_sel_ = net_sel;
    LOG(SocModem, "msm8255 cm remote server: system selection mode pref %u, network selection %u\n",
        mode_pref_, network_sel_);
    QueuePhEventToAll(kPhEventSysSelPref);
}

void Msm8255CmRemoteServer::QueuePhEventToAll(uint32_t event) {
    emu_.Get<Msm8255CmClients>().QueueEventToAll(kMsm8255CmEventsPh, kCbProcPhEvent, event,
                                                 PhInfo());
}

std::vector<uint32_t> Msm8255CmRemoteServer::PhInfo() const {
    std::vector<uint32_t> info(kPhInfoWords, 0u);
    info[kPhInfoOprtModeWord] = oprt_mode_;
    info[kPhInfoModePrefWord] = mode_pref_;
    info[kPhInfoNetSelWord]   = network_sel_;
    info[kPhInfoPlmnWord]     = kPlmnNone;
    info[kPhInfoModeCapWord]  = kModeCapGsmWcdma;
    return info;
}

void Msm8255CmRemoteServer::QueuePhInfo(const Msm8255CmClient& c, uint32_t cmd_cb, uint32_t data,
                                        uint32_t self_pid, const Msm8255RpcEndpoint& source) {
    auto& clients = emu_.Get<Msm8255CmClients>();
    clients.QueueCommandCallback(cmd_cb, data, kPhInfoCmd, self_pid, source);
    LOG(SocModem,
        "msm8255 cm remote server: phone info for client 0x%08X: operating mode %u, mode pref %u, "
        "network selection %u, capability 0x%02X\n",
        c.id, oprt_mode_, mode_pref_, network_sel_, kModeCapGsmWcdma);
    clients.QueueEvent(c, kMsm8255CmEventsPh, kCbProcPhEvent, kPhEventInfo, PhInfo());
}

void Msm8255CmRemoteServer::SaveState(StateWriter& w) {
    emu_.Get<Msm8255CmClients>().SaveState(w);
    w.Write("cm_oprt_mode", oprt_mode_);
    w.Write("cm_mode_pref", mode_pref_);
    w.Write("cm_network_sel", network_sel_);
}

void Msm8255CmRemoteServer::RestoreState(StateReader& r) {
    emu_.Get<Msm8255CmClients>().RestoreState(r);
    r.Read("cm_oprt_mode", oprt_mode_);
    r.Read("cm_mode_pref", mode_pref_);
    r.Read("cm_network_sel", network_sel_);
}

}

REGISTER_SERVICE(Msm8255CmRemoteServer);

}
