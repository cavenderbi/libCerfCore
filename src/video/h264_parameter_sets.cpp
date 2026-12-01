#include "h264_parameter_sets.h"
#include "start_code_units.h"

#include <cerfcore/state/state_stream.h>

#include <initializer_list>
#include <iterator>

namespace cerfcore {

namespace {

constexpr uint32_t kNoId = 0xFFFFFFFFu;

struct ParsedSet {
    bool                   is_sps = false;
    uint32_t               id     = 0u;
    uint32_t               sps_id = 0u;
    std::optional<H264Sps> sps;
};

std::optional<ParsedSet> ParseSet(const uint8_t* nal, size_t bytes, uint32_t type) {
    ParsedSet set;
    if (type == kH264NalSps) {
        const std::vector<uint8_t> rbsp = H264Rbsp(nal, bytes);
        const auto                 id   = ParseH264SpsId(rbsp);
        if (!id) return std::nullopt;
        set.is_sps = true;
        set.id     = *id;
        set.sps    = ParseH264Sps(rbsp);
        return set;
    }
    if (type == kH264NalPps) {
        const auto ids = ParseH264PpsIds(H264Rbsp(nal, bytes));
        if (!ids) return std::nullopt;
        set.id     = ids->pps_id;
        set.sps_id = ids->sps_id;
        return set;
    }
    return std::nullopt;
}

void SaveTable(StateWriter& w, const char* count_name, const char* id_name, const char* bytes_name,
               const char* nal_name, const std::map<uint32_t, std::vector<uint8_t>>& table) {
    w.Write<uint64_t>(count_name, table.size());
    for (const auto& [id, nal] : table) {
        w.Write(id_name, id);
        w.Write<uint64_t>(bytes_name, nal.size());
        w.WriteBytes(nal_name, nal.data(), nal.size());
    }
}

void RestoreTable(StateReader& r, const char* count_name, const char* id_name, const char* bytes_name,
                  const char* nal_name, std::map<uint32_t, std::vector<uint8_t>>& table) {
    uint64_t count = 0u;
    r.Read(count_name, count);
    for (uint64_t i = 0; i < count; ++i) {
        uint32_t id    = 0u;
        uint64_t bytes = 0u;
        r.Read(id_name, id);
        r.Read(bytes_name, bytes);
        std::vector<uint8_t>& nal = table[id];
        nal.resize(static_cast<size_t>(bytes));
        r.ReadBytes(nal_name, nal.data(), nal.size());
    }
}

std::optional<uint32_t> FromSaved(uint32_t id) { return id == kNoId ? std::nullopt : std::optional<uint32_t>(id); }

}

void H264ParameterSets::Store(const uint8_t* data, const H264NalUnit& nal) {
    const uint8_t* bytes = data + nal.offset;
    const auto     set   = ParseSet(bytes, nal.bytes, nal.type);
    if (!set) return;
    if (set->is_sps) {
        sps_[set->id].assign(bytes, bytes + nal.bytes);
        parsed_sps_[set->id] = set->sps;
        last_sps_            = set->id;
    } else {
        pps_[set->id].assign(bytes, bytes + nal.bytes);
        pps_sps_[set->id] = set->sps_id;
        last_pps_         = set->id;
    }
}

void H264ParameterSets::Absorb(const uint8_t* data, size_t bytes) {
    for (const H264NalUnit& nal : H264AnnexBUnits(data, bytes)) Store(data, nal);
}

std::optional<H264Sps> H264ParameterSets::Active(const uint8_t* data, size_t bytes) const {
    SpsTable                unit_sps;
    PpsLinks                unit_pps;
    std::optional<uint32_t> last_sps = last_sps_, last_pps = last_pps_;
    auto sps_of = [&](uint32_t sps_id) -> std::optional<H264Sps> {
        const auto in_unit = unit_sps.find(sps_id);
        if (in_unit != unit_sps.end()) return in_unit->second;
        const auto stored = parsed_sps_.find(sps_id);
        if (stored == parsed_sps_.end()) return std::nullopt;
        return stored->second;
    };
    auto sps_of_pps = [&](uint32_t pps_id) -> std::optional<H264Sps> {
        const auto in_unit = unit_pps.find(pps_id);
        if (in_unit != unit_pps.end()) return sps_of(in_unit->second);
        const auto stored = pps_sps_.find(pps_id);
        if (stored == pps_sps_.end()) return std::nullopt;
        return sps_of(stored->second);
    };
    for (const H264NalUnit& nal : H264AnnexBUnits(data, bytes)) {
        const uint8_t* nal_bytes = data + nal.offset;
        if (IsH264Vcl(nal.type)) {
            const auto slice = ParseH264SliceStart(H264SliceHeaderRbsp(nal_bytes, nal.bytes));
            if (!slice) return std::nullopt;
            return sps_of_pps(slice->pps_id);
        }
        const auto set = ParseSet(nal_bytes, nal.bytes, nal.type);
        if (!set) continue;
        if (set->is_sps) {
            unit_sps[set->id] = set->sps;
            last_sps          = set->id;
        } else {
            unit_pps[set->id] = set->sps_id;
            last_pps          = set->id;
        }
    }
    if (last_pps) return sps_of_pps(*last_pps);
    if (last_sps) return sps_of(*last_sps);
    return std::nullopt;
}

std::vector<uint8_t> H264ParameterSets::AnnexB() const {
    std::vector<uint8_t> out;
    for (const auto* table : {&sps_, &pps_}) {
        for (const auto& [id, nal] : *table) {
            out.insert(out.end(), std::begin(kAnnexBStartCode), std::end(kAnnexBStartCode));
            out.insert(out.end(), nal.begin(), nal.end());
        }
    }
    return out;
}

void H264ParameterSets::SaveState(StateWriter& w) const {
    SaveTable(w, "h264_sps_count", "h264_sps_id", "h264_sps_bytes", "h264_sps", sps_);
    SaveTable(w, "h264_pps_count", "h264_pps_id", "h264_pps_bytes", "h264_pps", pps_);
    w.Write("h264_last_sps", last_sps_.value_or(kNoId));
    w.Write("h264_last_pps", last_pps_.value_or(kNoId));
}

void H264ParameterSets::RestoreState(StateReader& r) {
    *this = H264ParameterSets{};
    RestoreTable(r, "h264_sps_count", "h264_sps_id", "h264_sps_bytes", "h264_sps", sps_);
    RestoreTable(r, "h264_pps_count", "h264_pps_id", "h264_pps_bytes", "h264_pps", pps_);
    for (const auto& [id, nal] : sps_) parsed_sps_[id] = ParseSet(nal.data(), nal.size(), kH264NalSps)->sps;
    for (const auto& [id, nal] : pps_) pps_sps_[id] = ParseSet(nal.data(), nal.size(), kH264NalPps)->sps_id;
    uint32_t last_sps = kNoId, last_pps = kNoId;
    r.Read("h264_last_sps", last_sps);
    r.Read("h264_last_pps", last_pps);
    last_sps_ = FromSaved(last_sps);
    last_pps_ = FromSaved(last_pps);
}

}
