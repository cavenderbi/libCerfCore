#include "broadcom_bcm4329_hci.h"

#include "../../core/board_parts.h"
#include "broadcom_bcm4329_bluetooth_part_id.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr uint8_t kStatusSuccess = 0x00u;

constexpr uint16_t kOpSetEventMask                    = 0x0C01u;
constexpr uint16_t kOpReadPageTimeout                 = 0x0C17u;
constexpr uint16_t kOpWritePageTimeout                = 0x0C18u;
constexpr uint16_t kOpReadScanEnable                  = 0x0C19u;
constexpr uint16_t kOpWriteScanEnable                 = 0x0C1Au;
constexpr uint16_t kOpWriteClassOfDevice              = 0x0C24u;
constexpr uint16_t kOpSetAfhHostChannelClassification = 0x0C3Fu;
constexpr uint16_t kOpWriteInquiryMode                = 0x0C45u;
constexpr uint16_t kOpWriteExtendedInquiryResponse    = 0x0C52u;
constexpr uint16_t kOpWriteSimplePairingMode          = 0x0C56u;
constexpr uint16_t kOpReadLocalSupportedFeatures      = 0x1003u;
constexpr uint16_t kOpReadBufferSize                  = 0x1005u;

constexpr uint64_t kDefaultEventMask   = 0x00001FFFFFFFFFFFull;
constexpr uint16_t kDefaultPageTimeout = 0x2000u;
constexpr uint8_t  kInquiryModeLast    = 2u;
constexpr uint8_t  kSspModeLast        = 1u;
constexpr uint8_t  kScanEnableLast     = 3u;
constexpr uint8_t  kEirFecLast         = 1u;
constexpr uint8_t  kAfhReservedBit79   = 0x80u;
constexpr size_t   kClassOfDeviceBytes = 3u;
constexpr size_t   kEventMaskBytes     = 8u;

constexpr uint16_t kAclDataPacketLength = 1021u;
constexpr uint8_t  kScoDataPacketLength = 64u;
constexpr uint16_t kTotalAclDataPackets = 6u;
constexpr uint16_t kTotalScoDataPackets = 1u;
constexpr uint8_t  kLmpFeatures[8]      = {0xBFu, 0xFEu, 0x8Fu, 0xFEu, 0x9Bu, 0xFFu, 0x79u, 0x83u};

}

bool BroadcomBcm4329Hci::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Bluetooth);
}

void BroadcomBcm4329Hci::Reset() {
    std::lock_guard<std::mutex> lk(mu_);
    event_mask_      = kDefaultEventMask;
    page_timeout_    = kDefaultPageTimeout;
    inquiry_mode_    = 0u;
    ssp_mode_        = 0u;
    scan_enable_     = 0u;
    class_of_device_ = 0u;
    afh_host_classification_.fill(0u);
    eir_fec_ = 0u;
    eir_.fill(0u);
}

