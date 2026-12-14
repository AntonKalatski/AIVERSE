// REEL ISO BMFF container (MP4 / MOV): demuxer and muxer (docs/video.md).
//
// Pure C++ without platform code. The demuxer reads box headers through a ByteSource, loads only `moov` into
// memory and builds per-track sample tables; sample payloads are read on demand. Every size and offset is
// bounds-checked, so a truncated or hostile file returns an error instead of reading out of range.
// The muxer writes `ftyp`, one `mdat` (64-bit size, patched at finish) and `moov` at the end.
//
// GPU-TWIN: exempt — container parsing and muxing are control and I/O, not bulk computation.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aiverse::video {

enum class TrackKind : uint8_t { Video, Audio, Other };
enum class Codec : uint8_t { Unknown, H264, Hevc, Vp9, Av1, Mjpeg, Aac, PcmS16LE, PcmS16BE, PcmF32LE, Opus };

std::string_view codecName(Codec c);
bool isPcm(Codec c);

// Random-access input. Implementations: memory span, stdio file.
class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual uint64_t size() const = 0;
    virtual bool read(uint64_t offset, void* dst, size_t bytes) = 0;
};
class MemorySource final : public ByteSource {
    std::span<const uint8_t> data_;
public:
    explicit MemorySource(std::span<const uint8_t> data) : data_(data) {}
    uint64_t size() const override { return data_.size(); }
    bool read(uint64_t offset, void* dst, size_t bytes) override;
};
// Owns its bytes (a file read through platform::readContentFile from a package, a download).
class BufferSource final : public ByteSource {
    std::string bytes_;
    MemorySource view_;
public:
    explicit BufferSource(std::string bytes)
        : bytes_(std::move(bytes)), view_({reinterpret_cast<const uint8_t*>(bytes_.data()), bytes_.size()}) {}
    uint64_t size() const override { return bytes_.size(); }
    bool read(uint64_t offset, void* dst, size_t bytes) override { return view_.read(offset, dst, bytes); }
};
class FileSource final : public ByteSource {
    std::FILE* f_ = nullptr;
    uint64_t size_ = 0;
public:
    FileSource() = default;
    FileSource(const FileSource&) = delete;
    FileSource& operator=(const FileSource&) = delete;
    ~FileSource() override;
    bool open(const std::string& path);
    uint64_t size() const override { return size_; }
    bool read(uint64_t offset, void* dst, size_t bytes) override;
};

// Seekable output for the muxer.
class ByteSink {
public:
    virtual ~ByteSink() = default;
    virtual bool write(const void* data, size_t bytes) = 0;
    virtual uint64_t position() const = 0;
    virtual bool patch(uint64_t offset, const void* data, size_t bytes) = 0;   // overwrite already written bytes
};
class MemorySink final : public ByteSink {
public:
    std::vector<uint8_t> bytes;
    bool write(const void* data, size_t n) override;
    uint64_t position() const override { return bytes.size(); }
    bool patch(uint64_t offset, const void* data, size_t n) override;
};
class FileSink final : public ByteSink {
    std::FILE* f_ = nullptr;
    uint64_t pos_ = 0;
    bool ok_ = true;
public:
    FileSink() = default;
    FileSink(const FileSink&) = delete;
    FileSink& operator=(const FileSink&) = delete;
    ~FileSink() override;
    bool open(const std::string& path);
    bool close();
    bool write(const void* data, size_t n) override;
    uint64_t position() const override { return pos_; }
    bool patch(uint64_t offset, const void* data, size_t n) override;
};

// One access unit. Times are in the track timescale. PCM tracks collapse each chunk into one Sample whose
// duration is its frame count (millions of one-frame samples would otherwise be stored).
struct Sample {
    uint64_t offset = 0;
    uint32_t size = 0;
    uint32_t duration = 0;
    int64_t dts = 0;
    int64_t pts = 0;
    bool sync = true;
};

struct Track {
    uint32_t id = 0;
    TrackKind kind = TrackKind::Other;
    Codec codec = Codec::Unknown;
    std::string fourcc;              // sample entry type, e.g. "avc1", "jpeg", "sowt"
    uint32_t timescale = 0;
    uint64_t duration = 0;           // in timescale units
    int64_t presentationOffset = 0;  // edit list media start (timescale units), subtracted from pts for playback
    // video
    uint16_t width = 0, height = 0;
    int rotation = 0;                // display rotation from the track matrix: 0, 90, 180, 270 (clockwise)
    // audio
    uint32_t sampleRate = 0;
    uint16_t channels = 0, bitsPerSample = 0;
    std::vector<uint8_t> codecConfig;   // avcC / hvcC payload, AudioSpecificConfig for AAC, empty otherwise
    std::vector<Sample> samples;        // decode order

