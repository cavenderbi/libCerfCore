#pragma once

#include "msm8255_rpc_endpoint.h"

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

inline constexpr uint32_t kRpcUnissuedClientStatus = 1u;

class Msm8255RpcServer : public Service {
public:
    using Service::Service;

    virtual void SaveState(StateWriter& w);
    virtual void RestoreState(StateReader& r);

    virtual uint32_t ServerProg() const = 0;
    virtual uint32_t ServerVers() const = 0;
    virtual uint32_t ServerCid() const  = 0;

    virtual uint32_t AnswerCall(const uint8_t* payload, uint32_t size, uint32_t out_pa,
                                uint32_t out_cap, uint32_t self_pid,
                                uint32_t peer_pid, uint32_t peer_cid) = 0;

    virtual void ReleaseClient(const Msm8255RpcEndpoint& client) = 0;

    virtual bool CallbackClientCid(uint32_t& cid) const;
    virtual bool SecondServerVers(uint32_t& vers) const;
    bool         ServesVers(uint32_t vers) const;

protected:
    uint32_t UnissuedClient(uint32_t proc, uint32_t client,
                            uint32_t status = kRpcUnissuedClientStatus) const;
};

}
