#include "broadcom_bcm4329.h"

#include "../../core/board_parts.h"
#include "../serial/serial_line.h"
#include "broadcom_bcm4329_bluetooth_part_id.h"
#include "broadcom_bcm4329_fm.h"
#include "broadcom_bcm4329_hci.h"
#include "broadcom_bcm4329_inquiry.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint8_t kH4Command = 0x01u;
constexpr uint8_t kH4Event   = 0x04u;

constexpr size_t kCommandHeaderBytes = 4u;

constexpr uint8_t kEventInquiryComplete = 0x01u;
constexpr uint8_t kEventCommandComplete = 0x0Eu;
constexpr uint8_t kEventCommandStatus   = 0x0Fu;
constexpr uint8_t kEventVendorSpecific  = 0xFFu;

constexpr uint64_t kMaskInquiryComplete = 0x0000000000000001ull;
constexpr uint8_t kVendorFmInterrupt    = 0x08u;
constexpr uint8_t kFmInterruptEvent[4]  = {kH4Event, kEventVendorSpecific, 1u, kVendorFmInterrupt};
constexpr uint8_t kCommandCredits       = 1u;
constexpr uint8_t kStatusSuccess        = 0x00u;

constexpr uint16_t kOpInquiry               = 0x0401u;
constexpr uint16_t kOpInquiryCancel         = 0x0402u;
constexpr uint16_t kOpReset                 = 0x0C03u;
constexpr uint16_t kOpReadLocalVersion      = 0x1001u;
constexpr uint16_t kOpUpdateUartBaudRate    = 0xFC18u;
constexpr uint16_t kOpDownloadMinidriver    = 0xFC2Eu;
constexpr uint16_t kOpWriteUartClockSetting = 0xFC45u;
constexpr uint16_t kOpWriteRam              = 0xFC4Cu;
constexpr uint16_t kOpLaunchRam             = 0xFC4Eu;

constexpr uint16_t kOpReadBdAddr               = 0x1009u;
constexpr uint16_t kOpWriteLocalName           = 0x0C13u;
constexpr uint16_t kOpWriteAfhAssessmentMode   = 0x0C49u;
constexpr uint16_t kOpWriteBdAddr              = 0xFC01u;
constexpr uint16_t kOpWriteScoPcmIntParams     = 0xFC1Cu;
constexpr uint16_t kOpWritePcmDataFormatParams = 0xFC1Eu;
constexpr uint16_t kOpWriteScoTimeSlot         = 0xFC22u;
constexpr uint16_t kOpSetSleepModeParam        = 0xFC27u;


constexpr uint8_t kDefaultBdAddr[6] = {0x00u, 0x00u, 0x55u, 0xB1u, 0x29u, 0x43u};
constexpr uint8_t kAfhAssessmentLast = 1u;
constexpr uint8_t kSleepModeUart     = 1u;

constexpr uint8_t  kHciVersion      = 4u;
constexpr uint16_t kHciRevision     = 0x0000u;
constexpr uint8_t  kLmpVersion      = 4u;
constexpr uint16_t kManufacturer    = 15u;
constexpr uint16_t kLmpSubversion   = 0x4217u;

constexpr uint32_t kDefaultBaud        = 115200u;
constexpr uint8_t  kUartClockDefault   = 0u;
constexpr uint8_t  kUartClock48Mhz     = 1u;
constexpr uint32_t kMaxBaudWithoutFast = 3000000u;

constexpr size_t   kBaudParamBytes        = 6u;
constexpr size_t   kWriteRamAddressBytes  = 4u;
constexpr size_t   kLaunchRamParamBytes   = 4u;
constexpr uint8_t  kMinidriverReady[2]    = {0x00u, 0x00u};

}

REGISTER_SERVICE(BroadcomBcm4329);

bool BroadcomBcm4329::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Bluetooth);
}

void BroadcomBcm4329::OnReady() {
    emu_.Get<BroadcomBcm4329Inquiry>().SetCompleteListener([this] { InquiryComplete(); });
}

void BroadcomBcm4329::SetSupply(bool on) {
    bool was;
    {
        std::lock_guard<std::mutex> lk(mu_);
        was     = PoweredLocked();
        supply_ = on;
    }
    PowerChanged(was);
}

