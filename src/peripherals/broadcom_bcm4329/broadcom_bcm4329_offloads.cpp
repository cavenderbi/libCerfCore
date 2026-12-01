#include "broadcom_bcm4329_offloads.h"

#include "broadcom_bcm4329_wifi_part_id.h"

#include "../../core/board_parts.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>

namespace cerfcore {

namespace {

constexpr char kFilterAdd[]        = "pkt_filter_add";
constexpr char kFilterEnable[]     = "pkt_filter_enable";
constexpr char kFilterMode[]       = "pkt_filter_mode";

constexpr uint32_t kFilterTypePatternMatch = 0u;
constexpr uint32_t kFilterHeaderBytes      = 20u;

constexpr size_t kEtherAddressBytes = 12u;
constexpr size_t kAddressBase       = 4u;
constexpr size_t kBodyBias          = 18u;

}

bool BroadcomBcm4329Offloads::ShouldRegister() {
    return emu_.Get<BoardParts>().Has(PartId::BroadcomBcm4329Wifi);
}

bool BroadcomBcm4329Offloads::Handles(const std::string& iovar) const {
    return iovar == kFilterAdd || iovar == kFilterEnable || iovar == kFilterMode;
}

void BroadcomBcm4329Offloads::Set(const std::string& iovar, const std::vector<uint8_t>& value) {
    if (iovar == kFilterAdd) {
        AddFilter(value);
    } else if (iovar == kFilterEnable) {
        EnableFilter(value);
    } else if (iovar == kFilterMode) {
        filter_mode_ = Word(iovar, value, 0u);
    } else {
        Unmodeled(iovar, 0u);
    }
}

uint32_t BroadcomBcm4329Offloads::Word(const std::string& iovar, const std::vector<uint8_t>& value,
                                       uint32_t index) const {
    if (value.size() < (index + 1u) * 4u) Unmodeled(iovar, static_cast<uint32_t>(value.size()));
    return cerf::le::U32(value.data(), index * 4u);
}

void BroadcomBcm4329Offloads::AddFilter(const std::vector<uint8_t>& value) {
    Filter filter;
    filter.id = Word(kFilterAdd, value, 0u);
    const uint32_t type = Word(kFilterAdd, value, 1u);
    if (type != kFilterTypePatternMatch) Unmodeled("pkt_filter_add type", type);
    filter.negate = Word(kFilterAdd, value, 2u);
    filter.offset = Word(kFilterAdd, value, 3u);
    const uint32_t size = Word(kFilterAdd, value, 4u);
    if (value.size() < kFilterHeaderBytes + 2u * size) Unmodeled("pkt_filter_add size", size);
    const auto mask = value.begin() + kFilterHeaderBytes;
    filter.mask.assign(mask, mask + size);
    filter.pattern.assign(mask + size, mask + 2u * size);
    const auto existing = std::find_if(filters_.begin(), filters_.end(),
                                       [&](const Filter& f) { return f.id == filter.id; });
    if (existing != filters_.end()) Unmodeled("pkt_filter_add of an installed id", filter.id);
    filters_.push_back(std::move(filter));
}

void BroadcomBcm4329Offloads::EnableFilter(const std::vector<uint8_t>& value) {
    const uint32_t id     = Word(kFilterEnable, value, 0u);
    const uint32_t enable = Word(kFilterEnable, value, 1u);
    const auto it = std::find_if(filters_.begin(), filters_.end(),
                                 [&](const Filter& f) { return f.id == id; });
    if (it == filters_.end()) Unmodeled("pkt_filter_enable of an unknown id", id);
    it->enabled = enable != 0u;
}

bool BroadcomBcm4329Offloads::Forwards(const std::vector<uint8_t>& packet) const {
    bool enabled = false;
    bool matched = false;
    for (const Filter& f : filters_) {
        if (!f.enabled) continue;
        enabled = true;
        if (Matches(f, packet)) {
            matched = true;
            break;
        }
    }
    if (!enabled) return true;
    return static_cast<uint8_t>(filter_mode_) == (matched ? 1u : 0u);
}

bool BroadcomBcm4329Offloads::Matches(const Filter& filter, const std::vector<uint8_t>& packet) const {
    const size_t size = filter.pattern.size();
    if (filter.offset + size > packet.size()) return false;
    bool equal = true;
    for (size_t k = 0; equal && k < size; ++k) {
        size_t at = kBodyBias + k;
        if (filter.offset >= kEtherAddressBytes) {
            at = kBodyBias + filter.offset + k;
        } else if (k < kEtherAddressBytes - filter.offset) {
            at = kAddressBase + filter.offset + k;
        }
        if (at >= packet.size()) Unmodeled("pkt_filter byte past the packet end", static_cast<uint32_t>(at));
        equal = (packet[at] & filter.mask[k]) == filter.pattern[k];
    }
    return equal != (filter.negate != 0u);
}

void BroadcomBcm4329Offloads::Reset() {
    filter_mode_ = 0u;
    filters_.clear();
}

void BroadcomBcm4329Offloads::SaveState(StateWriter& w) {
    w.Write<uint32_t>("bcm4329_offload_filter_mode", filter_mode_);
    w.Write<uint32_t>("bcm4329_offload_filters", static_cast<uint32_t>(filters_.size()));
    for (const Filter& f : filters_) {
        w.Write<uint32_t>("bcm4329_offload_filter_id", f.id);
        w.Write<uint32_t>("bcm4329_offload_filter_negate", f.negate);
        w.Write<uint32_t>("bcm4329_offload_filter_offset", f.offset);
        w.Write<uint8_t>("bcm4329_offload_filter_enabled", f.enabled ? 1u : 0u);
        w.Write<uint32_t>("bcm4329_offload_filter_bytes", static_cast<uint32_t>(f.mask.size()));
        w.WriteBytes("bcm4329_offload_filter_mask", f.mask.data(), f.mask.size());
        w.WriteBytes("bcm4329_offload_filter_pattern", f.pattern.data(), f.pattern.size());
    }
}

void BroadcomBcm4329Offloads::RestoreState(StateReader& r) {
    r.Read("bcm4329_offload_filter_mode", filter_mode_);
    uint32_t count = 0u;
    r.Read("bcm4329_offload_filters", count);
    filters_.assign(count, Filter{});
    for (Filter& f : filters_) {
        r.Read("bcm4329_offload_filter_id", f.id);
        r.Read("bcm4329_offload_filter_negate", f.negate);
        r.Read("bcm4329_offload_filter_offset", f.offset);
        uint8_t enabled = 0u;
        r.Read("bcm4329_offload_filter_enabled", enabled);
        f.enabled = enabled != 0u;
        uint32_t bytes = 0u;
        r.Read("bcm4329_offload_filter_bytes", bytes);
        f.mask.resize(bytes);
        f.pattern.resize(bytes);
        r.ReadBytes("bcm4329_offload_filter_mask", f.mask.data(), f.mask.size());
        r.ReadBytes("bcm4329_offload_filter_pattern", f.pattern.data(), f.pattern.size());
    }
}

void BroadcomBcm4329Offloads::Unmodeled(const std::string& iovar, uint32_t value) const {
    emu_.Get<Fatal>().Die("broadcom bcm4329 offloads: %s 0x%08X is not modeled", iovar.c_str(),
                          value);
}

REGISTER_SERVICE(BroadcomBcm4329Offloads);

}
