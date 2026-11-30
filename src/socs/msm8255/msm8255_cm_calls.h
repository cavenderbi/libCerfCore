#pragma once

#include "msm8255_rpc_endpoint.h"

#include <cerfcore/core/service.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cerfcore {

class Msm8255RpcServer;

struct Msm8255CmOrigination {
    uint32_t call_id_present = 0u;
    uint32_t call_id         = 0u;
};

class Msm8255CmCalls : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    Msm8255CmOrigination Originate(const Msm8255RpcServer& server, uint32_t proc,
                                   const std::vector<uint32_t>& w, uint32_t self_pid,
                                   const Msm8255RpcEndpoint& source);
    std::vector<uint32_t> FillNumber(const Msm8255RpcServer& server, uint32_t proc,
                                     const std::vector<uint32_t>& w);

private:
    struct Args {
        const Msm8255RpcServer&      server;
        uint32_t                     proc;
        const std::vector<uint32_t>& words;
        size_t                       at;
    };

    uint32_t Next(Args& a);
    uint32_t NextPresence(Args& a);
    void     RequireEnd(Args& a);
    void     Skip(Args& a, uint32_t words);
    void     SkipCountedBytes(Args& a);
    void     SkipFlaggedBytes(Args& a);
    void     SkipDialNumber(Args& a);
    void     SkipAlphaTag(Args& a);
    void     SkipGwCsOrigParams(Args& a);

    std::vector<uint32_t> CallInfo(uint32_t client, uint32_t call_type) const;
};

}