void BroadcomBcm4329::SetEnableInput(uint32_t input, bool high) {
    bool was;
    {
        std::lock_guard<std::mutex> lk(mu_);
        was             = PoweredLocked();
        enables_[input] = high;
    }
    PowerChanged(was);
}

void BroadcomBcm4329::PowerChanged(bool was) {
    bool on;
    {
        std::lock_guard<std::mutex> lk(mu_);
        on = PoweredLocked();
        if (on == was) return;
        PowerOffLocked();
        if (on) {
            baud_ = kDefaultBaud;
            std::copy_n(kDefaultBdAddr, kBdAddrBytes, bd_addr_.begin());
            emu_.Get<BroadcomBcm4329Hci>().Reset();
            emu_.Get<BroadcomBcm4329Fm>().Reset();
        }
    }
    uart_->SetModemInputs(on, false, false, false);
}

void BroadcomBcm4329::PowerOffLocked() {
    emu_.Get<BroadcomBcm4329Inquiry>().Stop();
    minidriver_   = false;
    uart_clock_   = kUartClockDefault;
    baud_         = 0u;
    packet_bytes_ = 0u;
    held_bytes_   = 0u;
    bd_addr_.fill(0u);
    local_name_.fill(0u);
    sleep_params_.fill(0u);
    sco_pcm_params_.fill(0u);
    pcm_format_params_.fill(0u);
    sco_time_slot_  = 0u;
    afh_assessment_ = 0u;
}

void BroadcomBcm4329::OnGuestTx(const uint8_t* data, size_t n) {
    for (size_t i = 0; i < n; ++i) TakeByte(data[i]);
}

void BroadcomBcm4329::OnControlLines(bool dtr, bool rts) {
    (void)dtr;
    std::array<uint8_t, kMaxHeldBytes> out{};
    uint32_t                           out_bytes = 0u;
    uint32_t                           out_baud  = 0u;
    {
        std::lock_guard<std::mutex> lk(mu_);
        host_rts_ = rts;
        if (!rts || held_bytes_ == 0u) return;
        std::copy_n(held_.begin(), held_bytes_, out.begin());
        out_bytes   = held_bytes_;
        out_baud    = held_baud_;
        held_bytes_ = 0u;
    }
    RequireHostBaud(out_baud, "sends the events it held");
    uart_->PushRx(out.data(), out_bytes);
}

void BroadcomBcm4329::OnBreak(bool on) {
    if (on) emu_.Get<Fatal>().Die("broadcom bcm4329: the host sends a break, which is not modeled");
}

void BroadcomBcm4329::RequireHostBaud(uint32_t baud, const char* what) {
    const SerialLine::LineConfig cfg = uart_->GetLineConfig();
    if (cfg.baud != baud || cfg.data_bits != 8u || cfg.parity != SerialLine::LineConfig::Parity::None ||
        cfg.stop != SerialLine::LineConfig::Stop::One) {
        emu_.Get<Fatal>().Die("broadcom bcm4329: the chip %s at %u baud 8N1 while the host line runs %u baud, "
                              "%u data bits, parity %d, stop %d",
                              what, baud, cfg.baud, cfg.data_bits, static_cast<int>(cfg.parity),
                              static_cast<int>(cfg.stop));
    }
}

void BroadcomBcm4329::TakeByte(uint8_t byte) {
    uint32_t baud;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!PoweredLocked()) {
            emu_.Get<Fatal>().Die("broadcom bcm4329: the host transmits 0x%02X to the unpowered chip", byte);
        }
        baud = baud_;
    }
    RequireHostBaud(baud, "receives a byte");
    uint16_t                              opcode = 0u;
    std::array<uint8_t, kMaxCommandBytes> params{};
    size_t                                n = 0u;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (packet_bytes_ == 0u && byte != kH4Command) {
            emu_.Get<Fatal>().Die("broadcom bcm4329: h4 packet type 0x%02X is not modeled", byte);
        }
        packet_[packet_bytes_++] = byte;
        if (packet_bytes_ < kCommandHeaderBytes || packet_bytes_ < kCommandHeaderBytes + packet_[3]) return;
        opcode = static_cast<uint16_t>(packet_[1] | (packet_[2] << 8));
        n      = packet_bytes_ - kCommandHeaderBytes;
        std::copy_n(packet_.begin() + kCommandHeaderBytes, n, params.begin());
        packet_bytes_ = 0u;
    }
    Execute(opcode, params.data(), n);
}

