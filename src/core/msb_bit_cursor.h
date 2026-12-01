#pragma once

#include "msb_bit_reader.h"

#include <cstddef>
#include <cstdint>

namespace cerfcore {

class MsbBitCursor {
public:
    MsbBitCursor(const uint8_t* data, size_t bytes);

    uint32_t Get(uint32_t bits);
    void     Skip(uint32_t bits);
    size_t   Position() const;
    void     Seek(size_t bit);
    bool     Ok() const { return ok_; }

private:
    const uint8_t* data_  = nullptr;
    size_t         bytes_ = 0;
    MsbBitReader   reader_;
    bool           ok_ = true;
};

}
