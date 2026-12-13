#include "Pack.h"
#include "engine/core/HashPrimitives.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "third_party/monocypher/monocypher.h"
#include "engine/core/Obfuscate.h"
#include "third_party/zstd/zstd.h"

namespace aiverse::pack {

namespace {

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t rd64(const uint8_t* p) { return uint64_t(rd32(p)) | uint64_t(rd32(p + 4)) << 32; }

// 64-bit file offsets: long is 32-bit on Windows (MSVC and MinGW), so plain fseek/ftell stop at 2 GiB.
// Other 32-bit hosts (long 32-bit) remain limited to 2 GiB packs.
#ifdef _WIN32
int seekFile(std::FILE* f, int64_t off, int whence) { return _fseeki64(f, off, whence); }
int64_t tellFile(std::FILE* f) { return _ftelli64(f); }
#else
int seekFile(std::FILE* f, int64_t off, int whence) { return std::fseek(f, long(off), whence); }
int64_t tellFile(std::FILE* f) { return std::ftell(f); }
#endif

class FileSource final : public Source {
public:
    explicit FileSource(std::FILE* f) : f_(f) {
        seekFile(f_, 0, SEEK_END);
        const int64_t n = tellFile(f_);
        size_ = n > 0 ? uint64_t(n) : 0;
    }
    ~FileSource() override { std::fclose(f_); }
    uint64_t size() const override { return size_; }
    bool read(uint64_t off, void* dst, size_t n) override {
        if (off > size_ || n > size_ - off) return false;
        if (seekFile(f_, int64_t(off), SEEK_SET) != 0) return false;
        return std::fread(dst, 1, n, f_) == n;
    }

private:
    std::FILE* f_;
    uint64_t size_ = 0;
};

class MemorySource final : public Source {
public:
    explicit MemorySource(std::string b) : b_(std::move(b)) {}
    uint64_t size() const override { return b_.size(); }
    bool read(uint64_t off, void* dst, size_t n) override {
        if (off > b_.size() || n > b_.size() - off) return false;
        std::memcpy(dst, b_.data() + off, n);
        return true;
    }
    const uint8_t* mapped() const override { return reinterpret_cast<const uint8_t*>(b_.data()); }

private:
    std::string b_;
};

bool fail(std::string* err, const std::string& msg) { if (err) *err = msg; return false; }

// A zstd block decodes to at most ZSTD_BLOCKSIZE_MAX bytes and takes at least 3 bytes, so `stored`
// zstd bytes can never decode to more than this. Checked before allocating a size read from the pack.
bool zstdCanHold(uint64_t raw, uint64_t stored) { return raw / ZSTD_BLOCKSIZE_MAX <= stored / 3; }

} // namespace

std::unique_ptr<Source> openFileSource(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return nullptr;
    return std::make_unique<FileSource>(f);
}

std::unique_ptr<Source> memorySource(std::string bytes) { return std::make_unique<MemorySource>(std::move(bytes)); }

std::string normalizePath(std::string_view p) {
    std::string o;
    o.reserve(p.size());
    size_t i = 0;
    while (i <= p.size()) {
        size_t j = i;
        while (j < p.size() && p[j] != '/' && p[j] != '\\') ++j;
        std::string_view seg = p.substr(i, j - i);
        if (!seg.empty() && seg != ".") {
            if (!o.empty()) o += '/';
            o += seg;
        }
        i = j + 1;
    }
    return o;
}

uint64_t hashBytes(const void* data, size_t n) {
    return fnv1a64(static_cast<const uint8_t*>(data), n);
}

std::unique_ptr<Pack> Pack::openFile(const std::string& path, std::string* error) {
    return openFile(path, nullptr, error);
}

std::unique_ptr<Pack> Pack::openFile(const std::string& path, const Key* key, std::string* error) {
    auto src = openFileSource(path);
    if (!src) { fail(error, "cannot open " + path); return nullptr; }
    auto p = open(std::move(src), key, error);
    if (p) p->setName(path);
    else if (error) *error = path + ": " + *error;
    return p;
}

std::unique_ptr<Pack> Pack::open(std::unique_ptr<Source> src, std::string* error) {
    return open(std::move(src), nullptr, error);
}

std::unique_ptr<Pack> Pack::open(std::unique_ptr<Source> src, const Key* key, std::string* error) {
    if (!src) { fail(error, "no source"); return nullptr; }
    uint8_t h[kHeaderSize];
    if (src->size() < kHeaderSize || !src->read(0, h, kHeaderSize)) { fail(error, "file too small for a pack header"); return nullptr; }
    if (std::memcmp(h, "RPAK", 4) != 0) { fail(error, "not a .rpak file (bad magic)"); return nullptr; }
    uint32_t version = rd32(h + 4), flags = rd32(h + 8), count = rd32(h + 12);
    if (version != kPackVersion && version != kPackVersionSplit) { fail(error, "unsupported pack version " + std::to_string(version)); return nullptr; }
    uint64_t tocOff = rd64(h + 16), tocStored = rd64(h + 24), tocRaw = rd64(h + 32), tocHash = rd64(h + 40);
    const uint64_t total = src->size();
    if (tocOff > total || tocStored > total - tocOff) { fail(error, "truncated pack (TOC out of range)"); return nullptr; }
    const bool tocSealed = (flags & kFlagTocEncrypted) != 0;
    if (tocSealed && (!(flags & kFlagEncrypted) || tocStored < kPackMacSize)) { fail(error, "corrupt TOC (sealed TOC flags)"); return nullptr; }
    const uint64_t tocInner = tocSealed ? tocStored - kPackMacSize : tocStored;
    if (tocRaw < uint64_t(count) * kEntrySize || tocRaw > (uint64_t(1) << 31) || ((flags & kFlagTocZstd) && !zstdCanHold(tocRaw, tocInner))) {
        fail(error, "corrupt TOC size"); return nullptr;
    }

    std::unique_ptr<Pack> p(new Pack());
    std::string stored(size_t(tocStored), '\0');
    if (!src->read(tocOff, stored.data(), stored.size())) { fail(error, "cannot read TOC"); return nullptr; }
    if (tocSealed) {
        // Protected build with a sealed TOC: without the key even the file list stays closed.
        if (!key) { fail(error, "protected pack: the table of contents needs the build's key"); return nullptr; }
        std::string plain;
        if (!openBytes(*key, tocNonce(rd64(h + 48)), stored, plain)) {
            fail(error, "protected pack: wrong key or tampered table of contents");
            return nullptr;
        }
        wipeString(stored);
        stored = std::move(plain);
        tocStored = tocInner;
    }
    if (flags & kFlagTocZstd) {
        p->toc_.resize(size_t(tocRaw));
        size_t r = ZSTD_decompress(p->toc_.data(), p->toc_.size(), stored.data(), stored.size());
        if (ZSTD_isError(r) || r != tocRaw) { fail(error, "corrupt TOC (decompression failed)"); return nullptr; }
    } else {
        if (tocStored != tocRaw) { fail(error, "corrupt TOC size"); return nullptr; }
        p->toc_ = std::move(stored);
    }
    if (hashBytes(p->toc_.data(), p->toc_.size()) != tocHash) { fail(error, "corrupt TOC (hash mismatch)"); return nullptr; }

    const auto* t = reinterpret_cast<const uint8_t*>(p->toc_.data());
    const size_t strBase = size_t(count) * kEntrySize, strSize = p->toc_.size() - strBase;
    p->entries_.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* r = t + size_t(i) * kEntrySize;
        Entry e;
        e.offset = rd64(r); e.storedSize = rd64(r + 8); e.rawSize = rd64(r + 16); e.hash = rd64(r + 24);
        uint32_t po = rd32(r + 32);
        uint16_t pl = uint16_t(r[36] | r[37] << 8);
        e.codec = Codec(r[38]);
        e.chunk = version >= kPackVersionSplit ? r[39] : 0;
        if (po > strSize || pl > strSize - po) { fail(error, "corrupt TOC (path out of range)"); return nullptr; }
        if (e.chunk == 0 && (e.offset > total || e.storedSize > total - e.offset)) { fail(error, "truncated pack (entry data out of range)"); return nullptr; }
        if (e.codec != Codec::Stored && e.codec != Codec::Zstd) { fail(error, "unknown codec " + std::to_string(int(e.codec))); return nullptr; }
        if (flags & kFlagEncrypted) {
            // Sealed payload: on-disk storedSize = inner stored size + MAC. Validate the inner size.
            if (e.storedSize < kPackMacSize) { fail(error, "corrupt entry size"); return nullptr; }
            uint64_t inner = e.storedSize - kPackMacSize;
            if (e.codec == Codec::Stored ? inner != e.rawSize : !zstdCanHold(e.rawSize, inner)) { fail(error, "corrupt entry size"); return nullptr; }
        } else if (e.codec == Codec::Stored ? e.storedSize != e.rawSize : !zstdCanHold(e.rawSize, e.storedSize)) {
            fail(error, "corrupt entry size"); return nullptr;
        }
        e.path = std::string_view(p->toc_.data() + strBase + po, pl);
        if (!p->entries_.empty() && !(p->entries_.back().path < e.path)) { fail(error, "corrupt TOC (paths not sorted)"); return nullptr; }
        p->entries_.push_back(e);
    }
    // v2: chunk table at the end of the raw TOC.
    if (uint64_t ct = version >= kPackVersionSplit ? rd64(h + 56) : 0; ct) {
        const size_t n = p->toc_.size();
        if (ct > n || n - ct < 4) { fail(error, "corrupt chunk table"); return nullptr; }   // ct + 4 could wrap
        uint32_t cn = rd32(t + ct);
        size_t q = size_t(ct) + 4;
        for (uint32_t i = 0; i < cn; ++i) {
            if (q + 8 + 32 + 2 > n) { fail(error, "corrupt chunk table"); return nullptr; }
            ChunkInfo c;
            c.size = rd64(t + q);
            std::memcpy(c.sha256.data(), t + q + 8, 32);
            uint16_t nl = uint16_t(t[q + 40] | t[q + 41] << 8);
            q += 42;
            if (q + nl > n || nl == 0) { fail(error, "corrupt chunk table"); return nullptr; }
            c.file.assign(p->toc_.data() + q, nl);
            q += nl;
            if (c.file.find_first_of("/\\:") != std::string::npos || c.file.find("..") != std::string::npos) {
                fail(error, "corrupt chunk table (bad chunk name)"); return nullptr;
            }
            p->chunks_.push_back(std::move(c));
        }
        p->chunkSrc_.resize(cn);
    }
    for (auto& e : p->entries_) {
        if (e.chunk == 0) continue;
        if (e.chunk > p->chunks_.size()) { fail(error, "corrupt TOC (entry in unknown chunk)"); return nullptr; }
        const ChunkInfo& c = p->chunks_[e.chunk - 1u];
        if (e.offset < kChunkHeaderSize || e.offset > c.size || e.storedSize > c.size - e.offset) { fail(error, "corrupt TOC (entry outside its chunk)"); return nullptr; }
    }
    p->contentHash_ = rd64(h + 48);
    p->flags_ = flags;
    if (flags & kFlagEncrypted) {
        crypto_blake2b_ctx ctx;
        crypto_blake2b_init(&ctx, 32);
        const std::string domain = AIVERSE_OBF("aiverse-protect-toc-v1");
        crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t*>(domain.data()), domain.size());
        crypto_blake2b_update(&ctx, h, kHeaderSize);
        crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t*>(p->toc_.data()), p->toc_.size());
        crypto_blake2b_final(&ctx, p->tocDigest_.data());
    }
    if (key) {
        p->keyMask_ = randomKey();
        for (size_t i = 0; i < p->key_.size(); ++i) p->key_[i] = uint8_t((*key)[i] ^ p->keyMask_[i]);
        p->hasKey_ = true;
    }
    p->src_ = std::move(src);
    return p;
}

