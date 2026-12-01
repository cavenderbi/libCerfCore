#include "broadcom_bcm4329_dongle.h"

#include "broadcom_bcm4329_arp_agent.h"
#include "broadcom_bcm4329_data_path.h"
#include "broadcom_bcm4329_offloads.h"
#include "broadcom_bcm4329_radio.h"
#include "broadcom_bcm4329_sdio_device.h"
#include "broadcom_bcm4329_sdpcm.h"
#include "broadcom_bcm4329_socram.h"
#include "broadcom_bcm4329_wifi_part_id.h"
#include "broadcom_bcm4329_wl_commands.h"
#include "broadcom_bcm4329_wl_scan.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <iterator>

namespace cerfcore {

namespace {

constexpr uint32_t kSdpcmProtocolVersion = 4u;
constexpr uint32_t kMailboxVersionShift  = 16u;
constexpr uint32_t kMailboxVersionMask   = 0xFFu;

constexpr uint32_t kHostMailboxHostInt   = 1u << 3;
constexpr uint32_t kHostDataDeviceReady  = 0x02u;

constexpr uint32_t kSbMailboxIntAck      = 1u << 1;

struct FirmwareBuild {
    const char* version;
    uint8_t     bdc_version;
    uint32_t    private_oid_count;
    uint32_t    bss_info_version;
    uint32_t    bss_info_bytes;
};

constexpr FirmwareBuild kFirmwareBuilds[] = {
    {"4.218.234.31", 2u, 0x13Eu, 109u, 128u},
    {"4.218.234.29", 2u, 0x133u, 109u, 128u},
    {"4.218.234.15", 1u, 0x133u, 108u, 124u},
};

constexpr uint32_t kUnknownBuildStub = 0u;

}

bool BroadcomBcm4329Dongle::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

void BroadcomBcm4329Dongle::Start() {
    build_   = IdentifyBuild();
    running_ = true;
    emu_.Get<BroadcomBcm4329WlCommands>().Boot(NvramVars());
    LOG(Periph, "broadcom bcm4329 dongle: firmware started\n");
}

bool BroadcomBcm4329Dongle::FirmwareCarriesName(const std::string& name) const {
    const std::vector<uint8_t> image =
        emu_.Get<BroadcomBcm4329Socram>().ReadMemory(0u, BroadcomBcm4329Socram::kMemorySize);
    std::vector<uint8_t> needle(1u, 0u);
    needle.insert(needle.end(), name.begin(), name.end());
    needle.push_back(0u);
    return std::search(image.begin(), image.end(), needle.begin(), needle.end()) != image.end();
}

uint32_t BroadcomBcm4329Dongle::IdentifyBuild() const {
    for (uint32_t i = 0; i < std::size(kFirmwareBuilds); ++i) {
        if (FirmwareCarriesName(kFirmwareBuilds[i].version)) return i;
    }
    LOG(Periph, "broadcom bcm4329 dongle: unknown firmware build, modeled as %s\n",
        kFirmwareBuilds[kUnknownBuildStub].version);
    return kUnknownBuildStub;
}

uint8_t BroadcomBcm4329Dongle::BdcVersion() const {
    return kFirmwareBuilds[build_].bdc_version;
}

uint32_t BroadcomBcm4329Dongle::PrivateOidCount() const {
    return kFirmwareBuilds[build_].private_oid_count;
}

uint32_t BroadcomBcm4329Dongle::BssInfoVersion() const {
    return kFirmwareBuilds[build_].bss_info_version;
}

uint32_t BroadcomBcm4329Dongle::BssInfoBytes() const {
    return kFirmwareBuilds[build_].bss_info_bytes;
}

std::vector<std::string> BroadcomBcm4329Dongle::NvramVars() const {
    auto& socram = emu_.Get<BroadcomBcm4329Socram>();
    const uint32_t token_addr = BroadcomBcm4329Socram::kMemorySize - 4u;
    const uint32_t token = socram.ReadMemory32(token_addr);
    const uint32_t words = token & 0xFFFFu;
    if (((~token >> 16) & 0xFFFFu) != words || words * 4u > token_addr) {
        Unmodeled("NVRAM length token", token);
    }
    const std::vector<uint8_t> bytes = socram.ReadMemory(token_addr - words * 4u, words * 4u);
    std::vector<std::string> vars;
    std::string current;
    for (uint8_t b : bytes) {
        if (b != 0u) {
            current.push_back(static_cast<char>(b));
        } else if (!current.empty()) {
            vars.push_back(current);
            current.clear();
        }
    }
    if (!current.empty()) vars.push_back(current);
    return vars;
}

void BroadcomBcm4329Dongle::Stop() {
    if (running_) LOG(Periph, "broadcom bcm4329 dongle: firmware stopped\n");
    running_ = false;
    emu_.Get<BroadcomBcm4329SdioDevice>().SetFunction2Ready(false);
    emu_.Get<BroadcomBcm4329Sdpcm>().Reset();
    emu_.Get<BroadcomBcm4329WlScan>().Stop();
    emu_.Get<BroadcomBcm4329Radio>().Stop();
}

void BroadcomBcm4329Dongle::Function2Enabled(bool enabled) {
    auto& sdio = emu_.Get<BroadcomBcm4329SdioDevice>();
    if (!enabled) {
        sdio.SetFunction2Ready(false);
        return;
    }
    if (!running_) return;
    const uint32_t version =
        (sdio.HostProtocolWord() >> kMailboxVersionShift) & kMailboxVersionMask;
    if (version != kSdpcmProtocolVersion) {
        Unmodeled("host SDPCM protocol version", sdio.HostProtocolWord());
    }
    emu_.Get<BroadcomBcm4329Sdpcm>().SendCredit();
    sdio.SetFunction2Ready(true);
    sdio.PostToHost(kHostMailboxHostInt,
                    kHostDataDeviceReady | (kSdpcmProtocolVersion << kMailboxVersionShift));
    LOG(Periph, "broadcom bcm4329 dongle: function 2 ready, device ready posted\n");
}

void BroadcomBcm4329Dongle::HostMailbox(uint32_t bits) {
    if (bits == kSbMailboxIntAck) return;
    Unmodeled("to-device mailbox bits", bits);
}

void BroadcomBcm4329Dongle::SaveState(StateWriter& w) {
    w.Write<uint8_t>("bcm4329_dongle_running", running_ ? 1u : 0u);
    w.Write<uint32_t>("bcm4329_dongle_build", build_);
    emu_.Get<BroadcomBcm4329Sdpcm>().SaveState(w);
    emu_.Get<BroadcomBcm4329WlCommands>().SaveState(w);
    emu_.Get<BroadcomBcm4329Offloads>().SaveState(w);
    emu_.Get<BroadcomBcm4329ArpAgent>().SaveState(w);
    emu_.Get<BroadcomBcm4329DataPath>().SaveState(w);
}

void BroadcomBcm4329Dongle::RestoreState(StateReader& r) {
    uint8_t running = 0u;
    r.Read("bcm4329_dongle_running", running);
    running_ = running != 0u;
    r.Read("bcm4329_dongle_build", build_);
    emu_.Get<BroadcomBcm4329Sdpcm>().RestoreState(r);
    emu_.Get<BroadcomBcm4329WlCommands>().RestoreState(r);
    emu_.Get<BroadcomBcm4329Offloads>().RestoreState(r);
    emu_.Get<BroadcomBcm4329ArpAgent>().RestoreState(r);
    emu_.Get<BroadcomBcm4329DataPath>().RestoreState(r);
}

void BroadcomBcm4329Dongle::Unmodeled(const char* what, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 dongle: %s 0x%08X is not modeled", what, value);
}

REGISTER_SERVICE(BroadcomBcm4329Dongle);

}
