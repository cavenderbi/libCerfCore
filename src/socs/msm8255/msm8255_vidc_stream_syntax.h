#pragma once

#include "../../host/host_video_decoder.h"
#include "../../video/h264_parameter_sets.h"
#include "../../video/vc1_syntax_reader.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cerfcore {

struct Msm8255VidcStreamHeader {
    uint32_t             codec               = 0;
    HostVideoCodec       host_codec          = HostVideoCodec::kH264;
    uint32_t             width               = 0;
    uint32_t             height              = 0;
    uint32_t             min_dpb             = 0;
    uint32_t             profile_level       = 0;
    uint32_t             crop_horizontal     = 0;
    uint32_t             crop_vertical       = 0;
    bool                 interlaced          = false;
    bool                 data_partitioned    = false;
    uint32_t             consumed            = 0;
    uint32_t             time_increment_bits = 1;
    std::vector<uint8_t> extradata;
    H264ParameterSets    parameter_sets;
    std::optional<Vc1SequenceHeader> vc1;
};

enum class Msm8255VidcFieldCoding : uint32_t {
    kFrame,
    kTopField,
    kBottomField,
};

struct Msm8255VidcUnitInfo {
    uint32_t               frame_type = 0;
    Msm8255VidcFieldCoding fields     = Msm8255VidcFieldCoding::kFrame;
};

struct Msm8255VidcInBandFormat {
    uint32_t                width      = 0;
    uint32_t                height     = 0;
    bool                    interlaced = false;
    std::optional<uint32_t> min_dpb;
};

struct Msm8255VidcHeaderFailure {
    uint32_t    code = 0;
    std::string reason;
};

std::optional<Msm8255VidcStreamHeader> Msm8255VidcParseStreamHeader(uint32_t codec, const std::vector<uint8_t>& unit,
                                                                     uint32_t frame_width, uint32_t frame_height,
                                                                     const Msm8255VidcStreamHeader* prior,
                                                                     Msm8255VidcHeaderFailure& failure);
bool Msm8255VidcFieldRows(uint32_t codec, bool interlaced);
std::optional<Vc1SequenceHeader> Msm8255VidcVc1Sequence(const Msm8255VidcStreamHeader& header);
Msm8255VidcUnitInfo Msm8255VidcAnalyzeUnit(const Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit);
std::optional<Msm8255VidcInBandFormat> Msm8255VidcInBandFormatOf(const Msm8255VidcStreamHeader& header,
                                                                  const std::vector<uint8_t>& unit);
void                 Msm8255VidcAbsorbUnit(Msm8255VidcStreamHeader& header, const std::vector<uint8_t>& unit);
std::vector<uint8_t> Msm8255VidcDecoderExtradata(const Msm8255VidcStreamHeader& header);
bool     Msm8255VidcIsAccessPoint(const Msm8255VidcStreamHeader& header, uint32_t frame_type);
uint32_t Msm8255VidcPictureFrameType(HostVideoPictureKind kind);

}
