#include "msm8255_cm_calls.h"

#include "msm8255_cm_clients.h"
#include "msm8255_id.h"
#include "msm8255_oncrpc_codec.h"
#include "msm8255_rpcrouter_wire.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>

namespace cerfcore {

namespace {

constexpr uint32_t kArgCmdCb       = 0u;
constexpr uint32_t kArgData        = 1u;
constexpr uint32_t kArgClient      = 2u;
constexpr uint32_t kArgCallType    = 3u;
constexpr uint32_t kArgServiceType = 4u;
constexpr uint32_t kArgFirstRecord = 5u;

constexpr uint32_t kCallTypeVoice         = 0u;
constexpr uint32_t kCallTypeEmergency     = 9u;
constexpr uint32_t kOrigServiceType       = 4u;
constexpr uint32_t kCallCmdOrig           = 0u;
constexpr uint32_t kOrigCallId            = 0u;
constexpr uint32_t kCbProcCallEvent       = 16u;
constexpr uint32_t kCallEventOrig         = 0u;
constexpr uint32_t kCallEventEnd          = 3u;
constexpr uint32_t kEndStatusNoGwService  = 106u;

constexpr uint32_t kCallInfoWords     = 90u;
constexpr uint32_t kInfoClientWord    = 0u;
constexpr uint32_t kInfoCallIdWord    = 1u;
constexpr uint32_t kInfoCallTypeWord  = 3u;
constexpr uint32_t kInfoEndStatusWord = 54u;

constexpr uint32_t kDialNumberFixedWords = 10u;
constexpr uint32_t kGwCsWideBlockWords   = 53u;
constexpr uint32_t kGwCsNarrowBlockWords = 8u;
constexpr uint32_t kGwCsFlagRunWords     = 8u;
constexpr uint32_t kGwCsTailHeadWords    = 4u;

constexpr uint32_t kNumberMaxDigits     = 81u;
constexpr uint32_t kFillDigitMode       = 1u;
constexpr uint32_t kNumberZeroTailWords = 10u;

}

bool Msm8255CmCalls::ShouldRegister() {
    auto* bd = emu_.TryGet<BoardContext>();
    return bd && bd->GetSocId() == SocId::Msm8255;
}

Msm8255CmOrigination Msm8255CmCalls::Originate(const Msm8255RpcServer& server, uint32_t proc,
                                               const std::vector<uint32_t>& w, uint32_t self_pid,
                                               const Msm8255RpcEndpoint& source) {
    emu_.Get<Msm8255OncrpcCodec>().RequireArgWordsAtLeast(server, proc, w, kArgFirstRecord);
    const uint32_t call_type = w[kArgCallType];
    if (call_type != kCallTypeVoice && call_type != kCallTypeEmergency) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: origination of call type %u is not modeled",
                              call_type);
    }
    if (w[kArgServiceType] != kOrigServiceType) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: origination with service type %u is not modeled",
                              w[kArgServiceType]);
    }
    Args a{server, proc, w, kArgFirstRecord};
    if (NextPresence(a) == kXdrTrue) SkipDialNumber(a);
    if (NextPresence(a) == kXdrTrue) SkipDialNumber(a);
    if (NextPresence(a) == kXdrTrue) SkipAlphaTag(a);
    if (NextPresence(a) == kXdrTrue) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: CDMA origination parameters are not modeled");
    }
    if (NextPresence(a) == kXdrTrue) SkipGwCsOrigParams(a);
    if (NextPresence(a) == kXdrTrue) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: packet origination parameters are not modeled");
    }
    const uint32_t call_id_present = NextPresence(a);
    RequireEnd(a);

    auto& clients = emu_.Get<Msm8255CmClients>();
    clients.QueueCommandCallback(w[kArgCmdCb], w[kArgData], kCallCmdOrig, self_pid, source);
    LOG(SocModem, "msm8255 cm calls: call %u of type %u from client 0x%08X ends with status %u\n",
        kOrigCallId, call_type, w[kArgClient], kEndStatusNoGwService);
    std::vector<uint32_t> info = CallInfo(w[kArgClient], call_type);
    clients.QueueEventToAll(kMsm8255CmEventsCall, kCbProcCallEvent, kCallEventOrig, info);
    info[kInfoEndStatusWord] = kEndStatusNoGwService;
    clients.QueueEventToAll(kMsm8255CmEventsCall, kCbProcCallEvent, kCallEventEnd, info);
    return {call_id_present, kOrigCallId};
}

