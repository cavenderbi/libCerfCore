#include "maxtouch_controller.h"

#include "maxtouch_config_checks.h"
#include "maxtouch_nvm.h"
#include "maxtouch_touchscreen.h"
#include "maxtouch_wiring.h"
#include <cerfcore/core/byte_order.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <utility>

namespace cerfcore {

namespace {

constexpr uint16_t kChecksumModeBit = 0x8000u;

constexpr uint16_t kT6Reset      = 0u;
constexpr uint16_t kT6Backup     = 1u;
constexpr uint16_t kT6Calibrate  = 2u;
constexpr uint16_t kT6ReportAll  = 3u;
constexpr uint16_t kT6Reserved   = 4u;
constexpr uint16_t kT6Diagnostic = 5u;
constexpr uint8_t  kBackupValue     = 0x55u;
constexpr uint8_t  kBootloaderValue = 0xA5u;

constexpr uint8_t kStatusReset  = 0x80u;
constexpr uint8_t kStatusCfgErr = 0x08u;

constexpr uint8_t kChgHigh = 2u;

constexpr int64_t kConfigErrorRepeatNs = 200'000'000;

}

void MaxTouchController::OnReady() {
    const MaxTouchLayout& layout = Layout();
    const MaxTouchObject* t44    = MxtFind(layout.objects, kMxtT44);
    t5_start_        = MxtFind(layout.objects, kMxtT5)->start;
    t6_start_        = MxtFind(layout.objects, kMxtT6)->start;
    has_t44_         = t44 != nullptr;
    t44_start_       = has_t44_ ? t44->start : 0u;
    nvm_start_       = MxtFind(layout.objects, kMxtT38)->start;
    map_end_         = MxtMapEnd(layout.objects);
    mode_addr_       = static_cast<uint16_t>(MxtFind(layout.objects, layout.mode_object)->start + layout.mode_offset);
    report_t6_       = MxtFirstReportId(layout.objects, kMxtT6);
    report_t9_first_ = MxtFirstReportId(layout.objects, kMxtT9);
    device_address_  = emu_.Get<MaxTouchWiring>().DeviceAddress();
    info_.assign(kMxtIdBytes + layout.objects.size() * kMxtElementBytes + kMxtInfoCrcBytes, 0u);
    pending_.assign(MxtReportIdCount(layout.objects), Message{});
    order_.assign(pending_.size(), 0u);
    emu_.Get<MaxTouchNvm>().Open(static_cast<uint16_t>(map_end_ - nvm_start_),
                                 static_cast<uint16_t>(Start(kMxtT7) - nvm_start_));
    auto& clock   = emu_.Get<GuestCycleClock>();
    cfgerr_event_ = clock.Add([this] {
        cfgerr_armed_ = false;
        if (!cfgerr_) return;
        if (emu_.Get<MaxTouchTouchscreen>().Sleeping()) {
            status_pending_ = true;
            return;
        }
        PostStatus();
        ArmConfigErrorRepeat();
        DriveChg();
    });
    clock.RegisterRateListener([this] {
        auto& c = emu_.Get<GuestCycleClock>();
        if (cfgerr_armed_) c.Arm(cfgerr_event_, c.CycleAtNs(cfgerr_due_ns_));
    });
    emu_.Get<GuestCpuReset>().RegisterResetReleaseListener([this] { DriveChg(); });
    PowerOn();
}

void MaxTouchController::BuildInfoBlock() {
    const MaxTouchLayout& layout = Layout();
    uint8_t               x      = layout.matrix_x;
    uint8_t               y      = layout.matrix_y;
    if (layout.matrix_follows_mode) {
        x = static_cast<uint8_t>(kMxtNativeXLines + active_mode_);
        y = static_cast<uint8_t>(kMxtNativeLines - x);
    }
    info_[0] = layout.family;
    info_[1] = layout.variant;
    info_[2] = layout.version;
    info_[3] = layout.build;
    info_[4] = x;
    info_[5] = y;
    info_[6] = static_cast<uint8_t>(layout.objects.size());
    size_t at = kMxtIdBytes;
    for (const MaxTouchObject& o : layout.objects) {
        info_[at++] = o.type;
        cerf::le::Put16(&info_[at], o.start);
        at += 2u;
        info_[at++] = static_cast<uint8_t>(o.size - 1u);
        info_[at++] = 0u;
        info_[at++] = o.report_ids;
    }
    cerf::le::Put24(&info_[at], MaxTouchNvm::Crc24(std::span<const uint8_t>(info_.data(), at)));
}

void MaxTouchController::PowerOn() {
    const std::span<const uint8_t> nvm = emu_.Get<MaxTouchNvm>().Bytes();
    ram_.assign(nvm.begin(), nvm.end());
    RequireModeled();
    active_mode_    = Config(mode_addr_);
    BuildInfoBlock();
    status_pending_ = false;
    t6_.fill(0u);
    queued_         = 0u;
    current_.fill(0u);
    pointer_        = 0u;
    cursor_         = 0u;
    address_bytes_  = 0u;
    wrote_          = false;
    t6_written_     = false;
    head_offered_   = false;
    chg_held_high_  = false;
    status_one_off_ = kStatusReset;
    if (cfgerr_armed_) emu_.Get<GuestCycleClock>().Disarm(cfgerr_event_);
    cfgerr_armed_   = false;
    cfgerr_         = ConfigError();
    emu_.Get<MaxTouchTouchscreen>().ResetTouch();
    if (in_reset_) return;
    PostStatus();
    if (cfgerr_) ArmConfigErrorRepeat();
}

void MaxTouchController::RequireModeled() const {
    emu_.Get<MaxTouchConfigChecks>().RequireCoreModeled(*this);
    RequirePartModeled(ram_, nvm_start_);
}

bool MaxTouchController::ConfigError() const {
    if (!TouchObjectEnabled()) return false;
    return PartConfigError(ram_, nvm_start_, active_mode_);
}

bool MaxTouchController::MatchesAddress(uint8_t slave_addr) const {
    return !in_reset_ && slave_addr == device_address_;
}

bool MaxTouchController::OwnsAddress(uint8_t slave_addr) const { return slave_addr == device_address_; }

void MaxTouchController::SetResetLine(bool asserted) {
    if (asserted == in_reset_) return;
    in_reset_ = asserted;
    if (asserted) {
        if (cfgerr_armed_) emu_.Get<GuestCycleClock>().Disarm(cfgerr_event_);
        cfgerr_armed_ = false;
        queued_       = 0u;
        head_offered_ = false;
        emu_.Get<MaxTouchTouchscreen>().ResetTouch();
        DriveChg();
        return;
    }
    PowerOn();
    DriveChg();
}

uint16_t MaxTouchController::ConfigRange(uint16_t addr) const {
    return MxtEffectiveRange(cerf::le::U16(ram_.data() + addr - nvm_start_));
}

void MaxTouchController::BusStart() {
    wrote_ = false;
    std::copy_n(ram_.begin() + (Start(kMxtT9) - nvm_start_), t9_before_.size(), t9_before_.begin());
}

void MaxTouchController::TxnStart(uint8_t) {
    address_bytes_ = 0u;
    head_offered_  = false;
    cursor_        = pointer_;
}

bool MaxTouchController::TxnWriteByte(uint8_t, uint8_t byte) {
    if (address_bytes_ == 0u) {
        address_low_   = byte;
        address_bytes_ = 1u;
        return true;
    }
    if (address_bytes_ == 1u) {
        const uint16_t addr = static_cast<uint16_t>(address_low_ | (byte << 8u));
        if ((addr & kChecksumModeBit) != 0u) {
            emu_.Get<Fatal>().Die("maxtouch: write of address 0x%04X in checksum mode", addr);
        }
        pointer_       = addr;
        cursor_        = addr;
        address_bytes_ = 2u;
        return true;
    }
    WriteByteAt(cursor_++, byte);
    return true;
}

uint8_t MaxTouchController::TxnReadByte(uint8_t) {
    if (address_bytes_ == 1u) emu_.Get<Fatal>().Die("maxtouch: read after one address byte");
    const uint16_t at    = cursor_;
    const uint8_t  value = ReadByteAt(at);
    const bool     wraps = (has_t44_ && pointer_ == t44_start_) || pointer_ == t5_start_;
    if (wraps && at >= t5_start_ && at < t5_start_ + kMxtT5Bytes && at - t5_start_ >= kMxtMessageBytes) {
        cursor_ = t5_start_;
    } else {
        ++cursor_;
    }
    return value;
}

void MaxTouchController::BusStop() {
    FinishWrite();
    head_offered_  = false;
    chg_held_high_ = false;
    cursor_        = pointer_;
    address_bytes_ = 0u;
    DriveChg();
}

uint8_t MaxTouchController::ReadByteAt(uint16_t addr) {
    if (addr < info_.size()) return info_[addr];
    if (has_t44_ && addr == t44_start_) return queued_;
    if (addr >= t5_start_ && addr < t5_start_ + kMxtT5Bytes) return ReadMessageByte(addr - t5_start_);
    if (addr >= t6_start_ && addr < t6_start_ + kMxtT6Bytes) return t6_[addr - t6_start_];
    if (addr >= nvm_start_ && addr < map_end_) return ram_[addr - nvm_start_];
    emu_.Get<Fatal>().Die("maxtouch: read of address 0x%04X", addr);
}

uint8_t MaxTouchController::ReadMessageByte(uint16_t offset) {
    if (offset == 0u) {
        if (queued_ == 0u) {
            current_.fill(0u);
            return kMxtReportIdInvalid;
        }
        head_offered_ = true;
        return order_[0];
    }
    if (offset > kMxtMessageBytes) {
        emu_.Get<Fatal>().Die("maxtouch: read of the T5 checksum byte without checksum mode");
    }
    if (head_offered_) {
        head_offered_ = false;
        PopHead();
    }
    return current_[offset - 1u];
}

void MaxTouchController::WriteByteAt(uint16_t addr, uint8_t value) {
    if (addr >= t6_start_ && addr < t6_start_ + kMxtT6Bytes) {
        t6_[addr - t6_start_] = value;
        t6_written_           = true;
    } else if (addr >= nvm_start_ && addr < map_end_) {
        ram_[addr - nvm_start_] = value;
    } else {
        emu_.Get<Fatal>().Die("maxtouch: write of 0x%02X to address 0x%04X", value, addr);
    }
    wrote_ = true;
}

void MaxTouchController::FinishWrite() {
    if (!wrote_) return;
    wrote_ = false;
    if (t6_written_ && RunCommands()) return;
    RequireModeled();
    const bool     error_before   = cfgerr_;
    const uint16_t t9             = Start(kMxtT9);
    UpdateConfigError();
    const bool enable_toggled = ((t9_before_[0] ^ Config(t9 + kMxtT9CtrlOff)) & kMxtCtrlEnable) != 0u;
    const bool geometry_moved =
        !std::equal(t9_before_.begin() + 1, t9_before_.end(), ram_.begin() + (t9 + kMxtT9XOriginOff - nvm_start_));
    if (!cfgerr_ && !error_before && (enable_toggled || geometry_moved) && TouchObjectEnabled()) ReportStatus();
    auto& touchscreen = emu_.Get<MaxTouchTouchscreen>();
    if (status_pending_ && !touchscreen.Sleeping()) {
        status_pending_ = false;
        PostStatus();
        if (cfgerr_ && !cfgerr_armed_) ArmConfigErrorRepeat();
    }
    touchscreen.ConfigChanged();
}

bool MaxTouchController::RunCommands() {
    const auto fields = t6_;
    t6_.fill(0u);
    t6_written_ = false;
    if (fields[kT6Reserved] != 0u || fields[kT6Diagnostic] != 0u) {
        emu_.Get<Fatal>().Die("maxtouch: T6 command byte 4 0x%02X, diagnostic 0x%02X", fields[kT6Reserved],
                              fields[kT6Diagnostic]);
    }
    if (fields[kT6Reset] == kBootloaderValue) emu_.Get<Fatal>().Die("maxtouch: reset into the bootloader");
    if (fields[kT6Reset] != 0u) {
        PowerOn();
        return true;
    }
    if (fields[kT6Backup] != 0u) {
        if (fields[kT6Backup] != kBackupValue) {
            emu_.Get<Fatal>().Die("maxtouch: T6 BACKUPNV 0x%02X", fields[kT6Backup]);
        }
        emu_.Get<MaxTouchNvm>().Backup(ram_);
        ReportStatus();
    }
    if (fields[kT6Calibrate] != 0u && TouchObjectEnabled() && !cfgerr_) ReportStatus();
    if (fields[kT6ReportAll] != 0u) {
        ReportStatus();
        emu_.Get<MaxTouchTouchscreen>().ReportAll();
    }
    return false;
}

bool MaxTouchController::TouchObjectEnabled() const {
    return (Config(Start(kMxtT9) + kMxtT9CtrlOff) & kMxtCtrlEnable) != 0u;
}

bool MaxTouchController::TouchscreenScanning() const { return !in_reset_ && TouchObjectEnabled() && !cfgerr_; }

void MaxTouchController::UpdateConfigError() {
    const bool error = ConfigError();
    if (error == cfgerr_) return;
    cfgerr_ = error;
    ReportStatus();
    if (cfgerr_) {
        ArmConfigErrorRepeat();
    } else if (cfgerr_armed_) {
        emu_.Get<GuestCycleClock>().Disarm(cfgerr_event_);
        cfgerr_armed_ = false;
    }
}

void MaxTouchController::ArmConfigErrorRepeat() {
    auto& clock    = emu_.Get<GuestCycleClock>();
    cfgerr_due_ns_ = clock.NowNs() + kConfigErrorRepeatNs;
    cfgerr_armed_  = true;
    clock.Arm(cfgerr_event_, clock.CycleAtNs(cfgerr_due_ns_));
}

void MaxTouchController::ReportStatus() {
    if (emu_.Get<MaxTouchTouchscreen>().Sleeping()) {
        status_pending_ = true;
        return;
    }
    PostStatus();
}

void MaxTouchController::PostStatus() {
    Message msg{};
    msg[0] = static_cast<uint8_t>(status_one_off_ | (cfgerr_ ? kStatusCfgErr : 0u));
    cerf::le::Put24(&msg[1], emu_.Get<MaxTouchNvm>().Checksum());
    Post(report_t6_, msg, false);
}

void MaxTouchController::PostTouch(uint8_t touch, const Message& data) {
    Post(static_cast<uint8_t>(report_t9_first_ + touch), data, true);
    DriveChg();
}

void MaxTouchController::Post(uint8_t report_id, const Message& data, bool merge_events) {
    Message&   slot    = pending_[report_id - 1u];
    const auto end     = order_.begin() + queued_;
    const bool pending = std::find(order_.begin(), end, report_id) != end;
    if (pending && merge_events) {
        const uint8_t events = static_cast<uint8_t>((slot[0] | data[0]) & static_cast<uint8_t>(~kMxtT9Detect));
        slot    = data;
        slot[0] = static_cast<uint8_t>(events | (data[0] & kMxtT9Detect));
    } else {
        slot = data;
        if (!pending) order_[queued_++] = report_id;
    }
}

void MaxTouchController::PopHead() {
    const uint8_t report_id = order_[0];
    current_                = pending_[report_id - 1u];
    std::copy(order_.begin() + 1, order_.begin() + queued_, order_.begin());
    --queued_;
    if (report_id == report_t6_) status_one_off_ = 0u;
    if ((Config(Start(kMxtT18) + kMxtT18CtrlOff) & kMxtT18Mode) == 0u) chg_held_high_ = true;
    DriveChg();
}

void MaxTouchController::DriveChg() {
    if (in_reset_) {
        chg_listeners_.Call(true);
        return;
    }
    const uint8_t command = Config(Start(kMxtT18) + kMxtT18CommandOff);
    bool          high    = queued_ == 0u || chg_held_high_;
    if (command == kChgHigh) high = true;
    if (command == kMxtT18ChgLow) high = false;
    chg_listeners_.Call(high);
}

void MaxTouchController::AddChgListener(CallbackList<bool>::Callback listener) {
    chg_listeners_.Add(std::move(listener));
}

void MaxTouchController::SaveState(StateWriter& w) {
    w.WriteBytes("mxt_ram", ram_.data(), ram_.size());
    w.WriteBytes("mxt_t6", t6_.data(), t6_.size());
    w.WriteBytes("mxt_pending", pending_[0].data(), pending_.size() * sizeof(Message));
    w.WriteBytes("mxt_order", order_.data(), order_.size());
    w.WriteBytes("mxt_current", current_.data(), current_.size());
    w.WriteBytes("mxt_t9_before", t9_before_.data(), t9_before_.size());
    w.Write<uint16_t>("mxt_pointer", pointer_);
    w.Write<uint16_t>("mxt_cursor", cursor_);
    w.Write<uint8_t>("mxt_address_low", address_low_);
    w.Write<uint8_t>("mxt_address_bytes", address_bytes_);
    w.Write<uint8_t>("mxt_queued", queued_);
    w.Write<uint8_t>("mxt_status_one_off", status_one_off_);
    w.Write<uint8_t>("mxt_active_mode", active_mode_);
    w.Write<uint8_t>("mxt_wrote", wrote_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_t6_written", t6_written_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_head_offered", head_offered_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_chg_held_high", chg_held_high_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_cfgerr", cfgerr_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_cfgerr_armed", cfgerr_armed_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_in_reset", in_reset_ ? 1u : 0u);
    w.Write<uint8_t>("mxt_status_pending", status_pending_ ? 1u : 0u);
    w.Write<int64_t>("mxt_cfgerr_left_ns", cfgerr_due_ns_ - emu_.Get<GuestCycleClock>().NowNs());
    emu_.Get<MaxTouchTouchscreen>().SaveState(w);
}

void MaxTouchController::RestoreState(StateReader& r) {
    uint8_t flag    = 0u;
    int64_t left_ns = 0;
    r.ReadBytes("mxt_ram", ram_.data(), ram_.size());
    r.ReadBytes("mxt_t6", t6_.data(), t6_.size());
    r.ReadBytes("mxt_pending", pending_[0].data(), pending_.size() * sizeof(Message));
    r.ReadBytes("mxt_order", order_.data(), order_.size());
    r.ReadBytes("mxt_current", current_.data(), current_.size());
    r.ReadBytes("mxt_t9_before", t9_before_.data(), t9_before_.size());
    r.Read("mxt_pointer", pointer_);
    r.Read("mxt_cursor", cursor_);
    r.Read("mxt_address_low", address_low_);
    r.Read("mxt_address_bytes", address_bytes_);
    r.Read("mxt_queued", queued_);
    r.Read("mxt_status_one_off", status_one_off_);
    r.Read("mxt_active_mode", active_mode_);
    r.Read("mxt_wrote", flag);
    wrote_ = flag != 0u;
    r.Read("mxt_t6_written", flag);
    t6_written_ = flag != 0u;
    r.Read("mxt_head_offered", flag);
    head_offered_ = flag != 0u;
    r.Read("mxt_chg_held_high", flag);
    chg_held_high_ = flag != 0u;
    r.Read("mxt_cfgerr", flag);
    cfgerr_ = flag != 0u;
    r.Read("mxt_cfgerr_armed", flag);
    cfgerr_armed_ = flag != 0u;
    r.Read("mxt_in_reset", flag);
    in_reset_ = flag != 0u;
    r.Read("mxt_status_pending", flag);
    status_pending_ = flag != 0u;
    r.Read("mxt_cfgerr_left_ns", left_ns);
    cfgerr_due_ns_ = emu_.Get<GuestCycleClock>().NowNs() + left_ns;
    BuildInfoBlock();
    emu_.Get<MaxTouchTouchscreen>().RestoreState(r);
}

void MaxTouchController::PostRestore() {
    auto& clock = emu_.Get<GuestCycleClock>();
    if (cfgerr_armed_) clock.Arm(cfgerr_event_, clock.CycleAtNs(cfgerr_due_ns_));
    emu_.Get<MaxTouchTouchscreen>().PostRestore();
    DriveChg();
}

}
