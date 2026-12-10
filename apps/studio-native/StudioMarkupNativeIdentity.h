#pragma once
// Local native MARKUP identity. Never accept scope from the WebView.
#include "engine/livepatch/LivePatchSession.h"
#include "engine/pack/Sha256.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <random>

namespace aiverse::studio {
inline bool markupNonzeroHex(std::string_view value,std::size_t n) noexcept {
    return livepatch::hexId(value,n)&&value.find_first_not_of('0')!=std::string_view::npos;
}
inline std::optional<std::string> markupProjectHash(const std::filesystem::path& project) {
    // Exact-byte SHA-256, as in tools/agent_bridge/run_bridge.py.
    try {
        constexpr std::uintmax_t limit=16u*1024u*1024u;
        const auto path=project/"game.json";
        std::error_code ec;
        if(!std::filesystem::is_regular_file(path,ec)||ec)return {};
        const auto size=std::filesystem::file_size(path,ec);
        if(ec||size==0||size>limit)return {};
        std::ifstream in(path,std::ios::binary);
        if(!in)return {};
        pack::Sha256 hash;
        std::array<char,4096> buffer{};
        std::uintmax_t total=0;
        while(in) {
            in.read(buffer.data(),static_cast<std::streamsize>(buffer.size()));
            const auto count=in.gcount();
            if(count>0) {
                total+=static_cast<std::uintmax_t>(count);
                if(total>size)return {};
                hash.update(buffer.data(),static_cast<std::size_t>(count));
            }
        }
        if(!in.eof()||in.bad()||total!=size)return {};
        const auto digest=hash.finish();
        return pack::toHex(digest.data(),digest.size());
    }catch(...){return {};}
}
inline std::optional<std::string> markupSessionNonce() {
    // Refuse standard library implementations reporting no entropy.
    try {
        std::random_device random;
        if(!(random.entropy()>0))return {};
        std::uniform_int_distribution<unsigned int> byte(0,255);
        std::array<std::uint8_t,16> bytes{};
        for(auto& b:bytes)b=static_cast<std::uint8_t>(byte(random));
        auto nonce=pack::toHex(bytes.data(),bytes.size());
        if(!markupNonzeroHex(nonce,32))return {};
        return nonce;
    }catch(...){return {};}
}
inline std::optional<livepatch::Scope> markupNativeScope(std::string_view build,
    std::string_view launchHash,std::string_view currentHash,std::string_view nonce,
    std::uint64_t epoch) {
    if(!markupNonzeroHex(build,40)||!markupNonzeroHex(launchHash,64)||
       launchHash!=currentHash||!markupNonzeroHex(nonce,32)||!epoch)return {};
    return livepatch::Scope{std::string(build),std::string(launchHash),std::string(nonce),epoch};
}
} // namespace aiverse::studio
