#pragma once
#include <cstdint>
#include <optional>
#include <utility>

namespace aiverse::physics {
// Derived cache invalidation; serial is supplied by the existing host.
// A failure removes this adapter's leases and prevents the physics callback.
// No promise to roll back the host simulation tick or unrelated physics bodies.
class StaticBoxRestoreBarrier {
public:
    template<class Bindings> void invalidate(Bindings& bindings) {
        bindings.beforeWorldReset();serial_.reset();
    }
    template<class Bindings,class ResolveToken,class ResolveAsset>
    bool sync(std::uint64_t serial,Bindings& bindings,ResolveToken&& token,ResolveAsset&& asset) {
        if(!serial_||*serial_!=serial) {
            invalidate(bindings);serial_=serial;
        }
        try {
            const auto result=bindings.sync(std::forward<ResolveToken>(token),std::forward<ResolveAsset>(asset));
            if(result.inputValid&&result.failed==0)return true;
        } catch(...) {
            invalidate(bindings);throw;
        }
        invalidate(bindings);return false;
    }
private:
    std::optional<std::uint64_t> serial_;
};
} // namespace aiverse::physics
