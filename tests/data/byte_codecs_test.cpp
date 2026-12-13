// The engine's one copy of CRC-32, Adler-32, PNG writer, base64 and SHA-256 (engine/data). Standard vectors, plus
// goldens recorded from the per-file copies these replaced (render/CameraPng.h and buildings/BuildingPngEncoder.h
// wrote byte-identical PNGs; meta, grpc, net and glTF base64 behaviours), so the move stays bit for bit.
#include "engine/data/Base64.h"
#include "engine/data/Checksums.h"
#include "engine/data/PngWriter.h"
#include "engine/data/Sha256.h"
#include <cstdio>
#include <string>

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace aiverse;

static uint64_t fnv(const std::vector<uint8_t>& v) {
    uint64_t h = 14695981039346656037ull;
    for (uint8_t c : v) { h ^= c; h *= 1099511628211ull; }
    return h;
}

static std::string hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}

int main() {
    // CRC-32 / Adler-32 check values.
    CHECK(data::crc32(std::string_view("123456789")) == 0xcbf43926u);
    CHECK(data::crc32(std::string_view("")) == 0u);
    const std::string wiki = "Wikipedia";
    CHECK(data::adler32(reinterpret_cast<const uint8_t*>(wiki.data()), wiki.size()) == 0x11e60398u);
    {
        const std::string a = "1234", b = "56789";
        uint32_t c = data::crc32Begin();
        c = data::crc32Update(c, reinterpret_cast<const uint8_t*>(a.data()), a.size());
        c = data::crc32Update(c, reinterpret_cast<const uint8_t*>(b.data()), b.size());
        CHECK(data::crc32End(c) == 0xcbf43926u);
    }

    // PNG: goldens (size, FNV-1a 64 of the file) recorded from the replaced encoders.
    struct Gold { uint32_t w, h; size_t size; uint64_t fnv; };
    for (const Gold g : {Gold{1, 2, 78, 0x9adcd604576e5014ull}, Gold{3, 2, 94, 0xf07d3c570030f41bull},
                         Gold{200, 400, 320488, 0xec02fc484ec58c47ull}}) {
        std::vector<uint8_t> rgba(size_t(g.w) * g.h * 4);
        for (size_t i = 0; i < rgba.size(); ++i) rgba[i] = uint8_t(i * 37 + 11);
        const auto png = data::pngEncodeRgba8Stored(g.w, g.h, rgba);
        CHECK(png.size() == g.size);
        CHECK(fnv(png) == g.fnv);
    }

    // base64 (RFC 4648 vectors), encoder variants of meta::enc::base64.
    const char* plain[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
    const char* coded[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};
    for (int i = 0; i < 7; ++i) {
        CHECK(data::base64Encode(plain[i]) == coded[i]);
        std::string out;
        CHECK(data::base64DecodeLenient(coded[i], out) && out == plain[i]);
        const auto strict = data::base64DecodeStrict(coded[i]);
        CHECK(strict && std::string(strict->begin(), strict->end()) == plain[i]);
    }
    const uint8_t bin[] = {0xfb, 0xff};
    CHECK(data::base64Encode(bin, 2) == "+/8=");
    CHECK(data::base64Encode(bin, 2, true, false) == "-_8");
    {
        std::string out;
        CHECK(data::base64DecodeLenient("-_8", out) && out == "\xfb\xff");
        CHECK(!data::base64DecodeLenient("Zm 9v", out));                       // grpc: whitespace fails
        CHECK(data::base64DecodeLenient("Zm 9v\r\n", out, true) && out == "foo");   // glTF data URIs skip it
        CHECK(data::base64DecodeLenient("Zg==garbage!", out) && out == "f");    // lenient stops at '='
        CHECK(!data::base64DecodeStrict("Zg==Zg"));                             // strict: data after padding
        CHECK(!data::base64DecodeStrict("Zg==="));
        CHECK(!data::base64DecodeStrict("Z"));                                  // partial sextet
        CHECK(!data::base64DecodeStrict("Zm9v!"));
    }

    // SHA-256 (FIPS 180-4 vectors), incremental equals one-shot.
    {
        const auto e = data::sha256("", 0);
        CHECK(hex(e.data(), 32) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        const auto a = data::sha256("abc", 3);
        CHECK(hex(a.data(), 32) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        const std::string m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        data::Sha256 s;
        s.update(m.data(), 10); s.update(m.data() + 10, m.size() - 10);
        const auto d = s.finish();
        CHECK(hex(d.data(), 32) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    }

    if (failures) { std::printf("byte_codecs: %d failure(s)\n", failures); return 1; }
    std::printf("byte_codecs: ok\n");
    return 0;
}
