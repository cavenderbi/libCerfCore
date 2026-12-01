#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace cerfcore {

enum class HostAudioCodec : uint32_t {
    kPcmS16le,
    kWmaV2,
    kWmaPro,
    kMp3,
    kAac,
    kAacLatm,
    kAmrNb,
    kAmrWb,
    kQcelp,
    kEvrc,
};

enum class HostAudioFraming : uint32_t {
    kParser,
    kFixedPackets,
    kPacketPerBuffer,
    kRateBytePackets,
};

struct HostAudioFormat {
    HostAudioCodec          codec           = HostAudioCodec::kPcmS16le;
    HostAudioFraming        framing         = HostAudioFraming::kParser;
    uint32_t                sample_rate     = 0;
    uint32_t                channels        = 0;
    uint32_t                block_align     = 0;
    bool                    block_align_from_first_packet = false;
    uint32_t                bit_rate        = 0;
    std::array<uint8_t, 5>  rate_packet_bytes{};
    std::vector<uint8_t>    extradata{};
    bool                    native_output   = false;
};

struct HostAudioSpan {
    int64_t pts    = 0;
    size_t  frames = 0;
};

enum class HostAacExtension : uint32_t {
    kNone,
    kSbr,
    kSbrPs,
};

class HostAudioDecoder {
public:
    static constexpr uint32_t kOutRateHz   = 48000u;
    static constexpr uint32_t kOutChannels = 2u;
    static constexpr int64_t  kNoPts       = INT64_MIN;

    enum class Result : uint32_t {
        kOk,
        kPacketSizeChanged,
        kBadRateByte,
        kDecoderFailed,
    };

    HostAudioDecoder();
    ~HostAudioDecoder();
    HostAudioDecoder(const HostAudioDecoder&)            = delete;
    HostAudioDecoder& operator=(const HostAudioDecoder&) = delete;

    bool   Open(const HostAudioFormat& format);
    void   Close();
    bool   IsOpen() const;
    size_t PendingBytes() const;
    Result Decode(const uint8_t* bytes, size_t length, std::vector<int16_t>& out, int64_t pts = kNoPts,
                  std::vector<HostAudioSpan>* spans = nullptr);
    Result Finish(std::vector<int16_t>& out, std::vector<HostAudioSpan>* spans = nullptr);
    void   Flush();

    uint32_t         OutputRate() const;
    uint32_t         OutputChannels() const;
    HostAacExtension AacExtension() const;

private:
    struct State;

    bool   OpenCodec(uint32_t block_align);
    Result DecodePacket(const uint8_t* data, size_t size, int64_t pts, std::vector<int16_t>& out,
                        std::vector<HostAudioSpan>* spans);
    Result DecodePending(size_t fresh_from, int64_t pts, std::vector<int16_t>& out, std::vector<HostAudioSpan>* spans);
    Result Drain(std::vector<int16_t>& out, std::vector<HostAudioSpan>* spans);
    Result Resample(const uint8_t* const* planes, int samples, std::vector<int16_t>& out);

    HostAudioFormat        format_{};
    std::unique_ptr<State> state_;
    bool                   configured_ = false;
};

}