void BroadcomBcm4329::Execute(uint16_t opcode, const uint8_t* params, size_t n) {
    bool minidriver;
    {
        std::lock_guard<std::mutex> lk(mu_);
        minidriver = minidriver_;
    }
    const uint8_t ok = kStatusSuccess;
    if (opcode == kOpReset && n == 0u && !minidriver) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            emu_.Get<BroadcomBcm4329Hci>().Reset();
            emu_.Get<BroadcomBcm4329Inquiry>().Stop();
        }
        CommandComplete(opcode, &ok, 1u);
        return;
    }
    if (opcode == kOpReadLocalVersion && n == 0u && !minidriver) {
        const uint8_t ret[9] = {kStatusSuccess,
                                kHciVersion,
                                static_cast<uint8_t>(kHciRevision & 0xFFu),
                                static_cast<uint8_t>(kHciRevision >> 8),
                                kLmpVersion,
                                static_cast<uint8_t>(kManufacturer & 0xFFu),
                                static_cast<uint8_t>(kManufacturer >> 8),
                                static_cast<uint8_t>(kLmpSubversion & 0xFFu),
                                static_cast<uint8_t>(kLmpSubversion >> 8)};
        CommandComplete(opcode, ret, sizeof(ret));
        return;
    }
    if (opcode == kOpWriteUartClockSetting && n == 1u && params[0] == kUartClock48Mhz) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            uart_clock_ = params[0];
        }
        CommandComplete(opcode, &ok, 1u);
        return;
    }
    if (opcode == kOpUpdateUartBaudRate && n == kBaudParamBytes && params[0] == 0u && params[1] == 0u) {
        const uint32_t baud = cerf::le::U32(params + 2);
        uint8_t        clock;
        {
            std::lock_guard<std::mutex> lk(mu_);
            clock = uart_clock_;
        }
        if (baud == 0u || (baud > kMaxBaudWithoutFast && clock != kUartClock48Mhz)) {
            emu_.Get<Fatal>().Die("broadcom bcm4329: uart baud %u with uart clock setting %u is not modeled", baud,
                                  clock);
        }
        CommandComplete(opcode, &ok, 1u);
        std::lock_guard<std::mutex> lk(mu_);
        baud_ = baud;
        return;
    }
    if (opcode == kOpDownloadMinidriver && n == 0u && !minidriver) {
        CommandComplete(opcode, &ok, 1u);
        Send(kMinidriverReady, sizeof(kMinidriverReady));
        std::lock_guard<std::mutex> lk(mu_);
        minidriver_ = true;
        return;
    }
    if (opcode == kOpWriteRam && n >= kWriteRamAddressBytes && minidriver) {
        CommandComplete(opcode, &ok, 1u);
        return;
    }
    if (opcode == kOpLaunchRam && n == kLaunchRamParamBytes && minidriver) {
        CommandComplete(opcode, &ok, 1u);
        std::lock_guard<std::mutex> lk(mu_);
        minidriver_ = false;
        uart_clock_ = kUartClockDefault;
        baud_       = kDefaultBaud;
        return;
    }
    if (!minidriver && (ExecuteHci(opcode, params, n) || ExecuteInquiry(opcode, params, n) ||
                        ExecuteFm(opcode, params, n) || ExecuteConfig(opcode, params, n))) {
        return;
    }
    emu_.Get<Fatal>().Die("broadcom bcm4329: hci command 0x%04X with %zu parameter bytes is not modeled%s", opcode,
                          n, minidriver ? " in minidriver mode" : "");
}

bool BroadcomBcm4329::ExecuteHci(uint16_t opcode, const uint8_t* params, size_t n) {
    std::vector<uint8_t> ret;
    if (!emu_.Get<BroadcomBcm4329Hci>().Execute(opcode, params, n, ret)) return false;
    CommandComplete(opcode, ret.data(), ret.size());
    return true;
}

bool BroadcomBcm4329::ExecuteInquiry(uint16_t opcode, const uint8_t* params, size_t n) {
    auto& inquiry = emu_.Get<BroadcomBcm4329Inquiry>();
    if (opcode == kOpInquiry && n == BroadcomBcm4329Inquiry::kParamBytes) {
        CommandStatus(inquiry.Start(params), opcode);
        return true;
    }
    if (opcode == kOpInquiryCancel && n == 0u) {
        const uint8_t status = inquiry.Cancel();
        CommandComplete(opcode, &status, 1u);
        return true;
    }
    return false;
}

