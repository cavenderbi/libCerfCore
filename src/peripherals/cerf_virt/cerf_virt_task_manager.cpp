#include <cerfcore/peripherals/cerf_virt/cerf_virt_task_manager.h>
#include <cerfcore/peripherals/cerf_virt/cerf_virt_task_manager_regs.h>
#include <cerfcore/peripherals/cerf_virt/cerf_virt_addr_map.h>
#include "cerf_virt_utf16_window.h"
#include "guest_additions_device.h"

#include "../peripheral_dispatcher.h"
#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/device_config.h>
#include <cerfcore/core/log.h>
#include <cerfcore/socs/guest_cpu_reset.h>
#include <cerfcore/state/emulation_freeze.h>
#include <cerfcore/state/state_stream.h>

#include <algorithm>
#include <cstring>

namespace cerfcore {

REGISTER_SERVICE(CerfVirtTaskManager);

using namespace CerfVirt;

namespace {
constexpr uint32_t kRunTextBytes = kTmRunMaxWchars * sizeof(uint16_t);
}

bool CerfVirtTaskManager::ShouldRegister() {
    return emu_.Get<DeviceConfig>().guest_additions;
}

void CerfVirtTaskManager::OnReady() {
    emu_.Get<GuestCpuReset>().RegisterResetListener([this](ResetLineKind) {
        if (emu_.Get<GuestCpuReset>().DeliveredResetWasResume()) return;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            DropInFlightLocked();
            snap_.procs.clear();
            snap_.wins.clear();
            ++snap_.gen;
        }
        SetGuestReady(false);
    });
    emu_.Get<PeripheralDispatcher>().Register(this);
}

bool CerfVirtTaskManager::Available() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return guest_ready_;
}

void CerfVirtTaskManager::SetGuestReady(bool ready) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (guest_ready_ == ready) return;
        guest_ready_ = ready;
    }
    LOG(GuestAdditions, "[TaskMgr] guest task manager ready = %u\n", ready ? 1u : 0u);
    emu_.Get<GuestAdditionsDevice>().FeaturesChanged();
}

void CerfVirtTaskManager::CancelLocked(uint32_t ticket, uint32_t code) {
    if (code == kTmCmdList || code == kTmCmdListWindows) return;
    ActionResult result;
    result.ticket    = ticket;
    result.code      = code;
    result.cancelled = true;
    last_action_     = result;
}

void CerfVirtTaskManager::CancelQueuedLocked() {
    for (const PendingCmd& c : queue_) CancelLocked(c.ticket, c.code);
    queue_.clear();
}

void CerfVirtTaskManager::DropInFlightLocked() {
    if (in_flight_) CancelLocked(cmd_gen_, in_flight_code_);
    CancelQueuedLocked();
    in_flight_      = false;
    in_flight_code_ = 0;
    list_live_      = false;
    pending_records_.clear();
}

bool CerfVirtTaskManager::ListInFlightLocked() const {
    return in_flight_ && (in_flight_code_ == kTmCmdList || in_flight_code_ == kTmCmdListWindows);
}

void CerfVirtTaskManager::SaveState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mtx_);
    RunTextWindow run_text{};
    std::copy(cmd_run_text_.begin(), cmd_run_text_.end(), run_text.begin());
    w.Write<uint8_t>("guest_ready", guest_ready_ ? 1u : 0u);
    w.Write<uint32_t>("next_ticket", next_ticket_);
    w.Write<uint32_t>("cmd_gen", cmd_gen_);
    w.Write<uint32_t>("cmd_code", cmd_code_);
    w.Write<uint32_t>("cmd_pid", cmd_pid_);
    w.Write<uint32_t>("cmd_run_len", static_cast<uint32_t>(cmd_run_text_.size()));
    w.Write("cmd_run_text", run_text);
    w.Write<uint8_t>("in_flight", in_flight_ ? 1u : 0u);
    w.Write<uint32_t>("in_flight_code", in_flight_code_);
    w.Write<uint32_t>("resp_cmd_gen", resp_cmd_gen_);
    w.Write<uint32_t>("resp_status", resp_status_);
    w.Write<uint32_t>("resp_err", resp_err_);
    w.Write<uint32_t>("resp_count", resp_count_);
    w.Write<uint32_t>("resp_total", resp_total_);
    w.Write("rec_words", rec_words_);
    w.Write<uint32_t>("rec_index", rec_index_);
    w.Write<uint32_t>("pending_record_count", static_cast<uint32_t>(pending_records_.size()));
    w.WriteBytes("pending_records", pending_records_.data(), pending_records_.size() * sizeof(RecordWords));
}

