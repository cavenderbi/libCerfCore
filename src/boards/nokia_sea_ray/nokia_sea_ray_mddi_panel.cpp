#include "../../socs/msm8255/msm8255_gpio_bus.h"
#include "../../socs/msm8255/msm8255_mddi_client.h"

#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>
#include <cerfcore/boards/board_context.h>
#include "nokia_sea_ray_family_id.h"
#include "nokia_sea_ray_panel_dcs.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace cerfcore {

namespace {

constexpr uint16_t kPanelWidth  = kNokiaSeaRayPanelWidth;
constexpr uint16_t kPanelHeight = kNokiaSeaRayPanelHeight;

constexpr uint16_t kMfrName    = 0u;
constexpr uint16_t kProductCode = 0u;

constexpr uint32_t kBridgeResetPin = 78u;

constexpr uint32_t kIdRegister = 0u;
constexpr uint32_t kIdValue    = 0x000100A0u;

constexpr uint32_t kRegTrigger    = 2336u;
constexpr uint32_t kRegPacket     = 2340u;
constexpr uint32_t kRegPayloadLo  = 2344u;
constexpr uint32_t kRegPayloadHi  = 2348u;
constexpr uint32_t kRegReadResult = 2548u;

constexpr uint32_t kDsiShortWrite0 = 0x05u;
constexpr uint32_t kDsiRead        = 0x06u;
constexpr uint32_t kDsiShortWrite1 = 0x15u;
constexpr uint32_t kDsiLongWrite   = 0x39u;

constexpr uint32_t kPacketTypeMask  = 0xFFu;
constexpr uint32_t kPacketCountShift = 16u;
constexpr uint32_t kByteMask        = 0xFFu;

constexpr uint32_t kMaxPayloadBytes = 8u;

constexpr uint32_t kTriggerShortPacket = 1u;
constexpr uint32_t kTriggerLongPacket  = 13u;

constexpr uint32_t kBytesPerPixel = 2u;
constexpr uint32_t kStrideBytes   = kPanelWidth * kBytesPerPixel;
constexpr uint32_t kSurfaceBytes  = kStrideBytes * kPanelHeight;

constexpr uint16_t kVideoFormatRgb565 = 0x4565u;
constexpr uint16_t kVideoFormatPacked = 0x1000u;
constexpr uint16_t kVideoAttributes   = 0x00C3u;

class NokiaSeaRayMddiPanel : public Msm8255MddiClient {
public:
    using Msm8255MddiClient::Msm8255MddiClient;

    bool ShouldRegister() override {
        auto* bd = emu_.TryGet<BoardContext>();
        return bd && bd->GetBoardFamilyId() == BoardFamilyId::NokiaSeaRay;
    }

    void OnReady() override {
        dcs_ = &emu_.Get<NokiaSeaRayPanelDcs>();
        emu_.Get<GuestCpuReset>().RegisterResetListener(
            [this](ResetLineKind) { PowerOnReset(); });
        emu_.Get<Msm8255GpioBus>().AddOutputListener(kBridgeResetPin, [this](Msm8255GpioOutput level) {
            SetBridgeResetLine(level == Msm8255GpioOutput::kLow);
        });
    }

    Msm8255MddiClientCapability Capability() const override {
        return {kPanelWidth, kPanelHeight, kPanelWidth, kPanelHeight,
                kMfrName,    kProductCode};
    }

    uint32_t ReadRegister(uint32_t address) override {
        RequireBridgeReleased("read client register", address);
        if (address == kIdRegister) {
            return kIdValue;
        }
        if (address == kRegReadResult && read_armed_) {
            read_armed_ = false;
            return read_result_;
        }
        emu_.Get<Fatal>().Die(
            "nokia lumia 800 mddi panel: the display driver read client "
            "register %u, and this panel answers only register %u and an armed "
            "command result", address, kIdRegister);
    }

    void WriteRegister(uint32_t address, uint32_t value) override {
        RequireBridgeReleased("wrote client register", address);
        switch (address) {
            case kRegPacket:    packet_     = value; return;
            case kRegPayloadLo: payload_lo_ = value; return;
            case kRegPayloadHi: payload_hi_ = value; return;
            case kRegTrigger:   ExecutePacket(value); return;
            default:            break;
        }
        if (IsConfiguredRegister(address)) {
            return;
        }
        emu_.Get<Fatal>().Die(
            "nokia lumia 800 mddi panel: the display driver wrote 0x%08X to "
            "client register %u, and this panel models no such register",
            value, address);
    }