void BroadcomBcm4329::InquiryComplete() {
    if (!emu_.Get<BroadcomBcm4329Hci>().EventEnabled(kMaskInquiryComplete)) return;
    const uint8_t event[4] = {kH4Event, kEventInquiryComplete, 1u, kStatusSuccess};
    Send(event, sizeof(event));
}

bool BroadcomBcm4329::ExecuteFm(uint16_t opcode, const uint8_t* params, size_t n) {
    std::vector<uint8_t> ret;
    bool                 interrupt = false;
    if (!emu_.Get<BroadcomBcm4329Fm>().Execute(opcode, params, n, ret, interrupt)) return false;
    CommandComplete(opcode, ret.data(), ret.size());
    if (interrupt) Send(kFmInterruptEvent, sizeof(kFmInterruptEvent));
    return true;
}

bool BroadcomBcm4329::ExecuteConfig(uint16_t opcode, const uint8_t* params, size_t n) {
    const uint8_t ok = kStatusSuccess;
    if (opcode == kOpReadBdAddr && n == 0u) {
        uint8_t ret[1 + kBdAddrBytes] = {kStatusSuccess};
        {
            std::lock_guard<std::mutex> lk(mu_);
            std::copy_n(bd_addr_.begin(), kBdAddrBytes, ret + 1);
        }
        CommandComplete(opcode, ret, sizeof(ret));
        return true;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (opcode == kOpWriteBdAddr && n == kBdAddrBytes) {
            std::copy_n(params, n, bd_addr_.begin());
        } else if (opcode == kOpWriteLocalName && n == kLocalNameBytes) {
            std::copy_n(params, n, local_name_.begin());
        } else if (opcode == kOpWriteAfhAssessmentMode && n == 1u && params[0] <= kAfhAssessmentLast) {
            afh_assessment_ = params[0];
        } else if (opcode == kOpSetSleepModeParam && (n == kSleepParamBytes || n == kSleepParamShortBytes) &&
                   (params[0] == 0u || params[0] == kSleepModeUart)) {
            sleep_params_.fill(0u);
            std::copy_n(params, n, sleep_params_.begin());
        } else if (opcode == kOpWriteScoPcmIntParams && n == kPcmParamBytes) {
            std::copy_n(params, n, sco_pcm_params_.begin());
        } else if (opcode == kOpWritePcmDataFormatParams && n == kPcmParamBytes) {
            std::copy_n(params, n, pcm_format_params_.begin());
        } else if (opcode == kOpWriteScoTimeSlot && n == 1u) {
            sco_time_slot_ = params[0];
        } else {
            return false;
        }
    }
    CommandComplete(opcode, &ok, 1u);
    return true;
}

void BroadcomBcm4329::CommandComplete(uint16_t opcode, const uint8_t* ret, size_t n) {
    std::array<uint8_t, kMaxHeldBytes> event{};
    event[0] = kH4Event;
    event[1] = kEventCommandComplete;
    event[2] = static_cast<uint8_t>(3u + n);
    event[3] = kCommandCredits;
    event[4] = static_cast<uint8_t>(opcode & 0xFFu);
    event[5] = static_cast<uint8_t>(opcode >> 8);
    std::copy_n(ret, n, event.begin() + 6);
    Send(event.data(), 6u + n);
}

void BroadcomBcm4329::CommandStatus(uint8_t status, uint16_t opcode) {
    const uint8_t event[7] = {kH4Event,
                              kEventCommandStatus,
                              4u,
                              status,
                              kCommandCredits,
                              static_cast<uint8_t>(opcode & 0xFFu),
                              static_cast<uint8_t>(opcode >> 8)};
    Send(event, sizeof(event));
}

