#pragma once
// Agent (MCP) calls of operations that UI plugins implement in JS (Studio plugins P5). The agent link cannot wait
// on the UI thread, so a call becomes a ticket: the host sends it to every Studio page, the first page that claims it
// runs the plugin's handler and replies, and the session answers the agent then. Unanswered tickets expire.
#include "engine/data/Json.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace aiverse::studio {

class StudioPluginOpCalls {
public:
    struct Call { int client = 0; Json id; std::string plugin, name; double deadline = 0; bool claimed = false; };
    static constexpr size_t kMaxPending = 16;
    static constexpr double kTimeoutSeconds = 60;

    static double now() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    size_t size() const { return calls_.size(); }
    bool full() const { return calls_.size() >= kMaxPending; }

    // Returns the ticket for a new call.
    std::string begin(int client, Json id, std::string plugin, std::string name, double at = now()) {
        std::string ticket;
        do ticket = token(); while (calls_.count(ticket));
        calls_[ticket] = Call{client, std::move(id), std::move(plugin), std::move(name), at + kTimeoutSeconds, false};
        return ticket;
    }
    // Only the first page that asks may run the call.
    bool claim(const std::string& ticket) {
        auto it = calls_.find(ticket);
        if (it == calls_.end() || it->second.claimed) return false;
        it->second.claimed = true;
        return true;
    }
    // The claimed call, removed; nothing for an unknown or unclaimed ticket.
    std::optional<Call> finish(const std::string& ticket) {
        auto it = calls_.find(ticket);
        if (it == calls_.end() || !it->second.claimed) return std::nullopt;
        Call call = std::move(it->second);
        calls_.erase(it);
        return call;
    }
    // Calls past their deadline, removed.
    std::vector<Call> expire(double at = now()) {
        std::vector<Call> out;
        for (auto it = calls_.begin(); it != calls_.end();) {
            if (it->second.deadline <= at) { out.push_back(std::move(it->second)); it = calls_.erase(it); }
            else ++it;
        }
        return out;
    }
    void dropClient(int client) {
        for (auto it = calls_.begin(); it != calls_.end();) it = it->second.client == client ? calls_.erase(it) : std::next(it);
    }

private:
    std::string token() {
        static const char* hex = "0123456789abcdef";
        std::uniform_int_distribution<int> digit(0, 15);
        std::string out(32, '0');
        for (auto& c : out) c = hex[digit(random_)];
        return out;
    }
    std::map<std::string, Call> calls_;
    std::mt19937_64 random_{std::random_device{}()};
};

}  // namespace aiverse::studio
