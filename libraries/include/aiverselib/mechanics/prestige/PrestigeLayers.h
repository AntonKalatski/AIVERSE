// Layered prestige graph for incremental games of any game (prestige-layers package).
//
// Layers are ordered: layer 0 is the ordinary run, every later layer is a prestige tier (prestige,
// ascension, transcendence...). Each layer holds named BigFloat values (currencies, upgrade levels,
// lifetime totals) and a reset counter. Prestiging layer L:
//   1. reads its source value (a value of a lower layer), requires it to reach the threshold,
//   2. computes the gain: floor(scale * (source/threshold)^(1/root))  or
//                         floor(scale * (log10(source/threshold) + 1)),
//   3. resets every layer L lists in `resets` (each must be lower than L): its values and reset
//      counter are dropped, except what a keep rule preserves (a whole layer, one value, or the
//      counter "@resets"), optionally only once L has been reset `after` times,
//   4. adds the gain to L's currency and increments L's counter.
// Everything is atomic (a failed prestige leaves the state untouched), uses only integer BigFloat
// arithmetic and ordered containers: identical results on every platform, safe in ECS ticks.
// Save through mechanics/prestige/Persistence.h into NativeState.
#pragma once
#include <aiverselib/strategy/BigNumber.h>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace aiverse::lib::mechanics {
using strategy::BigFloat;

enum class PrestigeGain : uint8_t { Root, Log10 };

struct PrestigeKeep {
    std::string layer;          // a layer this layer resets
    std::string value = "*";    // "*" keeps the whole layer, "@resets" keeps its counter, else one value
    uint64_t after = 0;         // only once this layer's counter (after the reset) reaches this
};

struct PrestigeLayerDef {
    std::string id;
    std::string currency;       // value of this layer that receives the gain
    std::string sourceLayer;    // lower layer whose value drives the gain (empty for layer 0)
    std::string sourceValue;
    BigFloat threshold{1};      // minimum source to prestige (> 0)
    PrestigeGain gain = PrestigeGain::Root;
    uint32_t root = 2;          // Root gain: n-th root (1..64)
    BigFloat scale{1};          // gain multiplier (> 0)
    std::vector<std::string> resets;
    std::vector<PrestigeKeep> keep;
};

struct PrestigeLayerState {
    uint64_t resets = 0;
    std::map<std::string, BigFloat> values;
    bool operator==(const PrestigeLayerState&) const = default;
};

struct PrestigeState {
    std::vector<PrestigeLayerState> layers;
    bool operator==(const PrestigeState&) const = default;
};

struct PrestigeResult {
    bool ok = false;
    BigFloat gained;
    std::string error;
    std::vector<std::string> dropped;   // layers whose values were cleared (fully or partly)
};

class PrestigeGraph {
public:
    static constexpr size_t maxLayers = 32, maxValues = 256, maxName = 64;

    // Validates the definition; on failure returns nullopt and writes the reason.
    static std::optional<PrestigeGraph> make(std::vector<PrestigeLayerDef> layers, std::string* error = nullptr) {
        auto fail = [&](const std::string& why) -> std::optional<PrestigeGraph> { if(error) *error = why; return std::nullopt; };
        if(layers.empty() || layers.size() > maxLayers) return fail("prestige: 1.." + std::to_string(maxLayers) + " layers");
        PrestigeGraph g; g.layers_ = std::move(layers);
        for(size_t i = 0; i < g.layers_.size(); ++i) {
            const auto& d = g.layers_[i];
            if(!name(d.id)) return fail("prestige: bad layer id at " + std::to_string(i));
            if(g.index_.count(d.id)) return fail("prestige: duplicate layer " + d.id);
            g.index_[d.id] = i;
            if(!d.currency.empty() && !name(d.currency)) return fail(d.id + ": bad currency name");
            if(i == 0) {
                if(!d.sourceLayer.empty() || !d.resets.empty() || !d.keep.empty()) return fail(d.id + ": layer 0 is the run and cannot prestige");
                continue;
            }
            if(d.currency.empty()) return fail(d.id + ": currency required");
            auto source = g.index_.find(d.sourceLayer);
            if(source == g.index_.end() || source->second >= i) return fail(d.id + ": source layer must be a lower layer");
            if(!name(d.sourceValue)) return fail(d.id + ": source value required");
            if(d.threshold.zero() || d.threshold.negative()) return fail(d.id + ": threshold must be positive");
            if(d.scale.zero() || d.scale.negative()) return fail(d.id + ": scale must be positive");
            if(d.gain == PrestigeGain::Root && (d.root < 1 || d.root > 64)) return fail(d.id + ": root 1..64");
            if(d.gain != PrestigeGain::Root && d.gain != PrestigeGain::Log10) return fail(d.id + ": unknown gain");
            std::set<std::string> resets;
            for(const auto& r : d.resets) {
                auto t = g.index_.find(r);
                if(t == g.index_.end() || t->second >= i) return fail(d.id + ": resets only lower layers (" + r + ")");
                if(!resets.insert(r).second) return fail(d.id + ": duplicate reset " + r);
            }
            for(const auto& k : d.keep) {
                if(!resets.count(k.layer)) return fail(d.id + ": keep names a layer it does not reset (" + k.layer + ")");
                if(k.value != "*" && k.value != "@resets" && !name(k.value)) return fail(d.id + ": bad keep value");
            }
        }
        return g;
    }