    int64_t toMicroseconds(int64_t t) const;
    int64_t fromMicroseconds(int64_t us) const;
    // Index of the last sync sample whose presentation time is <= us (0 when none), for seeking.
    size_t syncSampleAtOrBefore(int64_t us) const;
};

struct Movie {
    bool quicktime = false;          // ftyp major brand "qt  "
    std::string majorBrand;
    uint32_t timescale = 0;
    uint64_t duration = 0;
    std::vector<Track> tracks;

    const Track* firstTrack(TrackKind kind) const;
    int64_t durationMicroseconds() const;
};

// Parses the container. Fragmented files (moof) are rejected with an explicit error in V1.
std::optional<Movie> readMovie(ByteSource& src, std::string* error = nullptr);
// Reads one sample payload.
bool readSample(ByteSource& src, const Sample& s, std::vector<uint8_t>& out);

// Muxer. Usage: begin(); addVideoTrack()/addAudioTrack(); writeSample()...; finish().
class MovieWriter {
public:
    enum class Brand : uint8_t { Mp4, QuickTime };
    struct VideoTrackDesc {
        Codec codec = Codec::H264;
        uint16_t width = 0, height = 0;
        uint32_t timescale = 90000;
        std::vector<uint8_t> codecConfig;   // avcC / hvcC payload for H264 / HEVC
        int rotation = 0;                   // display rotation written to the track matrix: 0, 90, 180, 270 (clockwise)
    };
    struct AudioTrackDesc {
        Codec codec = Codec::Aac;
        uint32_t sampleRate = 48000;
        uint16_t channels = 2;
        std::vector<uint8_t> codecConfig;   // AudioSpecificConfig for AAC
        uint32_t primingFrames = 0;         // encoder delay at the start (AAC priming): skipped by an edit list
    };

    bool begin(ByteSink& sink, Brand brand);
    // Returns the track id (1-based) or 0 on error. Tracks are added before the first sample.
    uint32_t addVideoTrack(const VideoTrackDesc& d);
    uint32_t addAudioTrack(const AudioTrackDesc& d);
    // dts and duration in the track timescale (audio: sample rate). ctsOffset = pts - dts. PCM data may hold
    // any whole number of frames; it is stored as one chunk of one-frame samples.
    bool writeSample(uint32_t track, std::span<const uint8_t> data, int64_t dts, uint32_t duration, bool sync,
                     int32_t ctsOffset = 0);
    bool finish();
    const std::string& error() const { return error_; }
    // Tests: force 64-bit chunk offsets (co64) for files below 4 GiB.
    void forceLargeOffsets(bool on) { forceCo64_ = on; }

private:
    struct Out {
        TrackKind kind = TrackKind::Other;
        Codec codec = Codec::Unknown;
        uint32_t timescale = 0;
        uint16_t width = 0, height = 0, channels = 0;
        int rotation = 0;
        uint32_t sampleRate = 0;
        std::vector<uint8_t> config;
        std::vector<uint32_t> sizes, durations;
        std::vector<int32_t> cts;
        std::vector<uint32_t> syncs;            // 1-based sample numbers
        std::vector<uint64_t> chunkOffsets;
        std::vector<uint32_t> chunkSamples;
        int64_t nextDts = 0;
        uint32_t mediaStart = 0;                // edit list: media time where presentation starts (priming)
        bool anyCts = false, allSync = true;
    };
    bool fail(std::string why);
    std::vector<uint8_t> buildMoov() const;
    void writeTrak(std::vector<uint8_t>& o, const Out& t, uint32_t id) const;
    void writeStsd(std::vector<uint8_t>& o, const Out& t) const;

    ByteSink* sink_ = nullptr;
    Brand brand_ = Brand::Mp4;
    std::vector<Out> tracks_;
    uint64_t mdatStart_ = 0;
    bool started_ = false, finished_ = false, forceCo64_ = false;
    std::string error_;
};

} // namespace aiverse::video
