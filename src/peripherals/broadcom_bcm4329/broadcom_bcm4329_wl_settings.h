#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

struct BroadcomBcm4329WlReply {
    int32_t              status = 0;
    std::vector<uint8_t> data;
};

class BroadcomBcm4329WlSettings : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    void Reset();

    std::optional<BroadcomBcm4329WlReply> Command(uint32_t cmd, const std::vector<uint8_t>& value);
    std::optional<BroadcomBcm4329WlReply> GetIovar(const std::string& name) const;
    std::optional<BroadcomBcm4329WlReply> SetIovar(const std::string& name, const std::vector<uint8_t>& value);
    uint32_t GetWord(uint32_t cmd);
    void     SetWord(uint32_t cmd, uint32_t value);
    bool     Promiscuous() const;
    bool     MulticastAccepted(const uint8_t* address) const;

    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    BroadcomBcm4329WlReply Stored(const std::string& name, uint32_t cmd) const;
    BroadcomBcm4329WlReply Store(const std::string& name, int32_t value, int32_t min, int32_t max);
    BroadcomBcm4329WlReply SetRoamTrigger(const std::vector<uint8_t>& value);
    BroadcomBcm4329WlReply SetCountry(const std::vector<uint8_t>& value);
    BroadcomBcm4329WlReply SetMulticastList(const std::vector<uint8_t>& value);
    int32_t Word(const std::vector<uint8_t>& value, uint32_t index, uint32_t cmd) const;
    int32_t ValueOrZero(const char* name) const;

    [[noreturn]] void Unmodeled(const char* what, const std::string& name, uint32_t value) const;

    std::map<std::string, int32_t> values_;
    std::vector<uint8_t>           join_pref_;
    std::string                    country_;
    std::vector<uint8_t>           multicast_list_;
};

}