void CerfVirtTaskManager::RestoreState(StateReader& r) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        uint8_t       ready     = 0;
        uint8_t       in_flight = 0;
        uint32_t      run_len   = 0;
        uint32_t      records   = 0;
        RunTextWindow run_text{};
        if (in_flight_) CancelLocked(cmd_gen_, in_flight_code_);
        CancelQueuedLocked();
        r.Read("guest_ready", ready);
        r.Read("next_ticket", next_ticket_);
        r.Read("cmd_gen", cmd_gen_);
        r.Read("cmd_code", cmd_code_);
        r.Read("cmd_pid", cmd_pid_);
        r.Read("cmd_run_len", run_len);
        r.Read("cmd_run_text", run_text);
        r.Read("in_flight", in_flight);
        r.Read("in_flight_code", in_flight_code_);
        r.Read("resp_cmd_gen", resp_cmd_gen_);
        r.Read("resp_status", resp_status_);
        r.Read("resp_err", resp_err_);
        r.Read("resp_count", resp_count_);
        r.Read("resp_total", resp_total_);
        r.Read("rec_words", rec_words_);
        r.Read("rec_index", rec_index_);
        r.Read("pending_record_count", records);
        pending_records_.assign(records, RecordWords{});
        r.ReadBytes("pending_records", pending_records_.data(), pending_records_.size() * sizeof(RecordWords));
        cmd_run_text_.assign(run_text.data(), run_len);
        in_flight_ = in_flight != 0u;
        list_live_ = ListInFlightLocked();
        snap_.procs.clear();
        snap_.wins.clear();
        ++snap_.gen;
        guest_ready_ = ready != 0u;
        LOG(GuestAdditions, "[TaskMgr] restored: ready=%u in_flight=%u code=%u records=%zu\n", ready,
            in_flight, in_flight_code_, pending_records_.size());
    }
    emu_.Get<GuestAdditionsDevice>().FeaturesChanged();
}

uint32_t CerfVirtTaskManager::MmioBase() const {
    return emu_.Get<BoardContext>().GuestAdditionsWindowBase() + kTaskManagerOffset;
}
uint32_t CerfVirtTaskManager::MmioSize() const { return kTaskManagerSize; }

uint32_t CerfVirtTaskManager::ReadWord(uint32_t addr) {
    const uint32_t off = addr - MmioBase();
    std::lock_guard<std::mutex> lk(mtx_);
    switch (off) {
        case kTmCmdGen:    return cmd_gen_;
        case kTmCmdCode:   return cmd_code_;
        case kTmCmdPid:    return cmd_pid_;
        case kTmCmdRunLen: return (uint32_t)cmd_run_text_.size();
        default: break;
    }
    if (off >= kTmCmdRunText && off + 4u <= kTmCmdRunText + kRunTextBytes) {
        return Utf16WindowWord(cmd_run_text_, (off - kTmCmdRunText) / 2u);
    }
    HaltUnsupportedAccess("ReadWord", addr, 0);
}

