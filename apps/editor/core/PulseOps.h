#pragma once
#include "Workspace.h"
#include "ShellCommand.h"
#include <charconv>
#include <filesystem>
#include <stdexcept>

namespace aiverse::editor {

// Read-only offline queries. Only the server operator can select the files via
// environment. The RPC supplies integers, never a path, executable or command.
inline void registerPulseOps(Workspace& ws, std::string (*quote)(const std::string&)) {
    const auto add = [&](const char* name, const char* view, const char* description) {
        const bool detail = std::string_view(view) == "frame";
        auto schema = Json::parse(R"({"type":"object","properties":{
            "fps":{"type":"integer","minimum":1,"maximum":1000},
            "cellSize":{"type":"integer","minimum":1,"maximum":100000},
            "limit":{"type":"integer","minimum":1,"maximum":20}
        },"additionalProperties":false})");
        const bool standalone = std::string_view(view) == "experiment" || std::string_view(view) == "survey" ||
                                std::string_view(view) == "reproduction";
        if (standalone) schema.set("properties", Json::object());
        if (detail) {
            schema.member("properties").set("frame", Json::parse(R"({"type":"integer","minimum":0})"));
            schema.set("required", Json::parse(R"(["frame"])"));
        }
        ws.registerOp({name, description, std::move(schema), [&ws, view, detail, standalone, quote](const Json& p) {
            if (!p.isObject()) throw std::runtime_error("Expected PULSE query object");
            for (const auto& pair : p.members())
                if (standalone || (pair.first != "fps" && pair.first != "cellSize" && pair.first != "limit" &&
                    !(detail && pair.first == "frame"))) throw std::runtime_error("Unknown PULSE parameter");
            auto integer = [&](const char* key, uint64_t fallback, uint64_t low, uint64_t high) {
                if (!p.has(key)) return std::to_string(fallback);
                const auto& literal = p[key].numberLiteral();
                uint64_t value = 0;
                const auto end = literal.data() + literal.size();
                const auto parsed = std::from_chars(literal.data(), end, value);
                if (!p[key].isNumber() || parsed.ec != std::errc{} || parsed.ptr != end || value < low || value > high)
                    throw std::runtime_error("Invalid PULSE integer");
                return std::to_string(value);
            };
            if (detail && !p.has("frame")) throw std::runtime_error("Missing PULSE frame id");
            if (std::string_view(view) == "survey" && !std::getenv("AIVERSE_PULSE_SURVEY"))
                throw std::runtime_error("Set AIVERSE_PULSE_SURVEY on the server");
            if (std::string_view(view) == "experiment" && !std::getenv("AIVERSE_PULSE_EXPERIMENT"))
                throw std::runtime_error("Set AIVERSE_PULSE_EXPERIMENT on the server");
            if (std::string_view(view) == "reproduction" && !std::getenv("AIVERSE_PULSE_REPRODUCTION"))
                throw std::runtime_error("Set AIVERSE_PULSE_REPRODUCTION on the server");
            if (!standalone && !std::getenv("AIVERSE_PULSE_CAPTURE")) throw std::runtime_error("Set AIVERSE_PULSE_CAPTURE on the server");
            if (std::string_view(view) == "compare" && !std::getenv("AIVERSE_PULSE_BASELINE"))
                throw std::runtime_error("Set AIVERSE_PULSE_BASELINE on the server");
            if (ws.engineDir.empty()) throw std::runtime_error("Missing engine root");
            namespace fs = std::filesystem;
            std::error_code ec;
            const auto script = fs::absolute(fs::path(ws.engineDir) / "tools/pulse/query.py", ec);
            if (ec || !fs::is_regular_file(script, ec)) throw std::runtime_error("PULSE analyzer unavailable");
            const auto arg = [quote](const std::string& text) {
                if (text.find_first_of("\r\n") != std::string::npos) throw std::runtime_error("Invalid tool path");
#if defined(_WIN32)
                if (text.find_first_of("\"%!^&|<>") != std::string::npos) throw std::runtime_error("Invalid tool path");
#endif
                return quote(text);
            };
#if defined(_WIN32)
            const char* python = "python";
#else
            const char* python = "python3";
#endif
            const char* overridePython = std::getenv("AIVERSE_PYTHON");
            std::string cmd = arg(overridePython && *overridePython ? overridePython : python) +
                " -I -B " + arg(script.string()) + " " + view + " " + integer("fps", 60, 1, 1000) +
                " " + integer("cellSize", 16, 1, 100000) + " " + integer("limit", 5, 1, 20);
            if (detail) cmd += " " + integer("frame", 0, 0, UINT64_MAX);
#if defined(_WIN32)
            cmd = "\"" + cmd + "\"";
#endif
            auto* pipe = shellOpen(cmd);
            if (!pipe) throw std::runtime_error("PULSE analyzer unavailable");
            std::string out;
            constexpr size_t maxBytes = 256 * 1024;
            char buf[4096];
            while (const size_t n = std::fread(buf, 1, sizeof buf, pipe))
                if (out.size() <= maxBytes) out.append(buf, n);
            if (shellClose(pipe) != 0 || out.empty() || out.size() > maxBytes)
                throw std::runtime_error("PULSE query failed. Check Python, capture, limits and requested frame");
            auto report = Json::parse(out);
            if (report.getInt("schema") != 1 || report.getStr("view") != view || !report["summary"].isObject())
                throw std::runtime_error("Invalid PULSE report");
            return report;
        }});
    };
    add("pulse_summary", "summary", "Summarize the selected local PULSE capture, coverage and worst frame. Defaults: 60 fps, cellSize 16, limit 5.");
    add("pulse_hotspots", "hotspots", "Rank captured camera cells and 45 degree yaw sectors by excess frame time.");
    add("pulse_situations", "situations", "Rank event associations and observed combinations. Correlation alone does not establish a cause.");
    add("pulse_frame", "frame", "Inspect a measured PULSE frame by id, with CPU scopes and available tagged GPU results.");
    add("pulse_reproduction_report", "reproduction", "Check four observed PULSE runs for a reproduced stall or a change between builds. Read-only snapshot.");
    add("pulse_survey_report", "survey", "Read the local operator-selected flight survey by row. Reports no local paths and never launches a game.");
    add("pulse_experiment_report", "experiment", "Read the operator-selected PULSE ABBA report, paired deltas and repeat variation. Never launches a game.");
    add("pulse_compare", "compare", "Compare the selected local PULSE capture with the server-selected baseline, including observed mix drift.");
}
} // namespace aiverse::editor