void BroadcomBcm4329::Send(const uint8_t* data, size_t n) {
    uint32_t baud;
    {
        std::lock_guard<std::mutex> lk(mu_);
        baud = baud_;
        if (!host_rts_) {
            if (held_bytes_ + n > kMaxHeldBytes || (held_bytes_ != 0u && held_baud_ != baud)) {
                emu_.Get<Fatal>().Die("broadcom bcm4329: %zu bytes at %u baud wait behind %u held bytes at %u baud "
                                      "for the host rts", n, baud, held_bytes_, held_baud_);
            }
            std::copy_n(data, n, held_.begin() + held_bytes_);
            held_bytes_ += static_cast<uint32_t>(n);
            held_baud_ = baud;
            return;
        }
    }
    RequireHostBaud(baud, "sends an event");
    uart_->PushRx(data, n);
}

void BroadcomBcm4329::SaveState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mu_);
    w.Write<bool>("bcm4329_supply", supply_);
    w.Write<bool>("bcm4329_enable0", enables_[0]);
    w.Write<bool>("bcm4329_enable1", enables_[1]);
    w.Write<bool>("bcm4329_host_rts", host_rts_);
    w.Write<bool>("bcm4329_minidriver", minidriver_);
    w.Write<uint8_t>("bcm4329_uart_clock", uart_clock_);
    w.Write<uint32_t>("bcm4329_baud", baud_);
    w.Write<uint32_t>("bcm4329_packet_length", packet_bytes_);
    w.WriteBytes("bcm4329_packet_buffer", packet_.data(), packet_.size());
    w.Write<uint32_t>("bcm4329_held_length", held_bytes_);
    w.WriteBytes("bcm4329_held_buffer", held_.data(), held_.size());
    w.Write<uint32_t>("bcm4329_held_baud", held_baud_);
    w.WriteBytes("bcm4329_bd_addr", bd_addr_.data(), bd_addr_.size());
    w.WriteBytes("bcm4329_local_name", local_name_.data(), local_name_.size());
    w.WriteBytes("bcm4329_sleep_param_block", sleep_params_.data(), sleep_params_.size());
    w.WriteBytes("bcm4329_sco_pcm_params", sco_pcm_params_.data(), sco_pcm_params_.size());
    w.WriteBytes("bcm4329_pcm_format_params", pcm_format_params_.data(), pcm_format_params_.size());
    w.Write<uint8_t>("bcm4329_sco_time_slot", sco_time_slot_);
    w.Write<uint8_t>("bcm4329_afh_assessment", afh_assessment_);
    emu_.Get<BroadcomBcm4329Hci>().SaveState(w);
    emu_.Get<BroadcomBcm4329Fm>().SaveState(w);
    emu_.Get<BroadcomBcm4329Inquiry>().SaveState(w);
}

void BroadcomBcm4329::RestoreState(StateReader& r) {
    std::lock_guard<std::mutex> lk(mu_);
    r.Read("bcm4329_supply", supply_);
    r.Read("bcm4329_enable0", enables_[0]);
    r.Read("bcm4329_enable1", enables_[1]);
    r.Read("bcm4329_host_rts", host_rts_);
    r.Read("bcm4329_minidriver", minidriver_);
    r.Read("bcm4329_uart_clock", uart_clock_);
    r.Read("bcm4329_baud", baud_);
    r.Read("bcm4329_packet_length", packet_bytes_);
    r.ReadBytes("bcm4329_packet_buffer", packet_.data(), packet_.size());
    r.Read("bcm4329_held_length", held_bytes_);
    r.ReadBytes("bcm4329_held_buffer", held_.data(), held_.size());
    r.Read("bcm4329_held_baud", held_baud_);
    r.ReadBytes("bcm4329_bd_addr", bd_addr_.data(), bd_addr_.size());
    r.ReadBytes("bcm4329_local_name", local_name_.data(), local_name_.size());
    r.ReadBytes("bcm4329_sleep_param_block", sleep_params_.data(), sleep_params_.size());
    r.ReadBytes("bcm4329_sco_pcm_params", sco_pcm_params_.data(), sco_pcm_params_.size());
    r.ReadBytes("bcm4329_pcm_format_params", pcm_format_params_.data(), pcm_format_params_.size());
    r.Read("bcm4329_sco_time_slot", sco_time_slot_);
    r.Read("bcm4329_afh_assessment", afh_assessment_);
    emu_.Get<BroadcomBcm4329Hci>().RestoreState(r);
    emu_.Get<BroadcomBcm4329Fm>().RestoreState(r);
    emu_.Get<BroadcomBcm4329Inquiry>().RestoreState(r);
}

}
