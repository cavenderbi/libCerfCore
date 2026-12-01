#include "msm8255_vidc_decoder.h"

#include "msm8255_id.h"
#include "msm8255_vidc_field_tags.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/core/log.h>
#include <cerfcore/cpu/emulated_memory.h>
#include <cerfcore/state/state_stream.h>

#include <string>

namespace cerfcore {

namespace {

using namespace msm8255_vidc;

constexpr uint32_t kStartByteSpan   = 8u;

constexpr uint32_t kDecodeOnly          = 0u;
constexpr uint32_t kDecodeAndDisplay    = 1u;
constexpr uint32_t kDisplayOnly         = 2u;
constexpr uint32_t kEmptyBuffer         = 3u;
constexpr uint32_t kDisplayInterlaceBit = 0x4u;
constexpr uint32_t kResolutionChangeShift = 4u;
constexpr uint32_t kResizeReallocate      = 1u;
constexpr uint32_t kResizeWithinBuffers   = 2u;
constexpr uint32_t kDisplayCropBit      = 0x8u;
constexpr uint32_t kDataPartitionedBit  = 0x8u;

}

bool Msm8255VidcDecoder::ShouldRegister() { return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255; }

Msm8255VidcDecoder::Session& Msm8255VidcDecoder::Open(uint32_t channel) {
    Session& s = sessions_[channel];
    if (!s.open) emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u runs a command before its header", channel);
    return s;
}

std::vector<uint8_t> Msm8255VidcDecoder::ReadUnit(const Msm8255VidcDecodeRegs& regs) const {
    if (regs.start_byte == 0u || regs.start_byte > kStartByteSpan) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: start byte %u is not modeled", regs.start_byte);
    }
    std::vector<uint8_t> bytes(regs.unit_size);
    emu_.Get<EmulatedMemory>().CopyOut(regs.ext_start + kStartByteSpan - regs.start_byte, bytes.data(), bytes.size());
    return bytes;
}

void Msm8255VidcDecoder::RequireModeled(uint32_t channel, const Msm8255VidcDecodeRegs& regs) const {
    if ((regs.std_sel & kStdSelEncoderOn) != 0u || regs.decode_order > kOutputOrderDecode || regs.metadata_enable != 0u ||
        regs.extradata_request != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u std_sel 0x%X order %u metadata 0x%X extradata %u "
                              "is not modeled",
                              channel, regs.std_sel, regs.decode_order, regs.metadata_enable,
                              regs.extradata_request);
    }
}

