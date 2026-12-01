#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace cerfcore {

enum class HostVideoCodec : uint32_t {
    kH264,
    kMpeg4,
    kH263,
    kWmv3,
    kVc1,
};

enum class HostVideoOutputOrder : uint32_t {
    kDisplay,
    kDecode,
};

enum class HostVideoPictureKind : uint32_t {
    kIntra,
    kPredicted,
    kBidirectional,
};

struct HostVideoPicture {
    uint32_t             width  = 0;
    uint32_t             height = 0;
    std::vector<uint8_t> y;
    std::vector<uint8_t> cb;
    std::vector<uint8_t> cr;
    int64_t              tag  = 0;
    HostVideoPictureKind kind = HostVideoPictureKind::kIntra;

    uint32_t ChromaWidth() const { return (width + 1u) / 2u; }
    uint32_t ChromaHeight() const { return (height + 1u) / 2u; }
};

class HostVideoDecoder {
public:
    HostVideoDecoder();
    ~HostVideoDecoder();
    HostVideoDecoder(const HostVideoDecoder&)            = delete;
    HostVideoDecoder& operator=(const HostVideoDecoder&) = delete;

    bool Open(HostVideoCodec codec, const std::vector<uint8_t>& extradata, uint32_t width, uint32_t height,
              HostVideoOutputOrder order);
    void Close();
    bool IsOpen() const;
    bool Decode(const uint8_t* bytes, size_t length, int64_t tag, std::vector<HostVideoPicture>& out);
    bool Finish(std::vector<HostVideoPicture>& out);
    bool TakeDecoded(std::vector<HostVideoPicture>& out);
    void Flush();

private:
    struct State;

    bool SendAndReceive(const uint8_t* bytes, size_t length, int64_t tag, std::vector<HostVideoPicture>& out);
    bool Receive(std::vector<HostVideoPicture>& out);
    void KeepLastCapture(size_t first);

    std::unique_ptr<State> state_;
};

}
