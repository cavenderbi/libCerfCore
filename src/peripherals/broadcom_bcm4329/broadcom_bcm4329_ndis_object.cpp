#include "broadcom_bcm4329_ndis_object.h"

#include <cerfcore/core/byte_order.h>

namespace cerfcore::bcm4329_ndis {

namespace {

constexpr uint8_t  kListRevision   = 1u;
constexpr uint32_t kListObjectSize = 16u;

}

bool ObjectHeaderMatches(const std::vector<uint8_t>& in, uint8_t revision, uint32_t size) {
    return in[0] == kObjectTypeDefault && in[1] == revision && cerf::le::U16(in.data(), 2u) == size;
}

std::vector<uint8_t> AlgorithmList(const std::vector<uint32_t>& entries) {
    std::vector<uint8_t> data(kListHeaderBytes, 0u);
    data[0] = kObjectTypeDefault;
    data[1] = kListRevision;
    cerf::le::Put16(data.data() + 2u, static_cast<uint16_t>(kListObjectSize));
    cerf::le::Put32(data.data() + 4u, static_cast<uint32_t>(entries.size()));
    cerf::le::Put32(data.data() + 8u, static_cast<uint32_t>(entries.size()));
    for (const uint32_t entry : entries) cerf::le::Append32(data, entry);
    return data;
}

BroadcomBcm4329OidReply Written(std::vector<uint8_t> data, uint32_t out_len) {
    if (data.size() > out_len) return {kBufferOverflow, {}, static_cast<uint32_t>(data.size())};
    return {0u, std::move(data), 0u};
}

}