std::optional<uint32_t> Msm8255VidcDecoder::FreeSlot(const Session& s, const Msm8255VidcDecodeRegs& regs) const {
    for (uint32_t slot = 0; slot < s.dpb_count; ++slot) {
        if (((regs.release_mask >> slot) & 1u) != 0u) return slot;
    }
    return std::nullopt;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::NoFreeBuffer(const Session& s) const {
    Msm8255VidcDecodeResult r;
    r.interrupt      = kIntrFrameDone;
    r.width          = s.stream.width;
    r.height         = s.stream.height;
    r.display_status = kEmptyBuffer | s.display_flags;
    return r;
}

void Msm8255VidcDecoder::FlushOutput(uint32_t channel, Session& s) {
    LOG(Periph, "[VIDC] channel %u flushes %zu pending pictures and its references\n", channel, s.pending.size());
    s.pending.clear();
    s.history.clear();
    s.draining = false;
    s.decoder->Flush();
    emu_.Get<Msm8255VidcFieldTags>().Clear(channel);
}

void Msm8255VidcDecoder::ApplyStream(Session& s) {
    const auto layout = Msm8255VidcFrameStore::Layout(s.memory_model, s.stream.width, s.stream.height,
                                                      Msm8255VidcFieldRows(s.stream.codec, s.stream.interlaced));
    if (!layout) emu_.Get<Fatal>().Die("msm8255 vidc decoder: memory model %u is not modeled", s.memory_model);
    s.layout        = *layout;
    s.display_flags = (s.stream.crop_horizontal != 0u || s.stream.crop_vertical != 0u ? kDisplayCropBit : 0u) |
                      (s.stream.interlaced ? kDisplayInterlaceBit : 0u);
}

void Msm8255VidcDecoder::StartDecoder(uint32_t channel, Session& s) {
    s.decoder                       = std::make_unique<HostVideoDecoder>();
    const std::vector<uint8_t> head  = Msm8255VidcDecoderExtradata(s.stream);
    const HostVideoOutputOrder order = s.decode_order ? HostVideoOutputOrder::kDecode : HostVideoOutputOrder::kDisplay;
    if (!s.decoder->Open(s.stream.host_codec, head, s.stream.width, s.stream.height, order)) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u host decoder rejects codec %u with a %zu-byte header",
                              channel, s.stream.codec, head.size());
    }
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::HeaderFailure(uint32_t channel, const Msm8255VidcDecodeRegs& regs,
                                                          const Msm8255VidcHeaderFailure& failure) {
    if (failure.code == 0u) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u header of %u bytes %s", channel, regs.unit_size,
                              failure.reason.c_str());
    }
    LOG(Periph, "[VIDC] channel %u header of %u bytes %s: error %u\n", channel, regs.unit_size, failure.reason.c_str(),
        failure.code);
    sessions_[channel] = Session{};
    emu_.Get<Msm8255VidcFieldTags>().Clear(channel);
    Msm8255VidcDecodeResult r;
    r.interrupt        = kIntrFrameDone;
    r.operation_failed = 1u;
    r.error_status     = failure.code;
    return r;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::ParseHeader(uint32_t channel, const Msm8255VidcDecodeRegs& regs) {
    RequireModeled(channel, regs);
    const std::vector<uint8_t> unit = ReadUnit(regs);
    Session&                   s    = sessions_[channel];
    Msm8255VidcHeaderFailure   failure;
    auto stream = Msm8255VidcParseStreamHeader(regs.std_sel, unit, regs.frame_width, regs.frame_height,
                                               s.open ? &s.stream : nullptr, failure);
    if (!stream) return HeaderFailure(channel, regs, failure);
    s              = Session{};
    s.open         = true;
    s.decode_order = regs.decode_order == kOutputOrderDecode;
    s.memory_model = regs.memory_model;
    s.stream       = std::move(*stream);
    ApplyStream(s);
    emu_.Get<Msm8255VidcFieldTags>().Clear(channel);
    StartDecoder(channel, s);

    Msm8255VidcDecodeResult r;
    r.interrupt       = kIntrFrameDone;
    r.width           = s.stream.width;
    r.height          = s.stream.height;
    r.min_dpb         = s.stream.min_dpb;
    r.dpb_bytes       = s.layout.total_bytes;
    r.consumed        = s.stream.consumed;
    r.profile_level   = s.stream.profile_level;
    r.display_status  = s.display_flags;
    r.crop_horizontal = s.stream.crop_horizontal;
    r.crop_vertical   = s.stream.crop_vertical;
    r.frame_type      = s.stream.data_partitioned ? kDataPartitionedBit : 0u;
    LOG(Periph, "[VIDC] channel %u decodes codec %u, profile and level 0x%X, %ux%u, memory model %u, %u DPB buffers of "
                "%u bytes\n",
        channel, s.stream.codec, r.profile_level, s.stream.width, s.stream.height, s.memory_model, r.min_dpb,
        r.dpb_bytes);
    return r;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::InitBuffers(uint32_t channel, const Msm8255VidcDecodeRegs& regs) {
    Session& s = Open(channel);
    if (regs.dpb_count == 0u || regs.dpb_count > kMsm8255VidcDpbSlots || regs.dpb_bytes < s.layout.total_bytes) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u gives %u DPB buffers of %u bytes for %u", channel,
                              regs.dpb_count, regs.dpb_bytes, s.layout.total_bytes);
    }
    s.dpb_count = regs.dpb_count;
    s.dpb_bytes = regs.dpb_bytes;
    s.dpb       = regs.dpb;
    Msm8255VidcDecodeResult r;
    r.interrupt = kIntrFrameDone;
    return r;
}

