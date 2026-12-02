#pragma once

#include "../sh77xx_pen_line_panel.h"
#include "../../peripherals/touch/pen_zone_contact.h"

#include <cstdint>

namespace cerfcore {

class Hp600TouchPanel : public Sh77xxPenLinePanel {
public:
    using Sh77xxPenLinePanel::Sh77xxPenLinePanel;

    bool ShouldRegister() override;

    void ApplyPen(const HostPenInput::Pen& pen) override;
    void ResetPen() override;

    void PressRaw(uint16_t adc_x, uint16_t adc_y);
    void ReleaseRaw();

    uint16_t ReadPlate(Plate plate);

protected:
    Sh77xxIntcPin PenLine() const override { return Sh77xxIntcPin::kIrq3; }

private:
    PenZoneContact contact_;
};

}
