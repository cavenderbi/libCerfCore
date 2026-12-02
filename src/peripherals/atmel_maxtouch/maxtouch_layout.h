#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace cerfcore {

inline constexpr uint8_t kMxtT9Touches = 10u;

struct MaxTouchObject {
    uint8_t  type;
    uint16_t start;
    uint8_t  size;
    uint8_t  report_ids;
};

struct MaxTouchFreeRunCurve {
    uint8_t                                 x_size;
    std::array<double, kMxtT9Touches + 1u> hz_by_touches;
};

struct MaxTouchLayout {
    uint8_t                                family;
    uint8_t                                variant;
    uint8_t                                version;
    uint8_t                                build;
    uint8_t                                matrix_x;
    uint8_t                                matrix_y;
    bool                                   matrix_follows_mode;
    std::span<const MaxTouchObject>        objects;
    uint8_t                                mode_object;
    uint8_t                                mode_offset;
    std::span<const MaxTouchFreeRunCurve>  free_run;
};

inline constexpr uint16_t kMxtIdBytes      = 7u;
inline constexpr uint16_t kMxtElementBytes = 6u;
inline constexpr uint16_t kMxtInfoCrcBytes = 3u;
inline constexpr uint16_t kMxtT5Bytes      = 9u;
inline constexpr uint16_t kMxtT6Bytes      = 6u;
inline constexpr uint16_t kMxtMessageBytes = kMxtT5Bytes - 2u;
inline constexpr uint8_t  kMxtContactArea  = 1u;
inline constexpr uint8_t  kMxtNativeXLines = 16u;
inline constexpr uint8_t  kMxtNativeLines  = 16u + 14u;

inline constexpr uint8_t kMxtT5  = 5u;
inline constexpr uint8_t kMxtT6  = 6u;
inline constexpr uint8_t kMxtT7  = 7u;
inline constexpr uint8_t kMxtT8  = 8u;
inline constexpr uint8_t kMxtT9  = 9u;
inline constexpr uint8_t kMxtT15 = 15u;
inline constexpr uint8_t kMxtT18 = 18u;
inline constexpr uint8_t kMxtT19 = 19u;
inline constexpr uint8_t kMxtT20 = 20u;
inline constexpr uint8_t kMxtT22 = 22u;
inline constexpr uint8_t kMxtT23 = 23u;
inline constexpr uint8_t kMxtT24 = 24u;
inline constexpr uint8_t kMxtT25 = 25u;
inline constexpr uint8_t kMxtT27 = 27u;
inline constexpr uint8_t kMxtT28 = 28u;
inline constexpr uint8_t kMxtT37 = 37u;
inline constexpr uint8_t kMxtT38 = 38u;
inline constexpr uint8_t kMxtT40 = 40u;
inline constexpr uint8_t kMxtT42 = 42u;
inline constexpr uint8_t kMxtT44 = 44u;
inline constexpr uint8_t kMxtT46 = 46u;
inline constexpr uint8_t kMxtT47 = 47u;
inline constexpr uint8_t kMxtT48 = 48u;

inline constexpr uint16_t kMxtT7IdleAcqIntOff  = 0u;
inline constexpr uint16_t kMxtT7ActvAcqIntOff  = 1u;
inline constexpr uint16_t kMxtT7ActvToIdleOff  = 2u;
inline constexpr uint16_t kMxtT9CtrlOff        = 0u;
inline constexpr uint16_t kMxtT9XOriginOff     = 1u;
inline constexpr uint16_t kMxtT9YOriginOff     = 2u;
inline constexpr uint16_t kMxtT9XSizeOff       = 3u;
inline constexpr uint16_t kMxtT9YSizeOff       = 4u;
inline constexpr uint16_t kMxtT9TchdiOff       = 8u;
inline constexpr uint16_t kMxtT9OrientOff      = 9u;
inline constexpr uint16_t kMxtT9MovHystIOff    = 11u;
inline constexpr uint16_t kMxtT9MovHystNOff    = 12u;
inline constexpr uint16_t kMxtT9NumTouchOff    = 14u;
inline constexpr uint16_t kMxtT9XRangeOff      = 18u;
inline constexpr uint16_t kMxtT9YRangeOff      = 20u;
inline constexpr uint16_t kMxtT9YEdgeCtrlOff   = 28u;
inline constexpr uint16_t kMxtT9JumpLimitOff   = 30u;
inline constexpr uint16_t kMxtT9NextTchdiOff   = 34u;
inline constexpr uint16_t kMxtT18CtrlOff       = 0u;
inline constexpr uint16_t kMxtT18CommandOff    = 1u;

