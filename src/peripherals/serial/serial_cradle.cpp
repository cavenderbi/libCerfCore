#include "serial_cradle.h"

#include "modem_personality.h"
#include "serial_endpoint.h"
#include "serial_host_links.h"
#include "serial_line.h"
#include "serial_link_commands.h"

#include <cerfcore/core/cerf_emulator.h>
#include "../../core/deferred_jobs.h"
#include <cerfcore/core/utf16.h>
#include <cerfcore/state/emulation_freeze.h>
#include <cerfcore/state/state_stream.h>

#include <cstdint>
#include <utility>

namespace cerfcore {

namespace {

constexpr char kModemName[]   = "Serial Modem";
constexpr char kForwardName[] = "Serial Port Forwarder";

}

SerialCradle::SerialCradle(CerfEmulator& emu, SerialLine& line, ObjectIdentity identity)
    : emu_(emu), line_(line), identity_(std::move(identity)) {}

SerialCradle::~SerialCradle() = default;

void SerialCradle::OnShutdown() {
    std::lock_guard<std::mutex> lk(mtx_);
    ++generation_;
    shut_down_ = true;
    if (endpoint_) {
        line_.SetEndpoint(nullptr);
        endpoint_->OnClose();
        endpoint_.reset();
    }
    plugged_ = Plugged::None;
}

void SerialCradle::SaveCradleState(StateWriter& w) {
    std::lock_guard<std::mutex> lk(mtx_);
    w.Write<uint8_t>("kind", static_cast<uint8_t>(plugged_));
    const std::u16string link = Utf8ToUtf16(link_);
    const uint32_t n = static_cast<uint32_t>(link.size());
    w.Write("link_count", n);
    if (n) w.WriteBytes("link", link.data(), n * sizeof(char16_t));
}

void SerialCradle::RestoreCradleState(StateReader& r) {
    Plugged         before = Plugged::None;
    Plugged         after  = Plugged::None;
    HostSideFailure failure;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        uint8_t k = 0;
        r.Read("kind", k);
        uint32_t n = 0;
        r.Read("link_count", n);
        std::u16string link(n, u'\0');
        if (n) r.ReadBytes("link", link.data(), n * sizeof(char16_t));
        before  = plugged_;
        failure = SetPluggedLocked(static_cast<Plugged>(k), Utf16ToUtf8(link), false);
        after   = plugged_;
    }
    Announce(before, after, std::move(failure));
}

HostSideFailure SerialCradle::SetPluggedLocked(Plugged plugged, std::string link, bool power_up) {
    if (endpoint_) {
        line_.SetEndpoint(nullptr);
        endpoint_->OnClose();
        endpoint_.reset();
    }

    plugged_ = plugged;
    link_    = std::move(link);
    facts_   = SerialLinkFacts{};
    ++generation_;

    if (plugged == Plugged::None) return {};

    if (plugged == Plugged::Modem) {
        endpoint_ = std::make_unique<ModemPersonality>(emu_, "ppp:" + identity_.id);
    } else {
        SerialHostLinks::Link made = emu_.Get<SerialHostLinks>().Make(link_);
        if (!made.endpoint) {
            plugged_ = Plugged::None;
            link_.clear();
            return std::move(made.failure);
        }
        const uint64_t gen  = generation_;
        DeferredJobs*  jobs = &emu_.Get<DeferredJobs>();
        made.endpoint->SetOnBridgeDead([this, gen, jobs](const char* reason, uint32_t code) {
            jobs->Post([this, gen, reason, code] { ReportFailure(gen, reason, code); });
        });
        facts_    = std::move(made.facts);
        endpoint_ = std::move(made.endpoint);
    }

    endpoint_->BindUart(line_);
    if (power_up) endpoint_->OnOpen();
    line_.SetEndpoint(endpoint_.get());
    return {};
}

void SerialCradle::Announce(Plugged before, Plugged after, HostSideFailure failure) {
    if (before != Plugged::None) ReportEjected();
    if (after != Plugged::None) ReportInserted();
    if (!failure.reason.empty()) Failed(std::move(failure.reason), failure.code, std::move(failure.subject));
}

void SerialCradle::Replug(Plugged plugged, std::string link) {
    Plugged         before = Plugged::None;
    Plugged         after  = Plugged::None;
    HostSideFailure failure;
    for (;;) {
        uint64_t gen = 0;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (shut_down_ || (plugged == Plugged::None && plugged_ == Plugged::None)) return;
            if (endpoint_) endpoint_->StopHostIo();
            gen = generation_;
        }
        auto                        frozen = emu_.Get<EmulationFreeze>().WorkerSection();
        std::lock_guard<std::mutex> lk(mtx_);
        if (shut_down_) return;
        if (generation_ != gen) continue;
        before  = plugged_;
        failure = SetPluggedLocked(plugged, std::move(link), true);
        after   = plugged_;
        break;
    }
    Announce(before, after, std::move(failure));
}

void SerialCradle::UnplugAt(uint64_t gen) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (generation_ != gen) return;
        if (endpoint_) endpoint_->StopHostIo();
    }
    Plugged before = Plugged::None;
    {
        auto                        frozen = emu_.Get<EmulationFreeze>().WorkerSection();
        std::lock_guard<std::mutex> lk(mtx_);
        if (generation_ != gen) return;
        before = plugged_;
        SetPluggedLocked(Plugged::None, {}, true);
    }
    Announce(before, Plugged::None, {});
}

void SerialCradle::ReportFailure(uint64_t gen, const char* reason, uint32_t code) {
    std::string address;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (generation_ != gen) return;
        address = facts_.host_port;
    }
    Failed(reason, code, std::move(address));
    UnplugAt(gen);
}

std::optional<InsertedItem> SerialCradle::Inserted() const {
    std::lock_guard<std::mutex> lk(mtx_);
    switch (plugged_) {
        case Plugged::Modem: return InsertedItem{kModemId, kModemName, NoCardFacts{}};
        case Plugged::Link:  return InsertedItem{kForwardId, kForwardName, facts_};
        case Plugged::None:  return std::nullopt;
    }
    return std::nullopt;
}

std::vector<InsertableType> SerialCradle::Accepted() const {
    return {
        InsertableType{kModemId, kModemName, {InsertCommand{"insert", {}}}},
        InsertableType{kForwardId, kForwardName, emu_.Get<SerialLinkCommands>().Commands()},
    };
}

void SerialCradle::InsertAccepted(const std::string& type_id, const std::string& command_id,
                                  const std::string& argument) {
    if (type_id == kModemId) {
        Replug(Plugged::Modem, {});
        return;
    }
    emu_.Get<SerialLinkCommands>().Run(
        *this, command_id, argument, [this](const std::string& link) { Replug(Plugged::Link, link); },
        [this](const char* reason, std::string subject) { Failed(reason, 0, std::move(subject)); });
}

void SerialCradle::Eject() { Replug(Plugged::None, {}); }

}
