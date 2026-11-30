#pragma once

#include <cerfcore/peripherals/peripheral_base.h>
#include "../../peripherals/serial/serial_device_clock_timer.h"
#include "../../peripherals/serial/serial_endpoint_port.h"
#include "../../peripherals/serial/serial_line.h"
#include "msm8255_uart_dm1_receiver.h"

#include <cstddef>
#include <cstdint>
#include <mutex>

namespace cerfcore {

class Msm8255UartDm1 : public Peripheral, public SerialLine {
public:
    explicit Msm8255UartDm1(CerfEmulator& emu);

    bool ShouldRegister() override;
    void OnReady() override;
    void OnShutdown() override;

    uint32_t MmioBase() const override;
    uint32_t MmioSize() const override;
    uint32_t ReadWord(uint32_t addr) override;
    void     WriteWord(uint32_t addr, uint32_t value) override;

    void       PushRx(const uint8_t* data, size_t n) override;
    bool       RxEmpty() const override;
    void       SetRxDrainCallback(RxDrainFn cb) override;
    void       SetModemInputs(bool cts, bool dsr, bool ri, bool dcd) override;
    LineConfig GetLineConfig() const override;
    void       SetLineConfigCallback(LineConfigFn cb) override;
    void       SetEndpoint(SerialEndpoint* ep) override;
    void       ArmEndpointTimer(int64_t delay_ns) override;
    void       DisarmEndpointTimer() override;

    void SaveState(StateWriter& w) override;
    void RestoreState(StateReader& r) override;
    void PostRestore() override;

private:
    struct Line {
        bool       valid = false;
        LineConfig config;
        uint32_t   bits_before_stop = 0u;
        uint32_t   frame_bits       = 0u;
    };

    uint32_t IsrLocked() const;
    uint32_t StatusLocked() const;
    bool     RtsLocked() const;
    Line     LineLocked() const;
    SerialControlLines ControlLines() const;
    void     WriteCommandLocked(uint32_t addr, uint32_t value);
    void     WriteTxFifo(uint32_t addr, uint32_t value);
    void     LineChanged();
    void     UpdateLines();
    void     ResetState();

    mutable std::mutex      mu_;
    SerialDeviceClockTimer  endpoint_timer_;
    SerialEndpointPort      port_;
    Msm8255UartDm1Receiver* rx_ = nullptr;

    uint32_t mr1_        = 0u;
    uint32_t mr2_        = 0u;
    uint32_t csr_        = 0u;
    uint32_t imr_        = 0u;
    uint32_t ipr_        = 0u;
    uint32_t tfwr_       = 0u;
    uint32_t rfwr_       = 0u;
    uint32_t dmen_       = 0u;
    uint32_t tx_left_    = 0u;
    uint32_t badr_       = 0u;
    bool     tx_enabled_ = false;
    bool     tx_ready_   = false;
    bool     rfr_low_    = false;
    bool     in_break_   = false;
    bool     cts_        = false;
    bool     delta_cts_  = false;
};

}
