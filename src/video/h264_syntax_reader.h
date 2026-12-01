#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cerfcore {

struct H264NalUnit {
    size_t   offset = 0;
    size_t   bytes  = 0;
    uint32_t type   = 0;
};

struct H264Sps {
    uint32_t sps_id            = 0;
    uint32_t profile_idc       = 0;
    uint32_t constraint_flags  = 0;
    uint32_t level_idc         = 0;
    uint32_t chroma_format_idc = 1;
    uint32_t bit_depth_luma    = 8;
    uint32_t bit_depth_chroma  = 8;
    uint32_t log2_max_frame_num = 4;
    uint32_t width_mbs         = 0;
    uint32_t height_map_units  = 0;
    bool     frame_mbs_only    = true;
    uint32_t crop_left         = 0;
    uint32_t crop_right        = 0;
    uint32_t crop_top          = 0;
    uint32_t crop_bottom       = 0;

    uint32_t FrameHeightInMbs() const { return (frame_mbs_only ? 1u : 2u) * height_map_units; }
};

struct H264SlicePicture {
    bool field_pic    = false;
    bool bottom_field = false;
};

enum class H264SliceKind : uint32_t {
    kP,
    kB,
    kI,
    kSp,
    kSi,
};

struct H264PpsIds {
    uint32_t pps_id = 0;
    uint32_t sps_id = 0;
};

struct H264SliceStart {
    H264SliceKind kind   = H264SliceKind::kP;
    uint32_t      pps_id = 0;
};

inline constexpr uint32_t kH264NalSlice = 1u;
inline constexpr uint32_t kH264NalIdr   = 5u;
inline constexpr uint32_t kH264NalSps   = 7u;
inline constexpr uint32_t kH264NalPps   = 8u;

inline constexpr uint32_t kH264ProfileIdcBaseline = 66u;
inline constexpr uint32_t kH264ProfileIdcMain     = 77u;
inline constexpr uint32_t kH264ProfileIdcHigh     = 100u;

inline constexpr uint32_t kH264ConstraintSet3 = 0x10u;
inline constexpr uint32_t kH264LevelIdc1b     = 9u;
inline constexpr uint32_t kH264LevelIdc11     = 11u;

inline bool IsH264Vcl(uint32_t type) { return type >= kH264NalSlice && type <= kH264NalIdr; }

std::vector<H264NalUnit>      H264AnnexBUnits(const uint8_t* data, size_t bytes);
std::vector<uint8_t>          H264Rbsp(const uint8_t* nal, size_t bytes);
std::vector<uint8_t>          H264SliceHeaderRbsp(const uint8_t* nal, size_t bytes);
std::optional<H264Sps>        ParseH264Sps(const std::vector<uint8_t>& rbsp);
std::optional<uint32_t>       ParseH264SpsId(const std::vector<uint8_t>& rbsp);
std::optional<H264PpsIds>     ParseH264PpsIds(const std::vector<uint8_t>& rbsp);
std::optional<H264SliceStart> ParseH264SliceStart(const std::vector<uint8_t>& rbsp);
std::optional<H264SlicePicture> ParseH264SlicePicture(const std::vector<uint8_t>& rbsp, const H264Sps& sps);

}