    void WriteVideoStream(const Msm8255MddiVideoStream& video,
                          const uint8_t* data, uint32_t data_bytes) override {
        RequireBridgeReleased("streamed pixels to row", video.y_start);
        if ((video.format_descriptor & ~kVideoFormatPacked) != kVideoFormatRgb565) {
            emu_.Get<Fatal>().Die(
                "nokia lumia 800 mddi panel: the display driver streamed "
                "pixels in data format 0x%04X, and this panel accepts 0x%04X "
                "packed or byte-aligned",
                video.format_descriptor, kVideoFormatRgb565);
        }
        if (video.pixel_attributes != kVideoAttributes) {
            emu_.Get<Fatal>().Die(
                "nokia lumia 800 mddi panel: the display driver streamed "
                "pixels with attributes 0x%04X, and this panel accepts 0x%04X",
                video.pixel_attributes, kVideoAttributes);
        }
        RequireWindow(video);
        RequireRun(video, data_bytes);

        const uint32_t offset = static_cast<uint32_t>(video.y_start) *
                                    kStrideBytes +
                                static_cast<uint32_t>(video.x_start) *
                                    kBytesPerPixel;
        std::copy(data, data + data_bytes, surface_.begin() + offset);

        if (!streamed_) {
            streamed_ = true;
            LOG(Lcd, "NokiaSeaRayMddiPanel: first streamed run, window "
                     "%u,%u..%u,%u, %u pixels from %u,%u\n",
                video.x_left_edge, video.y_top_edge, video.x_right_edge,
                video.y_bottom_edge, video.pixel_count, video.x_start,
                video.y_start);
        }
    }

    Msm8255MddiSurface Surface() const override {
        const NokiaSeaRayPanelWindow window = dcs_->Window();
        return {surface_.data(),
                kStrideBytes,
                kPanelWidth,
                kPanelHeight,
                PanelPixelFormat::kRgb565Le,
                window.shows,
                window.partial,
                window.first_line,
                window.last_line};
    }

    void SaveState(StateWriter& w) override {
        w.WriteBytes("surface", surface_.data(), surface_.size());
        w.Write<uint32_t>("packet", packet_);
        w.Write<uint32_t>("payload_lo", payload_lo_);
        w.Write<uint32_t>("payload_hi", payload_hi_);
        w.Write<uint32_t>("read_result", read_result_);
        w.Write<uint32_t>("read_armed", read_armed_ ? 1u : 0u);
        w.Write<uint32_t>("bridge_reset_held", bridge_reset_held_ ? 1u : 0u);
        dcs_->SaveState(w);
    }

    void RestoreState(StateReader& r) override {
        uint32_t armed = 0;
        uint32_t held  = 0;
        r.ReadBytes("surface", surface_.data(), surface_.size());
        r.Read("packet", packet_);
        r.Read("payload_lo", payload_lo_);
        r.Read("payload_hi", payload_hi_);
        r.Read("read_result", read_result_);
        r.Read("read_armed", armed);
        r.Read("bridge_reset_held", held);
        dcs_->RestoreState(r);
        read_armed_        = armed != 0u;
        bridge_reset_held_ = held != 0u;
    }

private:
    void PowerOnReset() {
        ResetBridgeRegisters();
        streamed_ = false;
        std::fill(surface_.begin(), surface_.end(), uint8_t{0});
    }

    void ResetBridgeRegisters() {
        packet_      = 0;
        payload_lo_  = 0;
        payload_hi_  = 0;
        read_result_ = 0;
        read_armed_  = false;
    }

    void SetBridgeResetLine(bool asserted) {
        if (asserted == bridge_reset_held_) return;
        bridge_reset_held_ = asserted;
        LOG(Lcd, "nokia lumia 800 mddi bridge: reset line %s by gpio %u\n",
            asserted ? "asserted" : "released", kBridgeResetPin);
        if (asserted) ResetBridgeRegisters();
    }

    void RequireBridgeReleased(const char* access, uint32_t value) {
        if (!bridge_reset_held_) return;
        emu_.Get<Fatal>().Die(
            "nokia lumia 800 mddi bridge: the display driver %s %u while gpio %u holds the bridge in reset",
            access, value, kBridgeResetPin);
    }

    void RequireWindow(const Msm8255MddiVideoStream& video) {
        if (video.x_left_edge <= video.x_right_edge &&
            video.y_top_edge <= video.y_bottom_edge &&
            video.x_right_edge < kPanelWidth &&
            video.y_bottom_edge < kPanelHeight) {
            return;
        }
        emu_.Get<Fatal>().Die(
            "nokia lumia 800 mddi panel: the display driver streamed pixels "
            "into the window %u,%u..%u,%u, and this panel presents %ux%u "
            "pixels", video.x_left_edge, video.y_top_edge, video.x_right_edge,
            video.y_bottom_edge, kPanelWidth, kPanelHeight);
    }