void Msm8255VidcDecoder::Decode(uint32_t channel, Session& s, const Unit& unit, bool hold_field,
                                std::vector<HostVideoPicture>& out) {
    if (!s.decoder->Decode(unit.bytes.data(), unit.bytes.size(), unit.tag, out) ||
        (s.decode_order && !hold_field && !s.decoder->TakeDecoded(out))) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u host decoder fails on a %zu-byte unit", channel,
                              unit.bytes.size());
    }
    for (const HostVideoPicture& p : out) {
        if (p.width != s.stream.width || p.height != s.stream.height) {
            emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u picture %ux%u in a %ux%u stream", channel, p.width,
                                  p.height, s.stream.width, s.stream.height);
        }
    }
}

void Msm8255VidcDecoder::Queue(Session& s, std::vector<HostVideoPicture>& pictures) {
    const bool field_rows = Msm8255VidcFieldRows(s.stream.codec, s.stream.interlaced);
    for (HostVideoPicture& p : pictures) {
        s.pending.push_back(Pending{std::move(p), s.stream.crop_horizontal, s.stream.crop_vertical, s.display_flags,
                                    field_rows});
    }
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::Display(uint32_t channel, Session& s, const Msm8255VidcDecodeRegs& regs,
                                                    uint32_t status) {
    const std::optional<uint32_t> free = FreeSlot(s, regs);
    if (!free) return NoFreeBuffer(s);
    const uint32_t slot   = *free;
    const Pending& p      = s.pending.front();
    const auto     layout = *Msm8255VidcFrameStore::Layout(s.memory_model, p.picture.width, p.picture.height,
                                                           p.field_rows);
    emu_.Get<Msm8255VidcFrameStore>().Write(p.picture, layout, s.dpb[slot]);
    const Msm8255VidcFieldTagPair tags =
        emu_.Get<Msm8255VidcFieldTags>().Output(channel, static_cast<uint32_t>(p.picture.tag));
    Msm8255VidcDecodeResult r;
    r.interrupt          = kIntrFrameDone;
    r.width              = p.picture.width;
    r.height             = p.picture.height;
    r.display_status     = status | p.display_flags;
    r.crop_horizontal    = p.crop_horizontal;
    r.crop_vertical      = p.crop_vertical;
    r.y_address          = s.dpb[slot];
    r.c_address          = s.dpb[slot] + layout.chroma_offset;
    r.tag                = tags.top;
    r.tag_bottom         = tags.bottom;
    r.display_frame_type = Msm8255VidcPictureFrameType(p.picture.kind);
    s.pending.pop_front();
    return r;
}

std::optional<Msm8255VidcDecodeResult> Msm8255VidcDecoder::ResizeInPlace(uint32_t channel, Session& s,
                                                                         const Msm8255VidcDecodeRegs& regs,
                                                                         const Unit& unit) {
    if (!s.resize_in_place) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u runs a frame during a resolution change that needs "
                              "new buffers",
                              channel);
    }
    Msm8255VidcHeaderFailure failure;
    auto next = Msm8255VidcParseStreamHeader(regs.std_sel, unit.bytes, regs.frame_width, regs.frame_height, &s.stream,
                                             failure);
    if (!next) return HeaderFailure(channel, regs, failure);
    std::vector<HostVideoPicture> rest;
    if (!s.decoder->Finish(rest)) emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u drain fails", channel);
    Queue(s, rest);
    LOG(Periph, "[VIDC] channel %u continues at %ux%u in its %u DPB buffers\n", channel, next->width, next->height,
        s.dpb_count);
    s.stream          = std::move(*next);
    s.resize_pending  = false;
    s.resize_in_place = false;
    s.history.clear();
    ApplyStream(s);
    StartDecoder(channel, s);
    return std::nullopt;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::RunFrame(uint32_t channel, const Msm8255VidcDecodeRegs& regs) {
    RequireModeled(channel, regs);
    Session& s = Open(channel);
    if (s.dpb_count == 0u) emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u runs before its buffers", channel);
    if (regs.flush_request != 0u) FlushOutput(channel, s);
    if (regs.eos != 0u && regs.unit_size != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u EOS with %u bytes", channel, regs.unit_size);
    }
    if (regs.eos != 0u || s.draining) return Drain(channel, s, regs);
    if (!s.pending.empty()) return Display(channel, s, regs, kDisplayOnly);
    if (!FreeSlot(s, regs)) return NoFreeBuffer(s);

    Unit unit{regs.input_tag, ReadUnit(regs)};
    if (s.resize_pending) {
        if (auto failed = ResizeInPlace(channel, s, regs, unit)) return *failed;
    } else if (const auto next = Msm8255VidcInBandFormatOf(s.stream, unit.bytes);
               next && (next->width != s.stream.width || next->height != s.stream.height)) {
        return ChangeResolution(channel, s, *next);
    }
    Msm8255VidcAbsorbUnit(s.stream, unit.bytes);
    const Msm8255VidcUnitInfo info = Msm8255VidcAnalyzeUnit(s.stream, unit.bytes);
    Msm8255VidcFieldTags& tags = emu_.Get<Msm8255VidcFieldTags>();
    tags.Input(channel, unit.tag, info.fields);
    std::vector<HostVideoPicture> pictures;
    Decode(channel, s, unit, tags.AwaitsSecondField(channel), pictures);
    if (Msm8255VidcIsAccessPoint(s.stream, info.frame_type)) s.history.clear();
    s.history.push_back(std::move(unit));
    Queue(s, pictures);

    Msm8255VidcDecodeResult r;
    if (s.pending.empty()) {
        r.interrupt      = kIntrFrameDone;
        r.width          = s.stream.width;
        r.height         = s.stream.height;
        r.display_status = kDecodeOnly | s.display_flags;
    } else {
        r = Display(channel, s, regs, kDecodeAndDisplay);
    }
    r.consumed   = regs.unit_size;
    r.frame_type = info.frame_type;
    return r;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::ChangeResolution(uint32_t channel, Session& s,
                                                             const Msm8255VidcInBandFormat& next) {
    const auto layout = Msm8255VidcFrameStore::Layout(s.memory_model, next.width, next.height,
                                                      Msm8255VidcFieldRows(s.stream.codec, next.interlaced));
    const bool fits   = layout && layout->total_bytes <= s.dpb_bytes && next.min_dpb && *next.min_dpb <= s.dpb_count;
    LOG(Periph, "[VIDC] channel %u changes resolution from %ux%u to %ux%u, %s its buffers\n", channel, s.stream.width,
        s.stream.height, next.width, next.height, fits ? "within" : "outside");
    s.resize_pending  = true;
    s.resize_in_place = fits;
    Msm8255VidcDecodeResult r;
    r.interrupt      = kIntrFrameDone;
    r.width          = s.stream.width;
    r.height         = s.stream.height;
    r.display_status = ((fits ? kResizeWithinBuffers : kResizeReallocate) << kResolutionChangeShift) | s.display_flags;
    return r;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::Drain(uint32_t channel, Session& s, const Msm8255VidcDecodeRegs& regs) {
    if (!s.draining) {
        std::vector<HostVideoPicture> rest;
        if (!s.decoder->Finish(rest)) emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u drain fails", channel);
        Queue(s, rest);
        s.draining = true;
    }
    if (!s.pending.empty()) return Display(channel, s, regs, kDisplayOnly);
    Msm8255VidcDecodeResult r;
    r.interrupt         = kIntrFwDone;
    r.display_status    = kEmptyBuffer;
    r.resolution_change = s.resize_pending ? 1u : 0u;
    s.draining          = false;
    s.resize_pending    = false;
    s.resize_in_place   = false;
    s.history.clear();
    s.decoder->Flush();
    emu_.Get<Msm8255VidcFieldTags>().Clear(channel);
    return r;
}

Msm8255VidcDecodeResult Msm8255VidcDecoder::Reallocate(uint32_t channel, const Msm8255VidcDecodeRegs& regs) {
    RequireModeled(channel, regs);
    Session& s = Open(channel);
    if (!s.resize_pending) {
        emu_.Get<Fatal>().Die("msm8255 vidc decoder: channel %u reallocates with no resolution change", channel);
    }
    return Drain(channel, s, regs);
}

void Msm8255VidcDecoder::EndChannel(uint32_t channel) {
    sessions_[channel] = Session{};
    emu_.Get<Msm8255VidcFieldTags>().Clear(channel);
}

void Msm8255VidcDecoder::Reset() {
    for (Session& s : sessions_) s = Session{};
    emu_.Get<Msm8255VidcFieldTags>().Reset();
}

void Msm8255VidcDecoder::SaveState(StateWriter& w) const {
    emu_.Get<Msm8255VidcFieldTags>().SaveState(w);
    for (const Session& s : sessions_) {
        w.Write<uint8_t>("vidc_dec_open", s.open ? 1u : 0u);
        w.Write<uint8_t>("vidc_dec_draining", s.draining ? 1u : 0u);
        w.Write<uint8_t>("vidc_dec_resize_pending", s.resize_pending ? 1u : 0u);
        w.Write<uint8_t>("vidc_dec_resize_in_place", s.resize_in_place ? 1u : 0u);
        w.Write<uint8_t>("vidc_dec_decode_order", s.decode_order ? 1u : 0u);
        w.Write("vidc_dec_memory_model", s.memory_model);
        w.Write("vidc_dec_codec", s.stream.codec);
        w.Write("vidc_dec_host_codec", static_cast<uint32_t>(s.stream.host_codec));
        w.Write("vidc_dec_width", s.stream.width);
        w.Write("vidc_dec_height", s.stream.height);
        w.Write("vidc_dec_min_dpb", s.stream.min_dpb);
        w.Write("vidc_dec_crop_horizontal", s.stream.crop_horizontal);
        w.Write("vidc_dec_crop_vertical", s.stream.crop_vertical);
        w.Write("vidc_dec_time_increment_bits", s.stream.time_increment_bits);
        w.Write<uint8_t>("vidc_dec_interlaced", s.stream.interlaced ? 1u : 0u);
        w.Write("vidc_dec_dpb_count", s.dpb_count);
        w.Write("vidc_dec_dpb_bytes", s.dpb_bytes);
        w.Write("vidc_dec_dpb", s.dpb);
        w.Write<uint64_t>("vidc_dec_extradata_bytes", s.stream.extradata.size());
        w.WriteBytes("vidc_dec_extradata", s.stream.extradata.data(), s.stream.extradata.size());
        s.stream.parameter_sets.SaveState(w);
        w.Write<uint64_t>("vidc_dec_history_units", s.history.size());
        for (const Unit& u : s.history) {
            w.Write("vidc_dec_unit_tag", u.tag);
            w.Write<uint64_t>("vidc_dec_unit_bytes", u.bytes.size());
            w.WriteBytes("vidc_dec_unit", u.bytes.data(), u.bytes.size());
        }
        w.Write<uint64_t>("vidc_dec_pending", s.pending.size());
        for (const Pending& p : s.pending) {
            w.Write("vidc_dec_pending_width", p.picture.width);
            w.Write("vidc_dec_pending_height", p.picture.height);
            w.Write("vidc_dec_pending_crop_horizontal", p.crop_horizontal);
            w.Write("vidc_dec_pending_crop_vertical", p.crop_vertical);
            w.Write("vidc_dec_pending_display_flags", p.display_flags);
            w.Write<uint8_t>("vidc_dec_pending_field_rows", p.field_rows ? 1u : 0u);
            w.Write("vidc_dec_pending_tag", p.picture.tag);
            w.Write("vidc_dec_pending_kind", static_cast<uint32_t>(p.picture.kind));
            w.WriteBytes("vidc_dec_pending_y", p.picture.y.data(), p.picture.y.size());
            w.WriteBytes("vidc_dec_pending_cb", p.picture.cb.data(), p.picture.cb.size());
            w.WriteBytes("vidc_dec_pending_cr", p.picture.cr.data(), p.picture.cr.size());
        }
    }
}

void Msm8255VidcDecoder::RestoreState(StateReader& r) {
    Msm8255VidcFieldTags& tags = emu_.Get<Msm8255VidcFieldTags>();
    tags.RestoreState(r);
    for (uint32_t channel = 0; channel < sessions_.size(); ++channel) {
        Session& s = sessions_[channel];
        s          = Session{};
        uint8_t  open = 0u, draining = 0u, resize_pending = 0u, resize_in_place = 0u, decode_order = 0u;
        uint8_t  interlaced = 0u;
        uint32_t host_codec = 0u;
        r.Read("vidc_dec_open", open);
        r.Read("vidc_dec_draining", draining);
        r.Read("vidc_dec_resize_pending", resize_pending);
        r.Read("vidc_dec_resize_in_place", resize_in_place);
        r.Read("vidc_dec_decode_order", decode_order);
        s.decode_order = decode_order != 0u;
        r.Read("vidc_dec_memory_model", s.memory_model);
        r.Read("vidc_dec_codec", s.stream.codec);
        r.Read("vidc_dec_host_codec", host_codec);
        r.Read("vidc_dec_width", s.stream.width);
        r.Read("vidc_dec_height", s.stream.height);
        r.Read("vidc_dec_min_dpb", s.stream.min_dpb);
        r.Read("vidc_dec_crop_horizontal", s.stream.crop_horizontal);
        r.Read("vidc_dec_crop_vertical", s.stream.crop_vertical);
        r.Read("vidc_dec_time_increment_bits", s.stream.time_increment_bits);
        r.Read("vidc_dec_interlaced", interlaced);
        r.Read("vidc_dec_dpb_count", s.dpb_count);
        r.Read("vidc_dec_dpb_bytes", s.dpb_bytes);
        r.Read("vidc_dec_dpb", s.dpb);
        s.stream.interlaced = interlaced != 0u;
        s.stream.host_codec = static_cast<HostVideoCodec>(host_codec);
        uint64_t count      = 0u;
        r.Read("vidc_dec_extradata_bytes", count);
        s.stream.extradata.resize(static_cast<size_t>(count));
        r.ReadBytes("vidc_dec_extradata", s.stream.extradata.data(), s.stream.extradata.size());
        s.stream.parameter_sets.RestoreState(r);
        s.stream.vc1 = Msm8255VidcVc1Sequence(s.stream);
        r.Read("vidc_dec_history_units", count);
        s.history.resize(static_cast<size_t>(count));
        for (Unit& u : s.history) {
            uint64_t bytes = 0u;
            r.Read("vidc_dec_unit_tag", u.tag);
            r.Read("vidc_dec_unit_bytes", bytes);
            u.bytes.resize(static_cast<size_t>(bytes));
            r.ReadBytes("vidc_dec_unit", u.bytes.data(), u.bytes.size());
        }
        r.Read("vidc_dec_pending", count);
        s.pending.resize(static_cast<size_t>(count));
        for (Pending& p : s.pending) {
            uint8_t field_rows = 0u;
            r.Read("vidc_dec_pending_width", p.picture.width);
            r.Read("vidc_dec_pending_height", p.picture.height);
            r.Read("vidc_dec_pending_crop_horizontal", p.crop_horizontal);
            r.Read("vidc_dec_pending_crop_vertical", p.crop_vertical);
            r.Read("vidc_dec_pending_display_flags", p.display_flags);
            r.Read("vidc_dec_pending_field_rows", field_rows);
            p.field_rows = field_rows != 0u;
            p.picture.y.resize(size_t(p.picture.width) * p.picture.height);
            p.picture.cb.resize(size_t(p.picture.ChromaWidth()) * p.picture.ChromaHeight());
            p.picture.cr.resize(p.picture.cb.size());
            uint32_t kind = 0u;
            r.Read("vidc_dec_pending_tag", p.picture.tag);
            r.Read("vidc_dec_pending_kind", kind);
            p.picture.kind = static_cast<HostVideoPictureKind>(kind);
            r.ReadBytes("vidc_dec_pending_y", p.picture.y.data(), p.picture.y.size());
            r.ReadBytes("vidc_dec_pending_cb", p.picture.cb.data(), p.picture.cb.size());
            r.ReadBytes("vidc_dec_pending_cr", p.picture.cr.data(), p.picture.cr.size());
        }
        s.open            = open != 0u;
        s.draining        = draining != 0u;
        s.resize_pending  = resize_pending != 0u;
        s.resize_in_place = resize_in_place != 0u;
        if (!s.open) continue;
        ApplyStream(s);
        StartDecoder(channel, s);
        std::vector<HostVideoPicture> replayed;
        for (size_t i = 0; i < s.history.size(); ++i) {
            const bool last = i + 1u == s.history.size();
            Decode(channel, s, s.history[i], last && tags.AwaitsSecondField(channel), replayed);
            replayed.clear();
        }
    }
}

REGISTER_SERVICE(Msm8255VidcDecoder);

}