    const std::vector<PrestigeLayerDef>& layers() const { return layers_; }
    std::optional<size_t> find(const std::string& id) const { auto it = index_.find(id); if(it == index_.end()) return std::nullopt; return it->second; }
    PrestigeState initial() const { PrestigeState s; s.layers.resize(layers_.size()); return s; }
    bool valid(const PrestigeState& s) const {
        if(s.layers.size() != layers_.size()) return false;
        for(const auto& l : s.layers) {
            if(l.values.size() > maxValues) return false;
            for(const auto& [k, v] : l.values) { (void)v; if(!name(k)) return false; }
        }
        return true;
    }

    BigFloat value(const PrestigeState& s, const std::string& layer, const std::string& key) const {
        auto i = find(layer); if(!i || *i >= s.layers.size()) return {};
        auto it = s.layers[*i].values.find(key);
        return it == s.layers[*i].values.end() ? BigFloat{} : it->second;
    }
    // Adds (or subtracts with a negative amount) to a value; fails on unknown layer, overflow,
    // a negative result or too many values. The state is unchanged on failure.
    bool add(PrestigeState& s, const std::string& layer, const std::string& key, const BigFloat& amount) const {
        auto i = find(layer);
        if(!i || !valid(s) || !name(key)) return false;
        auto& values = s.layers[*i].values;
        auto it = values.find(key);
        BigFloat current = it == values.end() ? BigFloat{} : it->second;
        auto next = current.plus(amount);
        if(!next || next->negative()) return false;
        if(it == values.end() && values.size() >= maxValues) return false;
        values[key] = *next;
        return true;
    }
    bool set(PrestigeState& s, const std::string& layer, const std::string& key, const BigFloat& v) const {
        auto i = find(layer);
        if(!i || !valid(s) || !name(key) || v.negative()) return false;
        auto& values = s.layers[*i].values;
        if(!values.count(key) && values.size() >= maxValues) return false;
        values[key] = v;
        return true;
    }

    // Gain a prestige of `layer` would give now; nullopt below the threshold or for layer 0.
    std::optional<BigFloat> pending(const PrestigeState& s, const std::string& layer) const {
        auto i = find(layer);
        if(!i || !*i || !valid(s)) return std::nullopt;
        const auto& d = layers_[*i];
        BigFloat source = value(s, d.sourceLayer, d.sourceValue);
        if(source.compare(d.threshold) < 0) return std::nullopt;
        auto ratio = source.dividedBy(d.threshold); if(!ratio) return std::nullopt;
        std::optional<BigFloat> base;
        if(d.gain == PrestigeGain::Root) base = ratio->root(d.root);
        else if(auto log = ratio->log10()) base = log->plus(BigFloat{1});
        if(!base) return std::nullopt;
        auto gain = base->times(d.scale); if(!gain) return std::nullopt;
        return gain->floor();
    }

    // Performs the prestige atomically. A gain of zero is refused (nothing to collect).
    PrestigeResult prestige(PrestigeState& s, const std::string& layer) const {
        PrestigeResult r;
        auto i = find(layer);
        if(!i) { r.error = "unknown layer"; return r; }
        if(!*i) { r.error = "layer 0 cannot prestige"; return r; }
        if(!valid(s)) { r.error = "state does not match the graph"; return r; }
        auto gain = pending(s, layer);
        if(!gain) { r.error = "below threshold"; return r; }
        if(gain->zero()) { r.error = "no gain"; return r; }
        const auto& d = layers_[*i];
        PrestigeState next = s;
        const uint64_t count = s.layers[*i].resets + 1;
        for(const auto& target : d.resets) {
            size_t t = index_.at(target);
            bool whole = false, counter = false; std::set<std::string> keepValues;
            for(const auto& k : d.keep) {
                if(k.layer != target || count < k.after) continue;
                if(k.value == "*") whole = true;
                else if(k.value == "@resets") counter = true;
                else keepValues.insert(k.value);
            }
            if(whole) continue;
            auto& ls = next.layers[t];
            for(auto it = ls.values.begin(); it != ls.values.end();) it = keepValues.count(it->first) ? std::next(it) : ls.values.erase(it);
            if(!counter) ls.resets = 0;
            r.dropped.push_back(target);
        }
        auto& own = next.layers[*i];
        BigFloat current = own.values.count(d.currency) ? own.values[d.currency] : BigFloat{};
        auto total = current.plus(*gain);
        if(!total) { r.error = "currency overflow"; r.dropped.clear(); return r; }
        if(!own.values.count(d.currency) && own.values.size() >= maxValues) { r.error = "too many values"; r.dropped.clear(); return r; }
        own.values[d.currency] = *total;
        own.resets = count;
        s = std::move(next);
        r.ok = true; r.gained = *gain;
        return r;
    }

private:
    static bool name(const std::string& s) {
        if(s.empty() || s.size() > maxName || s[0] == '@') return false;
        for(char c : s) if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
        return true;
    }
    std::vector<PrestigeLayerDef> layers_;
    std::map<std::string, size_t> index_;
};
} // namespace aiverse::lib::mechanics
