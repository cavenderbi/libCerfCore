#include "msm8255_adsp_task.h"

#include "msm8255_reg_fields.h"

namespace cerfcore {

uint64_t Msm8255AdspCommand::Field(uint32_t first, uint32_t count) const {
    uint64_t value = 0;
    for (uint32_t i = count; i-- > 0;) value = msm8255_reg_fields::AppendHalf(value, words[first + i]);
    return value;
}

}
