#pragma once

#include "ipv4_packet.h"

#include <cstddef>
#include <cstdint>

namespace cerfcore {

namespace cerf::inet {

constexpr size_t  kDot11DataHeaderSize = 24;
constexpr uint8_t kRfc1042Header[]     = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00};
constexpr size_t  kRfc1042Size         = sizeof(kRfc1042Header);
constexpr size_t  kDot11OffType        = kDot11DataHeaderSize + kRfc1042Size;
constexpr size_t  kEthSnapOffType      = kEthHeaderSize + kRfc1042Size;

}

}
