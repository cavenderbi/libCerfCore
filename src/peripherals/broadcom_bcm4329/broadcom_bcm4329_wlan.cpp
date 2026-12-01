#include "broadcom_bcm4329_wlan.h"

#include "broadcom_bcm4329_backplane.h"
#include "broadcom_bcm4329_dongle.h"
#include "broadcom_bcm4329_sdio_device.h"
#include "broadcom_bcm4329_sdpcm.h"
#include "broadcom_bcm4329_socram.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wlan_wiring.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint32_t kFunctionCount = 2u;

constexpr uint32_t kCommonCis    = cerf_sdio::kCisBase;
constexpr uint32_t kFunctionCis[kFunctionCount + 1u] = {kCommonCis, 0x1040u, 0x1080u};

constexpr uint8_t  kTplManfid    = 0x20u;
constexpr uint8_t  kTplFuncid    = 0x21u;
constexpr uint8_t  kTplFunce     = 0x22u;
constexpr uint8_t  kTplEnd       = 0xFFu;
constexpr uint8_t  kFuncidSdio   = 0x0Cu;
constexpr uint8_t  kFunceCommon  = 0x00u;
constexpr uint8_t  kFunceFunction = 0x01u;
constexpr uint8_t  kFunceFunctionLink = 0x2Au;
constexpr uint8_t  kMaxTranSpeed25Mbps = 0x32u;

constexpr uint16_t kManfidBroadcom = 0x02D0u;
constexpr uint16_t kCardIdBcm4329  = 0x4329u;

constexpr uint16_t kFn0MaxBlock       = 32u;
constexpr uint8_t  kSdio120Cccr120    = 0x22u;
constexpr uint16_t kFunctionMaxBlock[kFunctionCount + 1u] = {0u, 64u, 512u};
constexpr uint32_t kOperatingConditions = 0x00FF8000u;
constexpr uint16_t kEnableTimeoutStub = 10u;
constexpr uint8_t  kSdRevisionStub    = 0x00u;
constexpr uint8_t  kCapabilityMultiBlock = 0x02u;
constexpr uint8_t  kCapabilityS4miStub   = 0x10u;
constexpr uint16_t kHighPowerAvgMa    = 82u;
constexpr uint16_t kHighPowerMaxMa    = 345u;

constexpr uint32_t kBackplaneFunction = 1u;
constexpr uint32_t kFrameFunction     = 2u;
constexpr uint32_t kWatermark         = 0x10008u;
constexpr uint32_t kSbAddrLow         = 0x1000Au;
constexpr uint32_t kSbAddrHigh        = 0x1000Cu;
constexpr uint32_t kChipClkCsr        = 0x1000Eu;
constexpr uint32_t kSdioPullUp        = 0x1000Fu;
constexpr uint32_t kSbAccessEnd       = 0x10000u;
constexpr uint32_t kSbAccess4Byte     = 0x08000u;
constexpr uint32_t kSbOffsetMask      = 0x07FFFu;
constexpr uint32_t kSbWindowMask      = 0xFFFF8000u;

constexpr uint8_t kForceAlp        = 0x01u;
constexpr uint8_t kForceHt         = 0x02u;
constexpr uint8_t kAlpAvailRequest = 0x08u;
constexpr uint8_t kHtAvailRequest  = 0x10u;
constexpr uint8_t kHwClkRequestOff = 0x20u;
constexpr uint8_t kClkRequestMask  =
    kForceAlp | kForceHt | kAlpAvailRequest | kHtAvailRequest | kHwClkRequestOff;
constexpr uint8_t kAlpAvail        = 0x40u;
constexpr uint8_t kHtAvail         = 0x80u;

void PutManfid(std::vector<uint8_t>& out) {
    out.insert(out.end(), {kTplManfid, 4u});
    cerf::le::Append16(out, kManfidBroadcom);
    cerf::le::Append16(out, kCardIdBcm4329);
}

void PutFuncid(std::vector<uint8_t>& out) {
    out.insert(out.end(), {kTplFuncid, 2u, kFuncidSdio, 0u});
}

}

