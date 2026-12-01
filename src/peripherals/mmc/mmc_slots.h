#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>
#include <functional>
#include <map>

namespace cerfcore {

class MmcCard;

class MmcSlots : public Service {
public:
    using Service::Service;

    void Attach(uint32_t slot, MmcCard& card);

    MmcCard* Card(uint32_t slot) const;

    void SetInterruptListener(uint32_t slot, std::function<void()> listener);

    void SignalInterruptChange(uint32_t slot) const;

private:
    std::map<uint32_t, MmcCard*> cards_;
    std::map<uint32_t, std::function<void()>> interrupt_listeners_;
};

}
