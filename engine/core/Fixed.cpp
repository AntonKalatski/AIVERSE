#include "Fixed.h"
#include <cmath>
#include <cstdio>

namespace aiverse {

Fixed Fixed::operator/(Fixed o) const {
    if (o.raw == 0) return fromRaw(raw >= 0 ? INT64_MAX : INT64_MIN); // saturate; caller bug
    // Integer-only long division that never needs 128-bit types:
    // a/b = q + r/b  ->  (q << 16) + (r << 16) / b. Both terms truncate toward zero.
    const int64_t q = raw / o.raw;
    const int64_t r = raw % o.raw;
    return fromRaw(q * kOne + (r * kOne) / o.raw);
}

// floor(sqrt(v)). The double estimate is within a few units of the root; the integer corrections below make the
// result exact, so it is bit-identical on every platform (and to the bit-by-bit loop it replaced).
static uint64_t isqrt64(uint64_t v) {
    if (v == 0) return 0;
    uint64_t r = static_cast<uint64_t>(std::sqrt(static_cast<double>(v)));
    if (r > 0xFFFFFFFFull) r = 0xFFFFFFFFull;
    while (r * r > v) --r;
    while (r < 0xFFFFFFFFull && (r + 1) * (r + 1) <= v) ++r;
    return r;
}

Fixed fxSqrt(Fixed a) {
    if (a.raw <= 0) return Fixed{};
    const uint64_t r = static_cast<uint64_t>(a.raw);
    if (r < (uint64_t(1) << 47))
        return Fixed::fromRaw(static_cast<int64_t>(isqrt64(r << Fixed::kFracBits)));
    // Very large values: lose 8 bits of precision but stay deterministic.
    return Fixed::fromRaw(static_cast<int64_t>(isqrt64(r) << (Fixed::kFracBits / 2)));
}

Fixed Fixed::parse(const std::string& s, bool* ok) {
    size_t i = 0;
    bool neg = false, good = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; ++i; }
    int64_t ip = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        if (ip <= (INT64_MAX >> kFracBits)) ip = ip * 10 + (s[i] - '0'); // past the Fixed range: rejected below
        ++i; good = true;
    }
    int64_t frac = 0, scale = 1;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            if (scale < 1000000000) { frac = frac * 10 + (s[i] - '0'); scale *= 10; }
            ++i; good = true;
        }
    }
    if (i != s.size()) good = false; // exponents etc. are not supported in gameplay data
    if (ok) *ok = good;
    const int64_t fracRaw = (frac * kOne + scale / 2) / scale; // round to nearest
    if (ip > ((INT64_MAX - fracRaw) >> kFracBits)) { // raw would overflow int64
        if (ok) *ok = false;
        return fromRaw(neg ? -INT64_MAX : INT64_MAX);
    }
    int64_t raw = ip * kOne + fracRaw;
    return fromRaw(neg ? -raw : raw);
}

FloatReal FloatReal::parse(const std::string& s, bool* ok) {
    // Same grammar as Fixed::parse; digits accumulate in integers, one division at the end.
    size_t i = 0;
    bool neg = false, good = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; ++i; }
    double ip = 0.0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') { ip = ip * 10.0 + (s[i] - '0'); ++i; good = true; }
    int64_t frac = 0, scale = 1;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            if (scale < 1000000000000000000LL / 10) { frac = frac * 10 + (s[i] - '0'); scale *= 10; }
            ++i; good = true;
        }
    }
    if (i != s.size()) good = false;
    if (ok) *ok = good;
    const double v = ip + static_cast<double>(frac) / static_cast<double>(scale);
    return fromDouble(neg ? -v : v);
}

std::string FloatReal::toString() const {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    return buf;
}

std::string Fixed::toString() const {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.4f", toDouble());
    return buf;
}

bool moveTowards(FxVec3& from, FxVec3 to, Fixed step) {
    FxVec3 d = to - from;
    Fixed dist = d.length();
    if (dist <= step || dist.raw == 0) { from = to; return true; }
    from += d * (step / dist);
    return false;
}

} // namespace aiverse
