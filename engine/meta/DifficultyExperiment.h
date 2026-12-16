#pragma once
#include "Meta.h"
#include "engine/core/HashPrimitives.h"

namespace aiverse::meta {

// Server-only routing of a reviewed game.json plan. Keep player keys on the host.
// An empty arm means no assignment or telemetry (including ranked play).
inline std::string difficultyArm(const Json& curve, const std::string& player, bool ranked) {
    if (ranked || player.empty() || !curve["presets"].isArray() || !curve["presets"].size()) return {};
    if (!curve.has("experiment")) return "A";
    const auto& test = curve["experiment"];
    const auto id = test.getStr("id");
    const auto b = test.getInt("percentB");
    if (id.empty() || b < 1 || b > 99 || !test["variant"]["presets"].isArray() ||
        test["variant"]["presets"].size() != curve["presets"].size()) return {};
    return cohort(player, id, {uint32_t(100-b), uint32_t(b)}) == 1 ? "B" : "A";
}

// One instance per experiment, arm, level and reporting window. Supply
// deduplicated terminal outcomes from the host's authoritative event stream.
class DifficultyAttempts {
  public:
    bool record(uint32_t attempt, bool lost) {
        if (attempt != 1 || players_ == INT32_MAX) return false;
        ++players_;
        if (lost) ++losses_;
        return true;
    }
    Json row(int level, const std::string& arm) const {
        if (players_ == 0 || level < 1 || level > 1024 || (arm != "A" && arm != "B")) return {};
        auto out = Json::object();
        out.set("arm", Json::string(arm));
        out.set("level", Json::number(int64_t(level)));
        out.set("players", Json::number(int64_t(players_)));
        out.set("firstLosses", Json::number(int64_t(losses_)));
        return out;
    }
  private:
    int32_t players_ = 0, losses_ = 0;
};

// Single-owner server window for a deployed game.json. Recreate when the plan
// changes. The host deduplicates terminal events and publishes one whole snapshot.
class DifficultyWindow {
  public:
    explicit DifficultyWindow(const Json& manifest)
        : game_(manifest.getStr("id")), curve_(manifest["difficultyCurve"]),
          signature_(std::to_string(fnv1a64(curve_.dump(-1)))) {}

    bool record(const std::string& player, bool ranked, int level, uint32_t attempt, bool lost) {
        if (game_.empty() || level < 1 || level > 1024 || size_t(level) > curve_["presets"].size()
            || attempt != 1 || ranked) return false;
        const auto arm = difficultyArm(curve_, player, ranked);
        if (arm.empty()) return false;
        return samples_[{level, arm}].record(attempt, lost);
    }

    Json snapshot(int64_t capturedAt) const {
        if (capturedAt <= 0 || samples_.empty()) return {};
        Json rows = Json::array();
        for (const auto& [key, attempts] : samples_)
            rows.push(attempts.row(key.first, key.second));
        Json report = Json::object();
        report.set("schema", Json::number(int64_t(1)));
        report.set("gameId", Json::string(game_));
        report.set("plan", Json::string(signature_));
        report.set("experimentId", Json::string(curve_["experiment"].getStr("id")));
        report.set("capturedAt", Json::number(capturedAt));
        report.set("rows", std::move(rows));
        return report;
    }
  private:
    std::string game_;
    Json curve_;
    std::string signature_;
    std::map<std::pair<int, std::string>, DifficultyAttempts> samples_;
};

} // namespace aiverse::meta