void CerfVirtTaskManager::WriteWord(uint32_t addr, uint32_t value) {
    const uint32_t off = addr - MmioBase();
    if (off == kTmGuestReady) {
        SetGuestReady(value != 0u);
        return;
    }
    std::lock_guard<std::mutex> lk(mtx_);
    switch (off) {
        case kTmRespCmdGen: resp_cmd_gen_ = value; return;
        case kTmRespStatus: resp_status_  = value; return;
        case kTmRespErr:    resp_err_     = value; return;
        case kTmRespCount:  resp_count_   = value; return;
        case kTmRespTotal:  resp_total_   = value; return;
        case kTmRecIndex:   rec_index_    = value; return;
        case kTmRecKick:    ConsumeRecordLocked();   return;
        case kTmRespKick:   ConsumeResponseLocked(); return;
        default: break;
    }
    if (off >= kTmRecData &&
        off + 4u <= kTmRecData + (uint32_t)sizeof(rec_words_)) {
        rec_words_[(off - kTmRecData) / 4] = value;
        return;
    }
    HaltUnsupportedAccess("WriteWord", addr, value);
}

void CerfVirtTaskManager::ConsumeRecordLocked() {
    if (!ListInFlightLocked()) {
        LOG(Caution, "[TaskMgr] record kick outside a LIST (in_flight=%d "
            "code=%u)\n", (int)in_flight_, in_flight_code_);
        return;
    }
    if (pending_records_.size() >= kTmMaxProcRecords) return;
    if (rec_index_ != pending_records_.size())
        LOG(Caution, "[TaskMgr] record index %u, expected %zu\n",
            rec_index_, pending_records_.size());
    pending_records_.push_back(rec_words_);
}

std::vector<CerfVirtTaskManager::ProcEntry> CerfVirtTaskManager::ProcRowsLocked() const {
    std::vector<ProcEntry> rows;
    rows.reserve(pending_records_.size());
    for (const RecordWords& words : pending_records_) {
        TaskManagerProcRecord r;
        std::memcpy(&r, words.data(), sizeof(r));
        ProcEntry e;
        e.pid           = r.pid;
        e.parent_pid    = r.parent_pid;
        e.thread_count  = r.thread_count;
        e.base_priority = r.base_priority;
        e.mem_base      = r.mem_base;
        for (uint32_t i = 0; i < kTmProcNameWchars && r.name[i]; ++i)
            e.name.push_back((char16_t)r.name[i]);
        rows.push_back(std::move(e));
    }
    return rows;
}

std::vector<CerfVirtTaskManager::WinEntry> CerfVirtTaskManager::WinRowsLocked() const {
    std::vector<WinEntry> rows;
    rows.reserve(pending_records_.size());
    for (const RecordWords& words : pending_records_) {
        TaskManagerWindowRecord r;
        std::memcpy(&r, words.data(), sizeof(r));
        WinEntry e;
        e.hwnd      = r.hwnd;
        e.pid       = r.pid;
        e.thread_id = r.thread_id;
        e.visible   = (r.flags & kTmWinFlagVisible) != 0;
        for (uint32_t i = 0; i < kTmWindowTitleWchars && r.title[i]; ++i)
            e.title.push_back((char16_t)r.title[i]);
        rows.push_back(std::move(e));
    }
    return rows;
}

void CerfVirtTaskManager::RequestProcessList() { Enqueue(kTmCmdList, 0, {}); }

void CerfVirtTaskManager::RequestWindowList() { Enqueue(kTmCmdListWindows, 0, {}); }

uint32_t CerfVirtTaskManager::RequestKill(uint32_t pid) { return Enqueue(kTmCmdKill, pid, {}); }

uint32_t CerfVirtTaskManager::RequestSwitchTo(uint32_t pid) { return Enqueue(kTmCmdSwitchTo, pid, {}); }

uint32_t CerfVirtTaskManager::RequestSwitchToWindow(uint32_t hwnd) { return Enqueue(kTmCmdSwitchToWin, hwnd, {}); }

uint32_t CerfVirtTaskManager::RequestRun(const std::u16string& cmdline) {
    if (cmdline.empty() || cmdline.size() > kTmRunMaxWchars) {
        LOG(Caution, "[TaskMgr] run command rejected (len=%zu, max=%u)\n",
            cmdline.size(), kTmRunMaxWchars);
        return 0;
    }
    return Enqueue(kTmCmdRun, 0, cmdline);
}