inline constexpr uint8_t kMxtCtrlEnable = 0x01u;
inline constexpr uint8_t kMxtCtrlRpten  = 0x02u;
inline constexpr uint8_t kMxtT9Detect   = 0x80u;
inline constexpr uint8_t kMxtT18Mode    = 0x04u;
inline constexpr uint8_t kMxtT18ChgLow  = 3u;

inline constexpr uint8_t kMxtReportIdInvalid = 0xFFu;

inline constexpr uint16_t kMxtRange10BitMax = 1023u;

constexpr uint16_t MxtEffectiveRange(uint16_t range) { return range == 0u ? kMxtRange10BitMax : range; }

constexpr bool MxtRange12Bit(uint16_t effective_range) { return effective_range > kMxtRange10BitMax; }

constexpr const MaxTouchObject* MxtFind(std::span<const MaxTouchObject> objects, uint8_t type) {
    for (const MaxTouchObject& o : objects) {
        if (o.type == type) return &o;
    }
    return nullptr;
}

constexpr uint8_t MxtFirstReportId(std::span<const MaxTouchObject> objects, uint8_t type) {
    uint8_t next = 1u;
    for (const MaxTouchObject& o : objects) {
        if (o.type == type) return next;
        next = static_cast<uint8_t>(next + o.report_ids);
    }
    return kMxtReportIdInvalid;
}

constexpr uint8_t MxtReportIdCount(std::span<const MaxTouchObject> objects) {
    uint8_t count = 0u;
    for (const MaxTouchObject& o : objects) count = static_cast<uint8_t>(count + o.report_ids);
    return count;
}

constexpr uint16_t MxtMapEnd(std::span<const MaxTouchObject> objects) {
    uint16_t end = 0u;
    for (const MaxTouchObject& o : objects) {
        if (o.start + o.size > end) end = static_cast<uint16_t>(o.start + o.size);
    }
    return end;
}

constexpr bool MxtVolatileObject(uint8_t type) {
    return type == kMxtT37 || type == kMxtT44 || type == kMxtT5 || type == kMxtT6;
}

constexpr bool MxtFreeRunOrdered(std::span<const MaxTouchFreeRunCurve> curves) {
    if (curves.size() < 2u) return false;
    for (size_t i = 1u; i < curves.size(); ++i) {
        if (curves[i].x_size <= curves[i - 1u].x_size) return false;
    }
    for (const MaxTouchFreeRunCurve& c : curves) {
        for (const double hz : c.hz_by_touches) {
            if (hz <= 0.0) return false;
        }
    }
    return true;
}

constexpr bool MxtLayoutConsistent(std::span<const MaxTouchObject> objects) {
    const MaxTouchObject* t5  = MxtFind(objects, kMxtT5);
    const MaxTouchObject* t6  = MxtFind(objects, kMxtT6);
    const MaxTouchObject* t9  = MxtFind(objects, kMxtT9);
    const MaxTouchObject* t38 = MxtFind(objects, kMxtT38);
    if (!t5 || t5->size != kMxtT5Bytes || !t6 || t6->size != kMxtT6Bytes || !t9 ||
        t9->report_ids != kMxtT9Touches || !MxtFind(objects, kMxtT7) || !MxtFind(objects, kMxtT18) || !t38) {
        return false;
    }
    const uint16_t info_end = static_cast<uint16_t>(kMxtIdBytes + objects.size() * kMxtElementBytes + kMxtInfoCrcBytes);
    for (const MaxTouchObject& o : objects) {
        const bool in_nvm = o.start >= t38->start;
        if (o.start < info_end || MxtVolatileObject(o.type) == in_nvm) return false;
    }
    return true;
}

}
