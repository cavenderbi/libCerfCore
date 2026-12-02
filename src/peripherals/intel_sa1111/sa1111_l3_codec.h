#pragma once

#include <cerfcore/core/service.h>

#include <cstdint>

namespace cerfcore {

class StateReader;
class StateWriter;

enum class Sa1111SerialFormat : uint8_t { I2s, MsbJustified };

class Sa1111L3Codec : public Service {
public:
    using Service::Service;

    virtual void L3Transfer(uint8_t address, uint8_t data) = 0;
    virtual void SystemClockChanged(bool running) = 0;
    virtual void RenderPlayback(int16_t* samples, uint32_t frames, Sa1111SerialFormat format) = 0;
    virtual bool ApplyCapture(int16_t* samples, uint32_t frames, Sa1111SerialFormat format) = 0;

    virtual void SaveState(StateWriter& w) const = 0;
    virtual void RestoreState(StateReader& r) = 0;
};

}
