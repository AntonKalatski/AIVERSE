#pragma once
#include "engine/core/TimeSeries.h"
#include "engine/data/Json.h"
#include <set>

namespace aiverse::editor {

// A shared event timeline preserves every source timestamp. An intermediate
// missing event prevents plotting a line across a long unobserved interval.
inline Json timeSeriesPreview(const Json& params) {
    series::Recording recording;
    if (params.members().size() != 1 || !params["recording"].isString())
        throw std::runtime_error("Expected one AITS1 recording");
    auto input = params.getStr("recording");
    if (input.size() > 65536 || !recording.restore(input))
        throw std::runtime_error("Invalid AITS1 recording or input exceeds 64 KiB");
    std::set<int64_t> times;
    for (const auto& c : recording.channels()) {
        for (size_t i = 0; i < c.samples.size(); ++i) {
            const auto t = c.samples[i].timeUs;
            times.insert(t);
            if (i && t - c.samples[i-1].timeUs > c.maxGapUs)
                times.insert(c.samples[i-1].timeUs + 1);
        }
    }
    if (times.empty() || times.size() > 2048 || times.size() * recording.channels().size() > 8192)
        throw std::runtime_error("Preview needs 1–2048 time points and at most 8192 channel readings");
    Json out = Json::object(), timeline = Json::array(), channels = Json::array();
    for (auto t : times) timeline.push(Json::number(t));
    for (const auto& c : recording.channels()) {
        Json row = Json::object(), readings = Json::array();
        row.set("id", Json::string(c.id));
        row.set("source", Json::string(c.source));
        row.set("unit", Json::string(std::string(units::symbol(c.unit))));
        for (auto t : times) {
            auto reading = c.at(t);
            if (reading.quality == series::Quality::Missing) readings.push(Json{});
            else {
                Json item = Json::object();
                item.set("raw", Json::string(std::to_string(reading.exact)));
                item.set("recorded", Json::fromBool(reading.quality == series::Quality::Recorded));
                readings.push(std::move(item));
            }
        }
        row.set("readings", std::move(readings));
        channels.push(std::move(row));
    }
    out.set("timeUs", std::move(timeline));
    out.set("channels", std::move(channels));
    out.set("recording", Json::string(recording.encode()));
    return out;
}
} // namespace aiverse::editor
