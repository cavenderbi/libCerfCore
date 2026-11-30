#include "msm8255_vpe_job.h"

#include "msm8255_id.h"
#include "msm8255_pixel_format.h"
#include "msm8255_reg_fields.h"
#include "msm8255_vpe_regs.h"
#include "../../lcd/plane_pack.h"
#include "../../lcd/qseed_scaler.h"

#include <cerfcore/boards/board_context.h>
#include <cerfcore/core/cerf_emulator.h>
#include <cerfcore/core/fatal.h>
#include <cerfcore/cpu/emulated_memory.h>

namespace cerfcore {

namespace {

using namespace msm8255_vpe;
using namespace msm8255_pixel_format;
using namespace msm8255_reg_fields;

constexpr uint32_t kOpModeled = kOpScaleX | kOpScaleY | kOpConvertYcbcr2Rgb | kOpRotOn | kOpRot90 | kOpFlipLr |
                                kOpFlipUd | kOpBlendOn | (3u << kOpBlendSelectShift) | kOpBlendReverse |
                                (3u << kOpSrcChromaShift) | kOpSrcOffsite | (3u << kOpDstChromaShift) |
                                kOpDstOffsite | kOpBlendCalphaTransp | (3u << kOpBgChromaShift) | kOpBgOffsite |
                                kOpDeintField | kOpDstYcbcr;
constexpr uint32_t kOpRotBits = kOpRot90 | kOpFlipLr | kOpFlipUd;

constexpr uint32_t kSrcPseudoPlanar = 2u << kFormatPlanesShift;
constexpr uint32_t kSrcModeled = 0xFFu | kFormatAlphaEnable | (3u << kFormatCppShift) | (3u << kFormatUnpackShift) |
                                 kFormatTight | kFormatAlignMsb | kSrcPseudoPlanar;

constexpr uint32_t kDstAlphaEnable   = 1u << 8;
constexpr uint32_t kDstPacketShift   = 9u;
constexpr uint32_t kDstTight         = 1u << 13;
constexpr uint32_t kDstAlignMsb      = 1u << 14;
constexpr uint32_t kDstBppShift      = 16u;
constexpr uint32_t kDstPseudoPlanar  = 1u << 19;
constexpr uint32_t kDstModeled = 0xFFu | kDstAlphaEnable | (3u << kDstPacketShift) | kDstTight | kDstAlignMsb |
                                 (3u << kDstBppShift) | kDstPseudoPlanar;

constexpr uint32_t kSrcMask   = 0x1FFFu;
constexpr uint32_t kOutMask   = 0xFFFu;
constexpr uint8_t  kAlphaFull = 0xFFu;

QseedScaler::Axis ScaleAxis(bool on, bool mn, uint32_t set, uint32_t step,
                            const QseedScaler::CoefficientRead& coefficient) {
    if (!on) return {QseedScaler::kUnitPixelRepeat, kPlanePhaseOne, false, {}};
    if (mn) return {QseedScaler::kUnitMn, step, false, {}};
    return {QseedScaler::kUnitFir, step, false, QseedScaler::SelectTaps(coefficient, set, kTapBits)};
}

uint32_t KeyOf(const PlaneSample& s) {
    return uint32_t(s.c0) | (uint32_t(s.c1) << 8) | (uint32_t(s.c2) << 16);
}

}

REGISTER_SERVICE(Msm8255VpeJob);

bool Msm8255VpeJob::ShouldRegister() {
    return emu_.Get<BoardContext>().GetSocId() == SocId::Msm8255;
}

PlaneLayout Msm8255VpeJob::Layout(uint32_t format, uint32_t unpack, uint32_t chroma, const char* unit) {
    return emu_.Get<Msm8255PixelFormat>().Decode(format | (chroma << kFormatChromaShift), unpack, unit, 0u);
}

uint32_t Msm8255VpeJob::FieldPattern(uint32_t format, uint32_t pattern, const char* unit) {
    const bool chroma_plane = (format & kSrcPseudoPlanar) != 0u;
    uint32_t bytes = 0u, fields = 0u;
    for (uint32_t i = 0; i < 4u; ++i) {
        const uint32_t c = (pattern >> (4u * i)) & 0xFu;
        if (chroma_plane && c == kPlaneComponentLuma) continue;
        bytes |= c << (8u * fields++);
    }
    if (chroma_plane && fields != ((format >> kFormatUnpackShift) & 3u) + 1u) {
        emu_.Get<Fatal>().Die("msm8255 vpe: %s format %08X pattern %08X is not modeled", unit, format, pattern);
    }
    return bytes;
}

void Msm8255VpeJob::Run(const Msm8255VpeRegisterRead& reg) {
    const uint32_t op = reg(kRegOpMode);
    const uint32_t out_size = reg(kRegOutSize);
    const uint32_t out_w = Low(out_size, kOutMask), out_h = High(out_size, kOutMask);
    if ((op & ~kOpModeled) != 0u || ((op & kOpRotOn) == 0u && (op & kOpRotBits) != 0u) || out_w == 0u ||
        out_h == 0u) {
        emu_.Get<Fatal>().Die("msm8255 vpe: op mode %08X with output size %08X is not modeled", op, out_size);
    }
    if (reg(kRegUnnamed10250) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vpe: register 0x10250 = %08X is not modeled", reg(kRegUnnamed10250));
    }
    Fetch(reg, op);
    const bool rot90 = (op & kOpRotOn) != 0u && (op & kOpRot90) != 0u;
    Scale(reg, op, rot90 ? out_h : out_w, rot90 ? out_w : out_h);
    Transform(op, out_w, out_h);
    Blend(reg, op, out_w, out_h);
    Pack(reg, op, out_w, out_h);
}

void Msm8255VpeJob::Fetch(const Msm8255VpeRegisterRead& reg, uint32_t op) {
    const uint32_t format = reg(kRegSrcFormat);
    const uint32_t size   = reg(kRegSrcSize);
    src_w_ = Low(size, kSrcMask);
    src_h_ = High(size, kSrcMask);
    if ((format & ~kSrcModeled) != 0u || src_w_ == 0u || src_h_ == 0u) {
        emu_.Get<Fatal>().Die("msm8255 vpe: source format %08X size %08X is not modeled", format, size);
    }
    PlaneSource src;
    src.layout  = Layout(format, FieldPattern(format, reg(kRegSrcUnpack), "source"), (op >> kOpSrcChromaShift) & 3u,
                         "vpe source");
    src.base    = {reg(kRegSrcp0), reg(kRegSrcp1), 0u};
    src.stride  = {Low(reg(kRegSrcYstride), kHalfMask), High(reg(kRegSrcYstride), kHalfMask), 0u};
    src.x       = Low(reg(kRegSrcXy), kSrcMask);
    src.y       = High(reg(kRegSrcXy), kSrcMask);
    src.w       = src_w_;
    src.h       = src_h_;
    src.frame_w = Low(reg(kRegSrcImageSize), kSrcMask);
    src.frame_h = High(reg(kRegSrcImageSize), kSrcMask);
    auto& mem = emu_.Get<EmulatedMemory>();
    emu_.Get<PlaneFetch>().Fetch(
        src, [&mem](uint32_t address, uint8_t* dst, uint32_t bytes) { mem.CopyOut(address, dst, bytes); },
        scratch_, source_);
}

void Msm8255VpeJob::Scale(const Msm8255VpeRegisterRead& reg, uint32_t op, uint32_t dst_w, uint32_t dst_h) {
    auto& fatal = emu_.Get<Fatal>();
    const bool scale_x = (op & kOpScaleX) != 0u, scale_y = (op & kOpScaleY) != 0u;
    if ((!scale_x && src_w_ != dst_w) || (!scale_y && src_h_ != dst_h)) {
        fatal.Die("msm8255 vpe: op mode %08X resizes %ux%u to %ux%u", op, src_w_, src_h_, dst_w, dst_h);
    }
    if (!scale_x && !scale_y) {
        scaled_.swap(source_);
        return;
    }
    const uint32_t config = reg(kRegScaleConfig);
    const uint32_t step_x = reg(kRegPhaseXStep), step_y = reg(kRegPhaseYStep);
    if ((config & ~kScaleConfigModeled) != 0u || reg(kRegPhaseXInit) != 0u || reg(kRegPhaseYInit) != 0u ||
        (scale_x && step_x == 0u) || (scale_y && step_y == 0u)) {
        fatal.Die("msm8255 vpe: scale config %08X phase init %08X %08X steps %08X %08X is not modeled", config,
                  reg(kRegPhaseXInit), reg(kRegPhaseYInit), step_x, step_y);
    }
    const QseedScaler::CoefficientRead coefficient = [&reg](uint32_t word) { return reg(kCoefBase + 4u * word); };
    const QseedScaler::Axis ax = ScaleAxis(scale_x, (config & kScaleXMn) != 0u, (config >> kScaleXSetShift) & 3u,
                                           step_x, coefficient);
    const QseedScaler::Axis ay = ScaleAxis(scale_y, (config & kScaleYMn) != 0u, (config >> kScaleYSetShift) & 3u,
                                           step_y, coefficient);
    emu_.Get<QseedScaler>().Scale(source_, src_w_, src_h_, ax, ay, dst_w, dst_h, columns_, scaled_);
}

void Msm8255VpeJob::Transform(uint32_t op, uint32_t out_w, uint32_t out_h) {
    if ((op & kOpRotOn) == 0u || (op & kOpRotBits) == 0u) {
        frame_.swap(scaled_);
        return;
    }
    emu_.Get<PlaneFetch>().RotateFlip(scaled_, out_w, out_h, (op & kOpRot90) != 0u, (op & kOpFlipLr) != 0u,
                                      (op & kOpFlipUd) != 0u, frame_);
}

void Msm8255VpeJob::Blend(const Msm8255VpeRegisterRead& reg, uint32_t op, uint32_t out_w, uint32_t out_h) {
    if ((op & kOpBlendOn) == 0u) return;
    auto& fatal = emu_.Get<Fatal>();
    const uint32_t select = (op >> kOpBlendSelectShift) & 3u;
    const uint32_t format = reg(kRegBgFormat);
    if (select != kBlendSelectConstantAlpha || (format & ~kSrcModeled) != 0u ||
        (format & kSrcPseudoPlanar) != 0u) {
        fatal.Die("msm8255 vpe: blend op mode %08X with background format %08X is not modeled", op, format);
    }
    PlaneSource bg;
    bg.layout  = Layout(format, reg(kRegBgUnpack), (op >> kOpBgChromaShift) & 3u, "vpe background");
    bg.base    = {reg(kRegBgp0), 0u, 0u};
    bg.stride  = {Low(reg(kRegBgYstride), kHalfMask), 0u, 0u};
    bg.x       = Low(reg(kRegBgXy), kOutMask);
    bg.y       = High(reg(kRegBgXy), kOutMask);
    bg.w       = out_w;
    bg.h       = out_h;
    bg.frame_w = Low(reg(kRegBgImageSize), kOutMask);
    bg.frame_h = High(reg(kRegBgImageSize), kOutMask);
    auto& mem = emu_.Get<EmulatedMemory>();
    emu_.Get<PlaneFetch>().Fetch(
        bg, [&mem](uint32_t address, uint8_t* dst, uint32_t bytes) { mem.CopyOut(address, dst, bytes); },
        scratch_, background_);
    const uint32_t word    = reg(kRegBlendWord);
    const uint8_t  alpha   = static_cast<uint8_t>(word >> 24);
    const uint32_t key     = word & 0xFFFFFFu;
    const bool     reverse = (op & kOpBlendReverse) != 0u, keyed = (op & kOpBlendCalphaTransp) != 0u;
    for (size_t i = 0; i < frame_.size(); ++i) {
        const PlaneSample top    = reverse ? background_[i] : frame_[i];
        const PlaneSample bottom = reverse ? frame_[i] : background_[i];
        const uint8_t     a      = keyed && KeyOf(top) == key ? uint8_t{0} : alpha;
        const uint8_t     b      = static_cast<uint8_t>(kAlphaFull - a);
        frame_[i] = PlaneSample{static_cast<uint8_t>(PlaneMix(top.c0, a, bottom.c0, b, kAlphaFull)),
                                static_cast<uint8_t>(PlaneMix(top.c1, a, bottom.c1, b, kAlphaFull)),
                                static_cast<uint8_t>(PlaneMix(top.c2, a, bottom.c2, b, kAlphaFull)),
                                kPlaneAlphaOpaque};
    }
}

void Msm8255VpeJob::Pack(const Msm8255VpeRegisterRead& reg, uint32_t op, uint32_t out_w, uint32_t out_h) {
    const uint32_t format = reg(kRegOutFormat);
    if ((format & ~kDstModeled) != 0u) {
        emu_.Get<Fatal>().Die("msm8255 vpe: output format %08X is not modeled", format);
    }
    const uint32_t word = (format & (0xFFu | kDstAlphaEnable)) |
                          (((format >> kDstBppShift) & 3u) << kFormatCppShift) |
                          (((format >> kDstPacketShift) & 3u) << kFormatUnpackShift) |
                          ((format & kDstTight) != 0u ? kFormatTight : 0u) |
                          ((format & kDstAlignMsb) != 0u ? kFormatAlignMsb : 0u) |
                          ((format & kDstPseudoPlanar) != 0u ? kSrcPseudoPlanar : 0u);
    PlaneSource dst;
    dst.layout = Layout(word, FieldPattern(word, reg(kRegOutPack), "output"), (op >> kOpDstChromaShift) & 3u,
                        "vpe output");
    dst.base   = {reg(kRegOutp0), reg(kRegOutp1), 0u};
    dst.stride = {Low(reg(kRegOutYstride), kHalfMask), High(reg(kRegOutYstride), kHalfMask), 0u};
    dst.w      = out_w;
    dst.h      = out_h;
    auto& mem = emu_.Get<EmulatedMemory>();
    emu_.Get<PlanePack>().Pack(dst, (op & kOpDstOffsite) != 0u, frame_,
                               [&mem](uint32_t address, const uint8_t* src, uint32_t bytes) {
                                   mem.CopyIn(address, src, bytes);
                               });
}

}