bool BroadcomBcm4329Wlan::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329Wlan::OnReady() {
    cis_.assign(kFunctionCis[kFunctionCount] + 0x40u - kCommonCis, kTplEnd);
    std::vector<uint8_t> common;
    PutManfid(common);
    PutFuncid(common);
    common.insert(common.end(), {kTplFunce, 4u, kFunceCommon});
    cerf::le::Append16(common, kFn0MaxBlock);
    common.push_back(kMaxTranSpeed25Mbps);
    common.push_back(kTplEnd);
    std::copy(common.begin(), common.end(), cis_.begin());
    for (uint32_t f = 1; f <= kFunctionCount; ++f) {
        std::vector<uint8_t> cis;
        PutFuncid(cis);
        cis.insert(cis.end(), {kTplFunce, kFunceFunctionLink, kFunceFunction, 0u, 0u});
        cerf::le::Append32(cis, 0u);
        cerf::le::Append32(cis, 0u);
        cis.push_back(0u);
        cerf::le::Append16(cis, kFunctionMaxBlock[f]);
        cerf::le::Append32(cis, kOperatingConditions);
        cis.insert(cis.end(), 6u, 0u);
        cerf::le::Append16(cis, 0u);
        cerf::le::Append16(cis, 0u);
        cerf::le::Append16(cis, kEnableTimeoutStub);
        cerf::le::Append16(cis, 0u);
        cerf::le::Append16(cis, 0u);
        cerf::le::Append16(cis, kHighPowerAvgMa);
        cerf::le::Append16(cis, kHighPowerMaxMa);
        cerf::le::Append16(cis, 0u);
        cerf::le::Append16(cis, 0u);
        PutManfid(cis);
        cis.push_back(kTplEnd);
        std::copy(cis.begin(), cis.end(), cis_.begin() + (kFunctionCis[f] - kCommonCis));
    }
    SdioCardBase::OnReady();
}

void BroadcomBcm4329Wlan::SetEnableInput(uint32_t index, bool high) {
    const bool was = Powered();
    enable_[index] = high;
    LOG(Periph, "broadcom bcm4329 wlan: enable input %u %s, powered %d\n", index,
        high ? "high" : "low", Powered() ? 1 : 0);
    ApplyPower(was);
}

void BroadcomBcm4329Wlan::SetSupply(uint32_t index, bool on) {
    const bool was = Powered();
    supply_[index] = on;
    LOG(Periph, "broadcom bcm4329 wlan: supply %u %s, powered %d\n", index, on ? "on" : "off",
        Powered() ? 1 : 0);
    ApplyPower(was);
}

void BroadcomBcm4329Wlan::ApplyPower(bool was_powered) {
    if (was_powered && !Powered()) {
        Reset();
        emu_.Get<BroadcomBcm4329Backplane>().PowerOnReset();
        emu_.Get<BroadcomBcm4329Socram>().ClearMemory();
    }
}

uint32_t BroadcomBcm4329Wlan::SlotIndex() const {
    return emu_.Get<BroadcomBcm4329WlanWiring>().SlotIndex();
}

uint32_t BroadcomBcm4329Wlan::FunctionCount() const { return kFunctionCount; }

uint8_t BroadcomBcm4329Wlan::CccrRevision() const { return kSdio120Cccr120; }

bool BroadcomBcm4329Wlan::SupportsHighSpeed() const { return true; }

uint32_t BroadcomBcm4329Wlan::OperatingConditions() const { return kOperatingConditions; }

uint8_t BroadcomBcm4329Wlan::SdRevision() const { return kSdRevisionStub; }

uint8_t BroadcomBcm4329Wlan::Capability() const {
    return kCapabilityMultiBlock | kCapabilityS4miStub;
}

bool BroadcomBcm4329Wlan::SupportsMasterPowerControl() const { return true; }

bool BroadcomBcm4329Wlan::Powered() const {
    for (bool e : enable_) if (!e) return false;
    for (bool s : supply_) if (!s) return false;
    return true;
}

uint8_t BroadcomBcm4329Wlan::FunctionsReady() const {
    const bool f2 = emu_.Get<BroadcomBcm4329SdioDevice>().Function2Ready();
    return static_cast<uint8_t>((1u << kBackplaneFunction) | (f2 ? 1u << kFrameFunction : 0u));
}