std::vector<uint32_t> Msm8255CmCalls::FillNumber(const Msm8255RpcServer& server, uint32_t proc,
                                                 const std::vector<uint32_t>& w) {
    Args a{server, proc, w, 0u};
    const uint32_t present = NextPresence(a);
    const uint32_t count   = Next(a);
    if (count > kNumberMaxDigits) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: a number of %u digits is not modeled", count);
    }
    const size_t digits_at = a.at;
    Skip(a, XdrOpaqueWords(count));
    const size_t   digits_end = a.at;
    const uint32_t length     = Next(a);
    const uint32_t mode       = Next(a);
    if (mode != kFillDigitMode) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: number digit mode %u is not modeled", mode);
    }
    RequireEnd(a);
    LOG(SocModem, "msm8255 cm calls: number of %u digits filled\n", count);
    if (present == kXdrFalse) return {kXdrFalse};
    std::vector<uint32_t> results = {kXdrTrue, count};
    results.insert(results.end(), w.begin() + digits_at, w.begin() + digits_end);
    results.push_back(length);
    results.push_back(mode);
    results.insert(results.end(), kNumberZeroTailWords, 0u);
    return results;
}

void Msm8255CmCalls::RequireEnd(Args& a) {
    if (a.at == a.words.size()) return;
    emu_.Get<Fatal>().Die("msm8255 cm calls: procedure %u carries %u words past its arguments",
                          a.proc, static_cast<uint32_t>(a.words.size() - a.at));
}

uint32_t Msm8255CmCalls::Next(Args& a) {
    Skip(a, 1u);
    return a.words[a.at - 1u];
}

uint32_t Msm8255CmCalls::NextPresence(Args& a) {
    const uint32_t flag = Next(a);
    emu_.Get<Msm8255OncrpcCodec>().RequireBoolean(a.server, a.proc, flag);
    return flag;
}

void Msm8255CmCalls::Skip(Args& a, uint32_t words) {
    if (a.words.size() - a.at < words) {
        emu_.Get<Fatal>().Die("msm8255 cm calls: procedure %u ends inside its arguments at word %u",
                              a.proc, static_cast<uint32_t>(a.at));
    }
    a.at += words;
}

void Msm8255CmCalls::SkipCountedBytes(Args& a) {
    Skip(a, XdrOpaqueWords(Next(a)));
}

void Msm8255CmCalls::SkipFlaggedBytes(Args& a) {
    Skip(a, 2u);
    SkipCountedBytes(a);
}

void Msm8255CmCalls::SkipDialNumber(Args& a) {
    SkipCountedBytes(a);
    Skip(a, kDialNumberFixedWords);
    SkipCountedBytes(a);
    Skip(a, 1u);
}

void Msm8255CmCalls::SkipAlphaTag(Args& a) {
    SkipCountedBytes(a);
    Skip(a, 1u);
}

void Msm8255CmCalls::SkipGwCsOrigParams(Args& a) {
    Skip(a, 2u + 2u * kGwCsWideBlockWords + 2u);
    SkipFlaggedBytes(a);
    SkipFlaggedBytes(a);
    Skip(a, 2u + 2u * kGwCsNarrowBlockWords);
    SkipFlaggedBytes(a);
    SkipFlaggedBytes(a);
    SkipFlaggedBytes(a);
    Skip(a, kGwCsFlagRunWords + kGwCsTailHeadWords);
    SkipCountedBytes(a);
    Skip(a, 1u);
}

std::vector<uint32_t> Msm8255CmCalls::CallInfo(uint32_t client, uint32_t call_type) const {
    std::vector<uint32_t> info(kCallInfoWords, 0u);
    info[kInfoClientWord]   = client;
    info[kInfoCallIdWord]   = kOrigCallId;
    info[kInfoCallTypeWord] = call_type;
    return info;
}

REGISTER_SERVICE(Msm8255CmCalls);

}
