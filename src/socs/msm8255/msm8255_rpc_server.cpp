#include "msm8255_rpc_server.h"

#include <cerfcore/core/log.h>

namespace cerfcore {

void Msm8255RpcServer::SaveState(StateWriter& w) { (void)w; }

void Msm8255RpcServer::RestoreState(StateReader& r) { (void)r; }

bool Msm8255RpcServer::CallbackClientCid(uint32_t& cid) const {
    (void)cid;
    return false;
}

bool Msm8255RpcServer::SecondServerVers(uint32_t& vers) const {
    (void)vers;
    return false;
}

bool Msm8255RpcServer::ServesVers(uint32_t vers) const {
    uint32_t second = 0u;
    return vers == ServerVers() || (SecondServerVers(second) && vers == second);
}

uint32_t Msm8255RpcServer::UnissuedClient(uint32_t proc, uint32_t client,
                                          uint32_t status) const {
    LOG(SocModem, "msm8255 rpc server 0x%08X: procedure %u names client 0x%08X, which this "
                  "server never issued; status %u\n", ServerProg(), proc, client, status);
    return status;
}

}
