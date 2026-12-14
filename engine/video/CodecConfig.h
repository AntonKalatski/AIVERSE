// REEL codec configuration helpers (docs/video.md, stage V3): what the platform decoders need from an MP4 track.
//
//   avcC / hvcC (Track::codecConfig)  -> ParameterSets (SPS/PPS/VPS NAL units, NAL length size)
//   length-prefixed MP4 sample        -> Annex B byte stream (start codes), optionally with the parameter sets
//                                        in front (decoders that take in-band configuration: Media Foundation)
//   ParameterSets                     -> Annex B blobs for AMediaCodec "csd-0" / "csd-1"
//   SPS NAL                           -> coded size after cropping, profile/level, bit depth, chroma format and
//                                        (H.264) the VUI colour description, used to pick the YUV colour space
//   AAC AudioSpecificConfig           -> object type, sample rate, channels
//
// Pure C++ with bounds checks (fuzz-safe); no platform code. The platform backends live next to the platform
// code (engine/video/apple, engine/video/android, engine/video/windows, engine/video/web).
//
// GPU-TWIN: exempt — header/bitstream parsing of a few hundred bytes per stream (control and I/O), no bulk work.
#pragma once
#include "Mp4.h"   // Codec
#include "VideoColor.h"
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace aiverse::video {

using Nal = std::vector<uint8_t>;

struct ParameterSets {
    int nalLengthSize = 4;   // bytes of the big-endian length in front of each NAL unit in a sample (1, 2 or 4)
    std::vector<Nal> vps;    // HEVC only
    std::vector<Nal> sps;
    std::vector<Nal> pps;
    std::vector<Nal> sei;    // HEVC declarative SEI from hvcC (types 39/40); sent in-band after the PPS
    bool empty() const { return sps.empty() || pps.empty(); }
};

bool parseAvcC(std::span<const uint8_t> avcC, ParameterSets& out, std::string* error = nullptr);
bool parseHvcC(std::span<const uint8_t> hvcC, ParameterSets& out, std::string* error = nullptr);

// Splits a length-prefixed sample into its NAL units (payloads without the length). False on a truncated sample.
bool splitLengthPrefixed(std::span<const uint8_t> sample, int nalLengthSize, std::vector<std::span<const uint8_t>>& nals);
// Splits an Annex B stream on 3- or 4-byte start codes.
std::vector<std::span<const uint8_t>> splitAnnexB(std::span<const uint8_t> stream);

// Appends `sample` as Annex B (00 00 00 01 before every NAL unit). With `prefix`, its VPS/SPS/PPS go first.
bool appendAnnexB(std::span<const uint8_t> sample, int nalLengthSize, std::vector<uint8_t>& out,
                  const ParameterSets* prefix = nullptr);
// The parameter sets as Annex B (VPS, SPS, PPS, then hvcC SEI): all of them, or only one kind (AMediaCodec wants SPS in csd-0, PPS in csd-1 for
// H.264; HEVC takes VPS+SPS+PPS together in csd-0).
std::vector<uint8_t> annexBParameterSets(const ParameterSets& ps);
std::vector<uint8_t> annexB(const std::vector<Nal>& nals);

// Encoders (stage V4): an avcC from H.264 SPS/PPS (profile, compatibility and level copied from the first SPS,
// 4-byte NAL lengths; High-profile chroma/bit-depth fields for 4:2:0 8-bit), and an Annex B access unit as the MP4
// sample (4-byte lengths). takeParameterSets moves SPS/PPS found in `nals` into `ps` (encoders that send them in-band).
std::vector<uint8_t> makeAvcC(const ParameterSets& ps);
std::vector<uint8_t> lengthPrefixedFromAnnexB(std::span<const uint8_t> annexBStream, ParameterSets* takeParameterSets = nullptr);

// NAL unit types (first byte of the NAL header).
inline int h264NalType(std::span<const uint8_t> nal) { return nal.empty() ? -1 : nal[0] & 0x1f; }
inline int hevcNalType(std::span<const uint8_t> nal) { return nal.empty() ? -1 : (nal[0] >> 1) & 0x3f; }
// True when the sample holds an IDR / IRAP picture.
bool isKeyframeSample(std::span<const uint8_t> sample, int nalLengthSize, bool hevc);

struct SpsInfo {
    int width = 0, height = 0;          // displayed size (after the cropping / conformance window)
    int codedWidth = 0, codedHeight = 0;
    int profile = 0, level = 0;
    int chromaFormat = 1;               // 0 mono, 1 4:2:0, 2 4:2:2, 3 4:4:4
    int bitDepth = 8;
    bool colourDescription = false;     // VUI colour description present (H.264)
    bool fullRange = false;
    int primaries = 2, transfer = 2, matrix = 2;   // ITU-T H.273 codes; 2 = unspecified
};
bool parseH264Sps(std::span<const uint8_t> nal, SpsInfo& out);
bool parseHevcSps(std::span<const uint8_t> nal, SpsInfo& out);
// Removes emulation prevention bytes (00 00 03 -> 00 00) from a NAL payload.
std::vector<uint8_t> unescapeRbsp(std::span<const uint8_t> nal);

// YUV colour space for a stream: VUI matrix 1 -> BT.709, 5/6 -> BT.601; unspecified -> BT.709 for HD (height
// above 576), BT.601 otherwise (the usual player convention).
YuvColorSpace colorSpaceFor(const SpsInfo& sps);

struct AacConfig {
    int objectType = 0;     // 2 = AAC-LC, 5 = SBR (HE-AAC), 29 = PS
    int sampleRate = 0;
    int channels = 0;
};
bool parseAudioSpecificConfig(std::span<const uint8_t> asc, AacConfig& out);
// A two-byte AudioSpecificConfig (AAC-LC) for the encoder side and tests.
std::vector<uint8_t> makeAudioSpecificConfig(int objectType, int sampleRate, int channels);
// RFC 6381 codec string for WebCodecs / MediaSource from an avcC ("avc1.64001f") or hvcC ("hvc1.1.6.L93.B0");
// empty when the record is too short.
std::string codecString(Codec codec, std::span<const uint8_t> config);

// MPEG-4 ES descriptor (tags 03/04/05, as in an esds box without its version/flags) around an AudioSpecificConfig:
// the AAC magic cookie AudioToolbox expects (kAudioConverterDecompressionMagicCookie).
std::vector<uint8_t> esdsDescriptor(std::span<const uint8_t> audioSpecificConfig);

} // namespace aiverse::video