uint8_t BroadcomBcm4329Wlan::FunctionInterruptsPending() const {
    const bool f1 = emu_.Get<BroadcomBcm4329SdioDevice>().InterruptToHost();
    return static_cast<uint8_t>(f1 ? 1u << kBackplaneFunction : 0u);
}

void BroadcomBcm4329Wlan::FunctionsEnabled(uint8_t io_enable) {
    emu_.Get<BroadcomBcm4329Dongle>().Function2Enabled((io_enable & (1u << kFrameFunction)) != 0u);
}

void BroadcomBcm4329Wlan::InterruptSourceChanged() {
    SignalInterruptChange();
}

uint32_t BroadcomBcm4329Wlan::CisPointer(uint32_t function) const {
    return kFunctionCis[function];
}

uint8_t BroadcomBcm4329Wlan::CisByte(uint32_t addr) const {
    if (addr < kCommonCis || addr - kCommonCis >= cis_.size()) {
        Unmodeled("CIS read past the tuple chains", 0u, addr, 0u);
    }
    return cis_[addr - kCommonCis];
}

uint8_t BroadcomBcm4329Wlan::ReadVendorCccr(uint32_t addr) {
    Unmodeled("vendor CCCR read", 0u, addr, 0u);
}

void BroadcomBcm4329Wlan::WriteVendorCccr(uint32_t addr, uint8_t value) {
    Unmodeled("vendor CCCR write", 0u, addr, value);
}

uint8_t BroadcomBcm4329Wlan::ReadFunction(uint32_t function, uint32_t addr) {
    if (function == kBackplaneFunction) {
        if (addr >= kSbAddrLow && addr <= kSbAddrHigh) return window_[addr - kSbAddrLow];
        if (addr == kChipClkCsr) return ChipClkCsr();
        if (addr == kSdioPullUp) return pull_up_;
    }
    Unmodeled("function register read", function, addr, 0u);
}

void BroadcomBcm4329Wlan::WriteFunction(uint32_t function, uint32_t addr, uint8_t value) {
    if (function == kBackplaneFunction) {
        if (addr >= kSbAddrLow && addr <= kSbAddrHigh) {
            window_[addr - kSbAddrLow] = value;
            return;
        }
        if (addr == kChipClkCsr && (value & ~(kClkRequestMask | kAlpAvail | kHtAvail)) == 0u) {
            clk_request_ = value & kClkRequestMask;
            return;
        }
        if (addr == kSdioPullUp) {
            pull_up_ = value;
            return;
        }
        if (addr == kWatermark) {
            watermark_ = value;
            return;
        }
    }
    Unmodeled("function register write", function, addr, value);
}

uint32_t BroadcomBcm4329Wlan::WindowBase() const {
    const uint32_t base = (static_cast<uint32_t>(window_[2]) << 24) |
                          (static_cast<uint32_t>(window_[1]) << 16) |
                          (static_cast<uint32_t>(window_[0]) << 8);
    return base & kSbWindowMask;
}

uint32_t BroadcomBcm4329Wlan::BackplaneAddress(uint32_t function, uint32_t addr,
                                               uint32_t bytes) const {
    if (function != kBackplaneFunction || addr >= kSbAccessEnd || (addr & kSbAccess4Byte) == 0u) {
        Unmodeled("backplane access shape", function, addr, bytes);
    }
    return WindowBase() | (addr & kSbOffsetMask);
}

bool BroadcomBcm4329Wlan::WholeWords(uint32_t function, uint32_t addr, bool increment, uint32_t bytes) const {
    if ((addr & 3u) == 0u && (bytes & 3u) == 0u) return true;
    if (!increment) Unmodeled("fixed-address backplane access of bytes", function, addr, bytes);
    return false;
}

void BroadcomBcm4329Wlan::ReadFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                                            uint8_t* out, uint32_t bytes) {
    if (function == kBackplaneFunction && addr < kSbAccessEnd) {
        const uint32_t base = BackplaneAddress(function, addr, bytes);
        auto& backplane = emu_.Get<BroadcomBcm4329Backplane>();
        if (!WholeWords(function, addr, increment, bytes)) {
            backplane.ReadMemoryBytes(base, out, bytes);
            return;
        }
        for (uint32_t i = 0; i < bytes; i += 4u) {
            cerf::le::Put32(out + i, backplane.Read32(base + (increment ? i : 0u)));
        }
        return;
    }
    if (function == kFrameFunction) {
        emu_.Get<BroadcomBcm4329Sdpcm>().ReadBytes(out, bytes);
        return;
    }
    SdioCardBase::ReadFunctionBlock(function, addr, increment, out, bytes);
}

