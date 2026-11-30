#pragma once

#include "msm8255_rpc_server.h"

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace cerfcore {

class Msm8255PmappRemoteServer : public Msm8255RpcServer {
public:
    using VregListener = std::function<void(bool on)>;

    using Msm8255RpcServer::Msm8255RpcServer;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t ServerProg() const override;
    uint32_t ServerVers() const override;
    uint32_t ServerCid() const override;
    void     ReleaseClient(const Msm8255RpcEndpoint&) override {}

    uint32_t AnswerCall(const uint8_t* payload, uint32_t size, uint32_t out_pa, uint32_t out_cap, uint32_t self_pid,
                        uint32_t peer_pid, uint32_t peer_cid) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;

    void AddVregListener(uint32_t vreg_id, VregListener listener);

private:
    static uint32_t TokenFor(uint32_t vreg_id) { return vreg_id + 1u; }

    bool TokenIssued(uint32_t vreg_id) const;
    bool VregOn(uint32_t vreg_id) const;
    void RequireVregSwitchDatum(uint32_t vreg_id, uint32_t datum);
    void SwitchVreg(uint32_t vreg_id, bool on);
    void NotifyVreg(uint32_t vreg_id, bool on);

    std::vector<uint32_t>                          token_vregs_;
    std::vector<uint32_t>                          on_vregs_;
    std::vector<uint32_t>                          reset_off_vregs_;
    std::vector<std::pair<uint32_t, VregListener>> listeners_;
};

}