bool BroadcomBcm4329Hci::Execute(uint16_t opcode, const uint8_t* params, size_t n, std::vector<uint8_t>& ret) {
    std::lock_guard<std::mutex> lk(mu_);
    if (opcode == kOpReadBufferSize && n == 0u) {
        ret = {kStatusSuccess,
               static_cast<uint8_t>(kAclDataPacketLength & 0xFFu),
               static_cast<uint8_t>(kAclDataPacketLength >> 8),
               kScoDataPacketLength,
               static_cast<uint8_t>(kTotalAclDataPackets & 0xFFu),
               static_cast<uint8_t>(kTotalAclDataPackets >> 8),
               static_cast<uint8_t>(kTotalScoDataPackets & 0xFFu),
               static_cast<uint8_t>(kTotalScoDataPackets >> 8)};
        return true;
    }
    if (opcode == kOpReadLocalSupportedFeatures && n == 0u) {
        ret = {kStatusSuccess};
        ret.insert(ret.end(), std::begin(kLmpFeatures), std::end(kLmpFeatures));
        return true;
    }
    if (opcode == kOpReadPageTimeout && n == 0u) {
        ret = {kStatusSuccess, static_cast<uint8_t>(page_timeout_ & 0xFFu), static_cast<uint8_t>(page_timeout_ >> 8)};
        return true;
    }
    if (opcode == kOpReadScanEnable && n == 0u) {
        ret = {kStatusSuccess, scan_enable_};
        return true;
    }
    if (opcode == kOpSetEventMask && n == kEventMaskBytes) {
        event_mask_ = cerf::le::U64(params);
    } else if (opcode == kOpWritePageTimeout && n == 2u && cerf::le::U16(params) != 0u) {
        page_timeout_ = cerf::le::U16(params);
    } else if (opcode == kOpWriteScanEnable && n == 1u && params[0] <= kScanEnableLast) {
        scan_enable_ = params[0];
    } else if (opcode == kOpWriteInquiryMode && n == 1u && params[0] <= kInquiryModeLast) {
        inquiry_mode_ = params[0];
    } else if (opcode == kOpWriteSimplePairingMode && n == 1u && params[0] <= kSspModeLast) {
        ssp_mode_ = params[0];
    } else if (opcode == kOpSetAfhHostChannelClassification && n == kAfhClassificationBytes &&
               (params[kAfhClassificationBytes - 1u] & kAfhReservedBit79) == 0u) {
        std::copy_n(params, n, afh_host_classification_.begin());
    } else if (opcode == kOpWriteClassOfDevice && n == kClassOfDeviceBytes) {
        class_of_device_ = cerf::le::U24(params);
    } else if (opcode == kOpWriteExtendedInquiryResponse && n == 1u + kEirBytes && params[0] <= kEirFecLast) {
        eir_fec_ = params[0];
        std::copy_n(params + 1, kEirBytes, eir_.begin());
    } else {
        return false;
    }
    ret = {kStatusSuccess};
    return true;
}

bool BroadcomBcm4329Hci::EventEnabled(uint64_t event_bit) {
    std::lock_guard<std::mutex> lk(mu_);
    return (event_mask_ & event_bit) != 0u;
}

void BroadcomBcm4329Hci::SaveState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mu_);
    w.Write<uint64_t>("bcm4329_event_mask", event_mask_);
    w.Write<uint16_t>("bcm4329_page_timeout", page_timeout_);
    w.Write<uint8_t>("bcm4329_inquiry_mode", inquiry_mode_);
    w.Write<uint8_t>("bcm4329_ssp_mode", ssp_mode_);
    w.Write<uint8_t>("bcm4329_scan_enable", scan_enable_);
    w.Write<uint32_t>("bcm4329_class_of_device", class_of_device_);
    w.WriteBytes("bcm4329_afh_host_classification", afh_host_classification_.data(),
                 afh_host_classification_.size());
    w.Write<uint8_t>("bcm4329_eir_fec", eir_fec_);
    w.WriteBytes("bcm4329_eir", eir_.data(), eir_.size());
}

void BroadcomBcm4329Hci::RestoreState(StateReader& r) {
    std::lock_guard<std::mutex> lk(mu_);
    r.Read("bcm4329_event_mask", event_mask_);
    r.Read("bcm4329_page_timeout", page_timeout_);
    r.Read("bcm4329_inquiry_mode", inquiry_mode_);
    r.Read("bcm4329_ssp_mode", ssp_mode_);
    r.Read("bcm4329_scan_enable", scan_enable_);
    r.Read("bcm4329_class_of_device", class_of_device_);
    r.ReadBytes("bcm4329_afh_host_classification", afh_host_classification_.data(),
                afh_host_classification_.size());
    r.Read("bcm4329_eir_fec", eir_fec_);
    r.ReadBytes("bcm4329_eir", eir_.data(), eir_.size());
}

REGISTER_SERVICE(BroadcomBcm4329Hci);

}
