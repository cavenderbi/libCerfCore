#pragma once

#include <cerfcore/core/service.h>

#include <functional>

namespace cerfcore {

class Sa1111AudioSwitch : public Service {
public:
    using Service::Service;

    virtual bool SpeakerOn() const    = 0;
    virtual bool MicrophoneOn() const = 0;
    virtual void RegisterChangeListener(std::function<void()> fn) = 0;
};

}
