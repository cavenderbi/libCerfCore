#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class GuestCycleClock;
class Sa1111L3Codec;
class Sa1111SacHostOutput;
class StateReader;
class StateWriter;

class Sa1111SacL3 : public Service {
public:
    using Service::Service;

    bool ShouldRegister() override;
    void OnReady() override;

    uint32_t Address() const { return car_; }
    void     WriteAddress(uint32_t value);
    void     WriteData(uint32_t value, uint32_t sacr1);
    uint32_t ReadData() const { return rx_; }
    uint32_t StatusBits() const;
    void     ClearStatus(uint32_t sascr);
    bool     DataSent() const { return sent_; }
    bool     DataRead() const { return received_; }
    void     OnClockChange(bool running);

    void Reset();

    void Save(StateWriter& w);
    void Restore(StateReader& r);

private:
    void Settle();

    Sa1111L3Codec*       codec_ = nullptr;
    Sa1111SacHostOutput* host_  = nullptr;
    GuestCycleClock*     clock_ = nullptr;
    uint32_t car_       = 0;
    uint8_t  tx_        = 0;
    bool     on_pins_   = false;
    bool     data_      = false;
    bool     sent_      = false;
    bool     read_      = false;
    bool     received_  = false;
    bool     running_   = false;
    uint8_t  rx_        = 0;
};

}
