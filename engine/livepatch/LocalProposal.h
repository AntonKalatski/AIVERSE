#pragma once
// Trusted local UI authoring only. This is not a remote signature verifier.
// Never construct a proposal from an externally supplied envelope or approval flag.
#include "LivePatchSession.h"
#include "engine/pack/Sha256.h"
#include <random>
#include <vector>

namespace aiverse::livepatch {
struct LocalProposal {
    Envelope envelope;
    std::vector<std::uint8_t> payload;
    std::string summary;
};
class LocalVerifier final:public Verifier {
public:
    explicit LocalVerifier(const LocalProposal& proposal):proposal_(proposal){}
    bool verify(const Envelope& e,std::span<const std::uint8_t> bytes) noexcept override {
        try {
            const auto& x=proposal_.envelope;
            if(!(e.scope==x.scope&&e.patchId==x.patchId&&e.payloadSha256==x.payloadSha256&&
                 e.baseRevision==x.baseRevision&&e.tick==x.tick&&e.kind==x.kind&&e.target==x.target))return false;
            if(bytes.size()!=proposal_.payload.size()||
               !std::equal(bytes.begin(),bytes.end(),proposal_.payload.begin()))return false;
            const auto digest=pack::sha256(bytes.data(),bytes.size());
            return pack::toHex(digest.data(),digest.size())==e.payloadSha256;
        }catch(...){return false;}
    }
private:
    const LocalProposal& proposal_;
};
inline std::optional<LocalProposal> createLocalProposal(const Scope& scope,std::uint64_t revision,
        std::uint64_t tick,Kind kind,std::string target,std::string_view payload,std::string summary={}) {
    if(!scope.valid()||!validKind(kind)||!logicalTarget(target)||payload.empty()||
       payload.size()>Session::MaxPayload)return {};
    try {
        std::array<std::uint8_t,16> id{};
        std::random_device random;
        for(auto& byte:id)byte=std::uint8_t(random());
        const auto digest=pack::sha256(payload.data(),payload.size());
        LocalProposal p;
        p.envelope={scope,pack::toHex(id.data(),id.size()),pack::toHex(digest.data(),digest.size()),
                    revision,tick,kind,std::move(target)};
        p.payload.assign(payload.begin(),payload.end());
        p.summary=std::move(summary);
        if(!validEnvelope(p.envelope))return {};
        return p;
    }catch(...){return {};}
}
} // namespace aiverse::livepatch