uint32_t CerfVirtTaskManager::Enqueue(uint32_t code, uint32_t pid, std::u16string run_text) {
    auto                        frozen = emu_.Get<EmulationFreeze>().WorkerSection();
    std::lock_guard<std::mutex> lk(mtx_);
    if (!guest_ready_) return 0u;
    if (code == kTmCmdList || code == kTmCmdListWindows) {
        if (list_live_) return 0u;
        list_live_ = true;
    }
    const uint32_t ticket = ++next_ticket_;
    queue_.push_back({ticket, code, pid, std::move(run_text)});
    PublishNextLocked();
    return ticket;
}

CerfVirtTaskManager::Snapshot CerfVirtTaskManager::GetSnapshot() {
    std::lock_guard<std::mutex> lk(mtx_);
    return snap_;
}

std::optional<CerfVirtTaskManager::ActionResult>
CerfVirtTaskManager::TakeActionResult() {
    std::lock_guard<std::mutex> lk(mtx_);
    auto r = last_action_;
    last_action_.reset();
    return r;
}

void CerfVirtTaskManager::PublishNextLocked() {
    if (in_flight_ || queue_.empty()) return;
    PendingCmd c = std::move(queue_.front());
    queue_.pop_front();
    in_flight_      = true;
    in_flight_code_ = c.code;
    pending_records_.clear();
    cmd_code_       = c.code;
    cmd_pid_        = c.pid;
    cmd_run_text_   = std::move(c.run_text);
    cmd_gen_        = c.ticket;
}

void CerfVirtTaskManager::ConsumeResponseLocked() {
    if (!in_flight_ || resp_cmd_gen_ != cmd_gen_) {
        LOG(Caution, "[TaskMgr] unexpected response kick (gen=%u published=%u "
            "in_flight=%d)\n", resp_cmd_gen_, cmd_gen_, (int)in_flight_);
        return;
    }
    const bool ok = resp_status_ == 1u;

    if (in_flight_code_ == kTmCmdList) {
        list_live_ = false;
        if (ok) {
            if (resp_count_ != pending_records_.size())
                LOG(Caution, "[TaskMgr] guest reported %u records, %zu "
                    "streamed\n", resp_count_, pending_records_.size());
            snap_.procs = ProcRowsLocked();
            snap_.guest_total = resp_total_;
            ++snap_.gen;
            if (resp_total_ > (uint32_t)snap_.procs.size())
                LOG(Caution, "[TaskMgr] guest snapshot truncated: %zu of %u "
                    "processes\n", snap_.procs.size(), resp_total_);
        } else {
            LOG(GuestAdditions, "[TaskMgr] LIST failed in guest (err=%u)\n",
                resp_err_);
            last_action_ = { cmd_gen_, in_flight_code_, false, resp_err_, false };
        }
    } else if (in_flight_code_ == kTmCmdListWindows) {
        list_live_ = false;
        if (ok) {
            if (resp_count_ != pending_records_.size())
                LOG(Caution, "[TaskMgr] guest reported %u windows, %zu "
                    "streamed\n", resp_count_, pending_records_.size());
            snap_.wins = WinRowsLocked();
            ++snap_.gen;
            if (resp_total_ > (uint32_t)snap_.wins.size())
                LOG(Caution, "[TaskMgr] guest window snapshot truncated: %zu "
                    "of %u windows\n", snap_.wins.size(), resp_total_);
        } else {
            LOG(GuestAdditions, "[TaskMgr] LIST-WINDOWS failed in guest "
                "(err=%u)\n", resp_err_);
            last_action_ = { cmd_gen_, in_flight_code_, false, resp_err_, false };
        }
    } else {
        LOG(GuestAdditions, "[TaskMgr] cmd %u (ticket %u) %s (err=%u)\n",
            in_flight_code_, cmd_gen_, ok ? "succeeded" : "FAILED", resp_err_);
        last_action_ = { cmd_gen_, in_flight_code_, ok, resp_err_, false };
    }

    pending_records_.clear();
    in_flight_ = false;
    PublishNextLocked();
}

}
