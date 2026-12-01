#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cerfcore {

class StateReader;
class StateWriter;

class BroadcomBcm4329Offloads : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;

    bool Handles(const std::string& iovar) const;
    void Set(const std::string& iovar, const std::vector<uint8_t>& value);
    bool Forwards(const std::vector<uint8_t>& packet) const;

    void Reset();
    void SaveState(StateWriter& w);
    void RestoreState(StateReader& r);

private:
    struct Filter {
        uint32_t id = 0u;
        uint32_t negate = 0u;
        uint32_t offset = 0u;
        bool     enabled = false;
        std::vector<uint8_t> mask;
        std::vector<uint8_t> pattern;
    };

    void AddFilter(const std::vector<uint8_t>& value);
    void EnableFilter(const std::vector<uint8_t>& value);
    bool Matches(const Filter& filter, const std::vector<uint8_t>& packet) const;
    uint32_t Word(const std::string& iovar, const std::vector<uint8_t>& value, uint32_t index) const;

    [[noreturn]] void Unmodeled(const std::string& iovar, uint32_t value) const;

    uint32_t filter_mode_  = 0u;
    std::vector<Filter> filters_;
};

}