Pack::~Pack() { if (dctx_) ZSTD_freeDCtx(static_cast<ZSTD_DCtx*>(dctx_)); }

bool checkChunkHeader(Source& src, const ChunkInfo& info, size_t index, uint64_t contentHash, std::string* error) {
    uint8_t h[kChunkHeaderSize];
    if (src.size() != info.size) return fail(error, info.file + ": wrong size " + std::to_string(src.size()) + " (expected " + std::to_string(info.size) + ")");
    if (!src.read(0, h, sizeof h) || std::memcmp(h, "RPKC", 4) != 0) return fail(error, info.file + ": not a pack chunk");
    if (rd32(h + 4) != 1 || rd32(h + 8) != index) return fail(error, info.file + ": wrong chunk index or version");
    if (rd64(h + 16) != contentHash) return fail(error, info.file + ": belongs to another build (content hash differs)");
    return true;
}

bool Pack::chunkAttached(size_t index) const { return index >= 1 && index <= chunkSrc_.size() && chunkSrc_[index - 1] != nullptr; }

bool Pack::attachChunk(size_t index, std::unique_ptr<Source> src, std::string* error) {
    if (index < 1 || index > chunks_.size()) return fail(error, "no chunk " + std::to_string(index));
    if (!src || !checkChunkHeader(*src, chunks_[index - 1], index, contentHash_, error)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    chunkSrc_[index - 1] = std::move(src);
    return true;
}

const Entry* Pack::find(std::string_view path) const {
    auto it = std::lower_bound(entries_.begin(), entries_.end(), path, [](const Entry& e, std::string_view k) { return e.path < k; });
    return it != entries_.end() && it->path == path ? &*it : nullptr;
}

bool Pack::read(std::string_view path, std::string& out, bool verify) {
    const Entry* e = find(normalizePath(path));
    if (!e) return false;
    return read(*e, out, verify);
}

bool Pack::read(const Entry& e, std::string& out, bool verify) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto failRead = [&](const char* why) { error_ = std::string(e.path) + ": " + why; return false; };
    if (e.rawSize > (uint64_t(1) << 40)) return failRead("entry too large");
    Source* src = src_.get();
    if (e.chunk) {
        src = e.chunk <= chunkSrc_.size() ? chunkSrc_[e.chunk - 1u].get() : nullptr;
        if (!src) return failRead("not downloaded yet (pack chunk)");
    }
    std::string data(size_t(e.rawSize), '\0');
    // Plaintext window: the decrypted intermediate is wiped when this read ends, and so is `data` unless it was
    // handed to the caller.
    std::string plain;
    struct Wipe { std::string& a; std::string& b; ~Wipe() { wipeString(a); wipeString(b); } } wipe{plain, data};
    const uint8_t* m = src->mapped();
    const bool enc = (flags_ & kFlagEncrypted) != 0;
    if (enc && !hasKey_) return failRead("encrypted pack opened without a key");
    // When encrypted, the on-disk storedSize bytes are the sealed payload. Decrypt them into
    // `plain` first; the codec then applies to the decrypted inner bytes.
    const void* inner = nullptr;
    size_t innerLen = 0;
    if (enc) {
        std::string sealed(size_t(e.storedSize), '\0');
        if (m) std::memcpy(sealed.data(), m + e.offset, sealed.size());
        else if (!src->read(e.offset, sealed.data(), sealed.size())) return failRead("read error");
        auto nonce = deriveNonce(contentHash_, e.chunk, e.offset);
        Key k;
        for (size_t i = 0; i < k.size(); ++i) k[i] = uint8_t(key_[i] ^ keyMask_[i]);
        const bool opened = openBytes(k, nonce, sealed, plain);
        wipeBytes(k.data(), k.size());
        if (!opened) return failRead("cannot decrypt (wrong key or corrupt data)");
        inner = plain.data();
        innerLen = plain.size();
    }
    if (e.codec == Codec::Stored) {
        if (enc) {
            if (innerLen != e.rawSize) return failRead("corrupt data (bad plaintext size)");
            std::memcpy(data.data(), inner, data.size());
        } else if (m) std::memcpy(data.data(), m + e.offset, data.size());
        else if (!src->read(e.offset, data.data(), data.size())) return failRead("read error");
    } else {
        const void* in = nullptr;
        size_t inLen = 0;
        if (enc) { in = inner; inLen = innerLen; }
        else if (m) { in = m + e.offset; inLen = size_t(e.storedSize); }
        else {
            staging_.resize(size_t(e.storedSize));
            if (!src->read(e.offset, staging_.data(), staging_.size())) return failRead("read error");
            in = staging_.data();
            inLen = staging_.size();
        }
        if (!dctx_) dctx_ = ZSTD_createDCtx();
        size_t r = ZSTD_decompressDCtx(static_cast<ZSTD_DCtx*>(dctx_), data.data(), data.size(), in, inLen);
        if (staging_.capacity() > (size_t(4) << 20)) std::string().swap(staging_); // don't pin big buffers
        if (ZSTD_isError(r) || r != e.rawSize) return failRead("corrupt data (decompression failed)");
    }
    if ((verify || verifyAll_) && hashBytes(data.data(), data.size()) != e.hash) return failRead("corrupt data (hash mismatch)");
    out = std::move(data);
    return true;
}

bool PackSet::contains(std::string_view path) const {
    std::string n = normalizePath(path);
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) if ((*it)->find(n)) return true;
    return false;
}

PackSet::State PackSet::state(std::string_view path, Pack** pack, const Entry** entry) {
    std::string n = normalizePath(path);
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        if (const Entry* e = (*it)->find(n)) {
            if (pack) *pack = it->get();
            if (entry) *entry = e;
            return (*it)->ready(*e) ? State::Ready : State::NotDownloaded;
        }
    }
    return State::Missing;
}

bool PackSet::read(std::string_view path, std::string& out) {
    std::string n = normalizePath(path);
    for (auto it = packs_.rbegin(); it != packs_.rend(); ++it) {
        if (const Entry* e = (*it)->find(n)) return (*it)->read(*e, out);
    }
    return false;
}

} // namespace aiverse::pack
