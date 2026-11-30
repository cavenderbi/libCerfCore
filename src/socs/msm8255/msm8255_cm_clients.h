#pragma once

#include "msm8255_rpc_client_table.h"
#include "msm8255_rpc_endpoint.h"

#include <cerfcore/core/service.h>

#include <cstdint>
#include <vector>

namespace cerfcore {

class Msm8255RpcServer;
class StateReader;
class StateWriter;

inline constexpr uint32_t kMsm8255CmCallbackClientCid = 15u;
inline constexpr uint32_t kMsm8255CmStatsModuleCount  = 2u;
inline constexpr uint32_t kMsm8255CmDeltaFilterCount  = 5u;
inline constexpr uint32_t kMsm8255CmEventWords        = 2u;

enum Msm8255CmEventClass : uint32_t {
    kMsm8255CmEventsPh,
    kMsm8255CmEventsCall,
    kMsm8255CmEventsSs,
    kMsm8255CmEventsInband,
    kMsm8255CmEventsSups,
    kMsm8255CmEventsStats,
    kMsm8255CmEventClassCount
};

struct Msm8255CmClient {
    uint64_t           events[kMsm8255CmEventClassCount * kMsm8255CmEventWords] = {};
    uint64_t           stats_masks[kMsm8255CmStatsModuleCount]                = {};
    uint32_t           id                                                     = 0u;
    uint32_t           active                                                 = 0u;
    uint32_t           event_cb[kMsm8255CmEventClassCount]                    = {};
    uint32_t           error_cb[kMsm8255CmEventClassCount]                    = {};
    uint32_t           delta_filters[kMsm8255CmDeltaFilterCount]              = {};
    uint32_t           self_pid                                               = 0u;
    Msm8255RpcEndpoint dest;

    template <typename F>
    static constexpr void Visit(Msm8255CmClient& c, F& field) {
        field("cm_client_id", c.id);
        field("cm_client_active", c.active);
        field("cm_client_events", c.events);
        field("cm_client_event_cb", c.event_cb);
        field("cm_client_error_cb", c.error_cb);
        field("cm_client_stats_masks", c.stats_masks);
        field("cm_client_delta_filters", c.delta_filters);
        field("cm_client_self_pid", c.self_pid);
        field("cm_client_dest_pid", c.dest.pid);
        field("cm_client_dest_cid", c.dest.cid);
    }
};

class Msm8255CmClients : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    Msm8255CmClient* Issue(uint32_t self_pid, const Msm8255RpcEndpoint& source);
    Msm8255CmClient* Find(uint32_t id);
    bool             Remove(uint32_t id);
    uint32_t         LastId() const;
    Msm8255CmClient* Register(const Msm8255RpcServer& server, Msm8255CmEventClass cls,
                              uint32_t proc, const std::vector<uint32_t>& w, uint32_t self_pid,
                              const Msm8255RpcEndpoint& source);
    void ReleaseEndpoint(const Msm8255RpcEndpoint& endpoint);

    void QueueCommandCallback(uint32_t cmd_cb, uint32_t data, uint32_t cmd, uint32_t self_pid,
                              const Msm8255RpcEndpoint& source);
    void QueueEvent(const Msm8255CmClient& c, Msm8255CmEventClass cls, uint32_t cb_proc,
                    uint32_t event, const std::vector<uint32_t>& info);
    void QueueEventToAll(Msm8255CmEventClass cls, uint32_t cb_proc, uint32_t event,
                         const std::vector<uint32_t>& info);

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    void Reset();

    Msm8255RpcClientTable<Msm8255CmClient> clients_{UINT32_MAX};
};

}
