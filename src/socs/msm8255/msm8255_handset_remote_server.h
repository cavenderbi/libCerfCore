#pragma once

#include "msm8255_rpc_server.h"
#include "../../execution/guest_cycle_clock.h"

#include <cstdint>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;
struct Msm8255OncrpcRoute;

enum class HandsetAccessory : uint8_t { kNone, kHeadset, kHeadphones };

class Msm8255HandsetRemoteServer : public Msm8255RpcServer {
public:
    using Msm8255RpcServer::Msm8255RpcServer;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t ServerProg() const override;
    uint32_t ServerVers() const override;
    uint32_t ServerCid() const override;
    bool     CallbackClientCid(uint32_t& cid) const override;
    void     ReleaseClient(const Msm8255RpcEndpoint& client) override;

    uint32_t AnswerCall(const uint8_t* payload, uint32_t size, uint32_t out_pa,
                        uint32_t out_cap, uint32_t self_pid, uint32_t peer_pid,
                        uint32_t peer_cid) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;

    void ReportPowerKey(bool down);
    void SetAccessory(HandsetAccessory accessory);
    void ReportHeadsetButton(bool down);

private:
    struct Subscriber {
        uint32_t in_use   = 0u;
        uint32_t handle   = 0u;
        uint32_t callback = 0u;
        uint32_t self_pid = 0u;
        uint32_t peer_pid = 0u;
        uint32_t peer_cid = 0u;
    };

    uint32_t AnswerSubscribe(uint32_t proc, const std::vector<uint32_t>& args,
                             const Msm8255OncrpcRoute& reply);
    uint32_t AnswerCommand(uint32_t proc, const std::vector<uint32_t>& args);
    void     ApplyPowerKeyResetThreshold(uint32_t value);
    void     OnKeyThresholdExpired();
    void     SendKeyEvent(uint32_t code, uint32_t parm);

    Subscriber              subscribers_[2]{};
    GuestCycleClock*        clock_            = nullptr;
    GuestCycleClock::Event* threshold_event_  = nullptr;
    uint32_t                key_threshold_ms_ = 0u;
    bool                    end_key_down_     = false;
    bool                    power_key_down_   = false;
    HandsetAccessory        accessory_        = HandsetAccessory::kNone;
    bool                    headset_button_down_ = false;
};

}
