#pragma once

#include "../../execution/guest_cycle_clock.h"
#include "../../socs/i2c_slave.h"
#include "../../socs/oscillator_ticks.h"
#include <cerfcore/core/callback_list.h>

#include <array>
#include <cstdint>
#include <functional>

namespace cerfcore {

enum class SmiaFrameEdge : uint8_t { kStart, kEnd, kAbort };

class SmiaCameraSensor : public I2cSlave {
public:
    using I2cSlave::I2cSlave;

    void OnReady() override;

    bool    MatchesAddress(uint8_t slave_addr) const override;
    void    TxnStart(uint8_t slave_addr) override;
    bool    TxnWriteByte(uint8_t slave_addr, uint8_t byte) override;
    uint8_t TxnReadByte(uint8_t slave_addr) override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;
    void PostRestore() override;

    void PowerOn();
    void SetExternalClock(std::function<uint32_t()> hz) { external_clock_hz_ = std::move(hz); }
    void AddFrameListener(std::function<void(SmiaFrameEdge)> fn) { frame_listeners_.Add(std::move(fn)); }
    bool     LineTick(uint32_t line, uint64_t& tick) const;
    uint64_t CycleOfTick(uint64_t tick) { return pixels_.CycleOf(tick); }

protected:
    virtual uint8_t  DeviceAddress() const  = 0;
    virtual uint16_t ModelId() const        = 0;
    virtual uint8_t  ManufacturerId() const = 0;

private:
    static constexpr uint32_t kSetupFirst        = 0x0100u;
    static constexpr uint32_t kSetupBytes        = 0x0F00u;
    static constexpr uint32_t kManufacturerFirst = 0x3000u;
    static constexpr uint32_t kManufacturerBytes = 0x1000u;
    static constexpr uint32_t kTransferDataBytes = 64u;

    struct FrameTiming {
        uint64_t frame_pixels  = 0;
        uint64_t active_pixels = 0;
        uint64_t line_pixels   = 0;
        uint32_t lines         = 0;
    };

    uint8_t  ReadRegister(uint16_t reg);
    void     WriteRegister(uint16_t reg, uint8_t value);
    void     WriteTransferControl(uint8_t value);
    void     WriteModeSelect(uint8_t value);
    uint8_t* Storage(uint16_t reg, uint8_t*& written);
    uint16_t SetupWord(uint16_t reg) const;
    void     LatchTiming();
    void     StartFrame();
    void     EndFrame();
    void     StopStream();
    void     Rearm();

    std::function<uint32_t()>             external_clock_hz_;
    CallbackList<SmiaFrameEdge>           frame_listeners_;
    GuestCycleClock*                      clock_       = nullptr;
    GuestCycleClock::Event*               start_event_ = nullptr;
    GuestCycleClock::Event*               end_event_   = nullptr;
    OscillatorTicks                       pixels_{emu_, false};
    FrameTiming                           timing_{};
    bool                                  streaming_        = false;
    bool                                  end_pending_      = false;
    uint64_t                              frame_start_tick_ = 0;
    uint64_t                              next_start_tick_  = 0;
    uint64_t                              end_tick_         = 0;

    uint16_t index_         = 0u;
    uint16_t pending_index_ = 0u;
    uint8_t  index_bytes_   = 0u;
    bool     index_valid_   = false;

    std::array<uint8_t, kSetupBytes>        setup_{};
    std::array<uint8_t, kSetupBytes>        setup_written_{};
    std::array<uint8_t, kManufacturerBytes> manufacturer_{};
    std::array<uint8_t, kManufacturerBytes> manufacturer_written_{};
    std::array<uint8_t, kTransferDataBytes> transfer_data_{};
    uint8_t                                 transfer_control_ = 0u;
    uint8_t                                 transfer_status_  = 0u;
    uint8_t                                 transfer_page_    = 0u;
};

}
