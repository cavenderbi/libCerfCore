#pragma once

#include <cstdint>
#include <vector>

namespace cerfcore {

struct BroadcomBcm4329OidReply {
    uint32_t             status = 0u;
    std::vector<uint8_t> data;
    uint32_t             needed = 0u;
};

namespace bcm4329_ndis {

inline constexpr uint32_t kBufferOverflow = 0x80000005u;
inline constexpr uint32_t kInvalidLength  = 0xC0010014u;
inline constexpr uint32_t kInvalidData    = 0xC0010015u;
inline constexpr uint32_t kNotSupported   = 0xC00000BBu;
inline constexpr uint32_t kInvalidOid     = 0xC0010017u;
inline constexpr uint32_t kDefaultNeeded  = 4u;
inline constexpr uint32_t kListHeaderBytes = 12u;
inline constexpr uint8_t  kObjectTypeDefault = 0x80u;

bool ObjectHeaderMatches(const std::vector<uint8_t>& in, uint8_t revision, uint32_t size);
std::vector<uint8_t> AlgorithmList(const std::vector<uint32_t>& entries);
BroadcomBcm4329OidReply Written(std::vector<uint8_t> data, uint32_t out_len);

}

}