void BroadcomBcm4329Wlan::WriteFunctionBlock(uint32_t function, uint32_t addr, bool increment,
                                             const uint8_t* data, uint32_t bytes) {
    if (function == kBackplaneFunction && addr < kSbAccessEnd) {
        const uint32_t base = BackplaneAddress(function, addr, bytes);
        auto& backplane = emu_.Get<BroadcomBcm4329Backplane>();
        if (!WholeWords(function, addr, increment, bytes)) {
            backplane.WriteMemoryBytes(base, data, bytes);
            return;
        }
        for (uint32_t i = 0; i < bytes; i += 4u) {
            backplane.Write32(base + (increment ? i : 0u), cerf::le::U32(data, i));
        }
        return;
    }
    if (function == kFrameFunction) {
        emu_.Get<BroadcomBcm4329Sdpcm>().HostBytes(data, bytes);
        return;
    }
    SdioCardBase::WriteFunctionBlock(function, addr, increment, data, bytes);
}

void BroadcomBcm4329Wlan::TransferEnded(uint32_t function, bool write) {
    if (function != kFrameFunction) return;
    auto& sdpcm = emu_.Get<BroadcomBcm4329Sdpcm>();
    if (write) {
        sdpcm.HostFrameDone();
    } else {
        sdpcm.ReadDone();
    }
}

uint8_t BroadcomBcm4329Wlan::ChipClkCsr() const {
    uint8_t status = 0u;
    if ((clk_request_ & (kForceAlp | kAlpAvailRequest | kForceHt | kHtAvailRequest)) != 0u) {
        status |= kAlpAvail;
    }
    if ((clk_request_ & (kForceHt | kHtAvailRequest)) != 0u) status |= kHtAvail;
    return clk_request_ | status;
}

void BroadcomBcm4329Wlan::ResetFunctions() {
    window_.fill(0u);
    clk_request_ = 0u;
    pull_up_     = 0u;
    watermark_   = 0u;
    if (emu_.Get<BroadcomBcm4329SdioDevice>().BackplaneResetOnSdioReset()) {
        emu_.Get<BroadcomBcm4329Backplane>().PowerOnReset();
    }
}

void BroadcomBcm4329Wlan::SaveFunctions(StateWriter& w) {
    for (bool e : enable_) w.Write<uint8_t>("bcm4329_wlan_enable", e ? 1u : 0u);
    for (bool s : supply_) w.Write<uint8_t>("bcm4329_wlan_supply", s ? 1u : 0u);
    for (uint8_t b : window_) w.Write<uint8_t>("bcm4329_wlan_sb_window", b);
    w.Write<uint8_t>("bcm4329_wlan_clk_request", clk_request_);
    w.Write<uint8_t>("bcm4329_wlan_pull_up", pull_up_);
    w.Write<uint8_t>("bcm4329_wlan_watermark", watermark_);
    emu_.Get<BroadcomBcm4329Backplane>().SaveState(w);
}

void BroadcomBcm4329Wlan::RestoreFunctions(StateReader& r) {
    for (bool& e : enable_) {
        uint8_t v = 0u;
        r.Read("bcm4329_wlan_enable", v);
        e = v != 0u;
    }
    for (bool& s : supply_) {
        uint8_t v = 0u;
        r.Read("bcm4329_wlan_supply", v);
        s = v != 0u;
    }
    for (uint8_t& b : window_) r.Read("bcm4329_wlan_sb_window", b);
    r.Read("bcm4329_wlan_clk_request", clk_request_);
    r.Read("bcm4329_wlan_pull_up", pull_up_);
    r.Read("bcm4329_wlan_watermark", watermark_);
    emu_.Get<BroadcomBcm4329Backplane>().RestoreState(r);
}

REGISTER_SERVICE(BroadcomBcm4329Wlan);

}