    void RequireRun(const Msm8255MddiVideoStream& video, uint32_t data_bytes) {
        const uint32_t pixels = video.pixel_count;
        if (pixels * kBytesPerPixel != data_bytes) {
            emu_.Get<Fatal>().Die(
                "nokia lumia 800 mddi panel: the display driver streamed %u "
                "pixels over %u bytes of data at %u bytes per pixel",
                pixels, data_bytes, kBytesPerPixel);
        }
        const uint32_t x = video.x_start;
        const uint32_t y = video.y_start;
        if (x >= video.x_left_edge && y >= video.y_top_edge &&
            y <= video.y_bottom_edge &&
            x + pixels <= static_cast<uint32_t>(video.x_right_edge) + 1u) {
            return;
        }
        emu_.Get<Fatal>().Die(
            "nokia lumia 800 mddi panel: the display driver streamed %u pixels "
            "from %u,%u, and its window is %u,%u..%u,%u", pixels, x, y,
            video.x_left_edge, video.y_top_edge, video.x_right_edge,
            video.y_bottom_edge);
    }

    uint32_t PayloadByte(uint32_t index) const {
        const uint32_t word = index < 4u ? payload_lo_ : payload_hi_;
        return (word >> (8u * (index & 3u))) & kByteMask;
    }

    uint32_t PayloadBytes(uint32_t type) {
        switch (type) {
            case kDsiShortWrite0: return 1u;
            case kDsiRead:        return 1u;
            case kDsiShortWrite1: return 2u;
            case kDsiLongWrite:   break;
            default:
                emu_.Get<Fatal>().Die(
                    "nokia lumia 800 mddi panel: the display driver triggered a "
                    "packet of data type 0x%02X, and this panel models only the "
                    "display command set", type);
        }
        const uint32_t declared = packet_ >> kPacketCountShift;
        if (declared == 0u || declared > kMaxPayloadBytes) {
            emu_.Get<Fatal>().Die(
                "nokia lumia 800 mddi panel: the display driver declared a "
                "%u-byte long packet, and this panel stages %u bytes",
                declared, kMaxPayloadBytes);
        }
        return declared;
    }

    void ExecutePacket(uint32_t trigger) {
        const uint32_t type  = packet_ & kPacketTypeMask;
        const uint32_t bytes = PayloadBytes(type);

        const uint32_t expected = type == kDsiLongWrite ? kTriggerLongPacket
                                                        : kTriggerShortPacket;
        if (trigger != expected) {
            emu_.Get<Fatal>().Die(
                "nokia lumia 800 mddi panel: the display driver triggered a "
                "data type 0x%02X packet with 0x%02X, and this panel models "
                "0x%02X for it", type, trigger, expected);
        }

        const uint32_t command = PayloadByte(0);
        if (type == kDsiRead) {
            read_result_ = dcs_->ReadResponse(command);
            read_armed_  = true;
            return;
        }
        uint8_t parameters[kMaxPayloadBytes - 1u] = {};
        for (uint32_t i = 1u; i < bytes; ++i) {
            parameters[i - 1u] = static_cast<uint8_t>(PayloadByte(i));
        }
        dcs_->Execute(command, parameters, bytes - 1u);
    }

    static bool IsConfiguredRegister(uint32_t address) {
        switch (address) {
            case    8u: case   32u: case   36u: case   40u: case   64u:
            case  272u: case  276u: case  292u: case  320u: case  324u:
            case  328u: case 2304u: case 2320u: case 2324u: case 2544u:
            case 6156u: case 6404u: case 7172u: case 7184u: case 7188u:
            case 7192u: case 7196u: case 7200u: case 7204u: case 7208u:
            case 7212u: case 7216u: case 7220u: case 7224u:
                return true;
            default:
                return false;
        }
    }

    uint32_t packet_      = 0;
    uint32_t payload_lo_  = 0;
    uint32_t payload_hi_  = 0;
    uint32_t read_result_ = 0;
    bool     read_armed_  = false;
    bool     bridge_reset_held_ = false;

    std::vector<uint8_t> surface_ = std::vector<uint8_t>(kSurfaceBytes, 0u);
    bool                 streamed_ = false;
    NokiaSeaRayPanelDcs* dcs_      = nullptr;
};

}

REGISTER_SERVICE_AS(NokiaSeaRayMddiPanel, Msm8255MddiClient);

}
